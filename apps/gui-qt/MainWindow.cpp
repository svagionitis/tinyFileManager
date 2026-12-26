/// @file MainWindow.cpp
/// @brief Implementation of Tier 3 Qt6 MainWindow.
#include "MainWindow.h"

#include <cstddef>
#include <cstdint>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <QAction>
#include <QComboBox>
#include <QCheckBox>
#include <QDate>
#include <QDialog>
#include <QEvent>
#include <QFile>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QListWidgetItem>
#include <QMenu>
#include <QMessageBox>
#include <QPoint>
#include <QPushButton>
#include <QSize>
#include <QStatusBar>
#include <QToolBar>
#include <QTreeView>
#include <QVBoxLayout>

#include "ArtworkChooserDialog.h"
#include "BadgeDelegate.h"
#include "BulkEditDialog.h"
#include "CatalogExportDialog.h"
#include "DiagnosticsDialog.h"
#include "EntityEditDialog.h"
#include "IconFactory.h"
#include "NfoToolsDialog.h"
#include "PostProcessDialog.h"
#include "RenamePreviewDialog.h"
#include "ScrapeMatchDialog.h"
#include "SubtitleSearchDialog.h"
#include "SyncFilterDialog.h"
#include "TraktSyncDialog.h"
#include "DisplayFormat.h"
#include "MediaFilesModel.h"
#include "MovieTableModel.h"

static void initGuiResources() {
    Q_INIT_RESOURCE(resources);
}

namespace tfm::gui {

MainWindow::MainWindow(tfm::qt::FileManagerController& controller, QWidget* parent)
    : QMainWindow{parent}, controller_{controller} {
    setWindowTitle(QStringLiteral("tinyFileManager"));
    resize(1100, 700);
    setupUi();

    connect(&controller_, &tfm::qt::FileManagerController::statusChanged,
            this, [this](const QString& msg) {
                statusBar()->showMessage(msg);
            });
    connect(&controller_, &tfm::qt::FileManagerController::tasksChanged,
            this, [this](int remaining, int pct, const QString& headline) {
                if (taskBar_ != nullptr) {
                    taskBar_->updateStatus(remaining, pct, headline);
                }
            });
    connect(&controller_, &tfm::qt::FileManagerController::pendingJournalChanged,
            this, [this](bool pending) {
                updateRecoveryBanner(pending);
            });
    updateRecoveryBanner(controller_.hasPendingRenameJournal());
}

void MainWindow::setupUi() {
    auto centralOwner{std::make_unique<QWidget>(this)};
    QWidget* central{centralOwner.release()};
    setCentralWidget(central);

    auto rootLayoutOwner{std::make_unique<QVBoxLayout>(central)};
    QVBoxLayout* rootLayout{rootLayoutOwner.release()};

    // Non-blocking inline recovery banner for interrupted batch rename journals.
    auto bannerOwner{std::make_unique<QFrame>(central)};
    recoveryBanner_ = bannerOwner.release();
    recoveryBanner_->setFrameShape(QFrame::StyledPanel);
    recoveryBanner_->setVisible(false);
    auto bannerLayoutOwner{std::make_unique<QHBoxLayout>(recoveryBanner_)};
    QHBoxLayout* bannerLayout{bannerLayoutOwner.release()};
    bannerLayout->setContentsMargins(8, 4, 8, 4);
    auto recLabelOwner{std::make_unique<QLabel>(
        QStringLiteral("Interrupted batch rename detected (rename_journal.json)."), recoveryBanner_)};
    recoveryLabel_ = recLabelOwner.release();
    auto rollbackBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Rollback"), recoveryBanner_)};
    QPushButton* rollbackBtn{rollbackBtnOwner.release()};
    auto resumeBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Resume"), recoveryBanner_)};
    QPushButton* resumeBtn{resumeBtnOwner.release()};
    auto dismissBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Dismiss"), recoveryBanner_)};
    QPushButton* dismissBtn{dismissBtnOwner.release()};
    bannerLayout->addWidget(recoveryLabel_, 1);
    bannerLayout->addWidget(rollbackBtn);
    bannerLayout->addWidget(resumeBtn);
    bannerLayout->addWidget(dismissBtn);
    rootLayout->addWidget(recoveryBanner_);

    connect(rollbackBtn, &QPushButton::clicked, this, [this]() {
        static_cast<void>(controller_.recoverRenameJournal(tfm::file::JournalRecoveryMode::Rollback));
    });
    connect(resumeBtn, &QPushButton::clicked, this, [this]() {
        static_cast<void>(controller_.recoverRenameJournal(tfm::file::JournalRecoveryMode::Resume));
    });
    connect(dismissBtn, &QPushButton::clicked, this, [this]() {
        if (recoveryBanner_ != nullptr) {
            recoveryBanner_->setVisible(false);
        }
    });

    auto filterOwner{std::make_unique<QLineEdit>(central)};
    filterEdit_ = filterOwner.release();
    filterEdit_->setPlaceholderText(QStringLiteral("Filter files, movies, music..."));
    rootLayout->addWidget(filterEdit_);

    auto splitterOwner{std::make_unique<QSplitter>(central)};
    mainSplitter_ = splitterOwner.release();
    rootLayout->addWidget(mainSplitter_, 1);

    // Left navigation rail.
    auto railOwner{std::make_unique<QListWidget>(mainSplitter_)};
    navRail_ = railOwner.release();
    navRail_->setIconSize(QSize{18, 18});
    auto addNav = [this](IconId iconId, const QString& label) {
        auto item{std::make_unique<QListWidgetItem>(loadIcon(iconId), label)};
        navRail_->addItem(item.release());
    };
    addNav(IconId::Folder, QStringLiteral("Files"));
    addNav(IconId::Film, QStringLiteral("Movies"));
    addNav(IconId::Tv, QStringLiteral("TV Shows"));
    addNav(IconId::Music, QStringLiteral("Music"));
    addNav(IconId::Sync, QStringLiteral("Sync Conflicts"));
    addNav(IconId::Duplicates, QStringLiteral("Duplicates"));
    addNav(IconId::Storage, QStringLiteral("Storage Map"));
    navRail_->setMaximumWidth(190);
    mainSplitter_->addWidget(navRail_);

    // Center pane: FacetFilterBar + stacked table views with proxy filtering.
    auto centerWrapOwner{std::make_unique<QWidget>(mainSplitter_)};
    QWidget* centerWrap{centerWrapOwner.release()};
    auto centerLayoutOwner{std::make_unique<QVBoxLayout>(centerWrap)};
    QVBoxLayout* centerLayout{centerLayoutOwner.release()};
    centerLayout->setContentsMargins(0, 0, 0, 0);

    auto facetOwner{std::make_unique<FacetFilterBar>(centerWrap)};
    facetBar_ = facetOwner.release();
    centerLayout->addWidget(facetBar_);

    auto stackOwner{std::make_unique<QStackedWidget>(centerWrap)};
    centerStack_ = stackOwner.release();
    centerLayout->addWidget(centerStack_, 1);
    mainSplitter_->addWidget(centerWrap);

    fileProxy_.setSourceModel(controller_.fileModel());
    fileProxy_.setFilterCaseSensitivity(Qt::CaseInsensitive);
    fileProxy_.setFilterKeyColumn(-1);
    fileProxy_.setSortRole(Qt::UserRole);

    movieProxy_.setSourceModel(controller_.movieModel());
    movieProxy_.setFilterCaseSensitivity(Qt::CaseInsensitive);
    movieProxy_.setFilterKeyColumn(-1);

    tvShowProxy_.setSourceModel(controller_.tvShowModel());
    tvShowProxy_.setFilterCaseSensitivity(Qt::CaseInsensitive);
    tvShowProxy_.setFilterKeyColumn(-1);

    musicProxy_.setSourceModel(controller_.musicModel());
    musicProxy_.setFilterCaseSensitivity(Qt::CaseInsensitive);
    musicProxy_.setFilterKeyColumn(-1);

    auto makeTable = [this](QAbstractItemModel* model) -> QTableView* {
        auto viewOwner{std::make_unique<QTableView>(centerStack_)};
        QTableView* view{viewOwner.release()};
        view->setModel(model);
        view->setSortingEnabled(true);
        view->setSelectionBehavior(QAbstractItemView::SelectRows);
        view->setSelectionMode(QAbstractItemView::ExtendedSelection);
        view->horizontalHeader()->setStretchLastSection(true);
        return view;
    };

    fileView_ = makeTable(&fileProxy_);
    movieView_ = makeTable(&movieProxy_);
    tvShowView_ = makeTable(&tvShowProxy_);
    musicView_ = makeTable(&musicProxy_);

    setupTableMenus(fileView_, QStringLiteral("files"), 0);
    setupTableMenus(movieView_, QStringLiteral("movies"), 1);
    setupTableMenus(tvShowView_, QStringLiteral("tvshows"), 2);
    setupTableMenus(musicView_, QStringLiteral("music"), 3);

    auto syncCmpOwner{std::make_unique<SyncComparisonWidget>(controller_, centerStack_)};
    syncComparison_ = syncCmpOwner.release();
    conflictView_ = syncComparison_->conflictView();
    connect(syncComparison_, &SyncComparisonWidget::filtersRequested, this,
            &MainWindow::openSyncFilterDialog);

    centerStack_->addWidget(fileView_);

    // Movies page (index 1): flat table (default) + toggleable Set -> Movie Tree View.
    auto moviePageOwner{std::make_unique<QWidget>(centerStack_)};
    QWidget* moviePage{moviePageOwner.release()};
    auto movieLayoutOwner{std::make_unique<QVBoxLayout>(moviePage)};
    QVBoxLayout* movieLayout{movieLayoutOwner.release()};
    movieLayout->setContentsMargins(0, 0, 0, 0);

    auto movieBarOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* movieBar{movieBarOwner.release()};
    auto setsToggleOwner{std::make_unique<QPushButton>(tr("Sets View"), moviePage)};
    QPushButton* setsToggleBtn{setsToggleOwner.release()};
    setsToggleBtn->setCheckable(true);
    movieBar->addWidget(setsToggleBtn);
    movieBar->addStretch(1);
    movieLayout->addLayout(movieBar);

    auto setTreeOwner{std::make_unique<QTreeView>(moviePage)};
    movieSetTreeView_ = setTreeOwner.release();
    movieSetTreeView_->setModel(&movieSetTreeModel_);
    movieSetTreeView_->setVisible(false);
    movieSetTreeView_->header()->setStretchLastSection(true);
    movieSetTreeView_->setContextMenuPolicy(Qt::CustomContextMenu);
    movieSetTreeModel_.setMovies(controller_.movieModel()->movies());

    movieLayout->addWidget(movieView_, 1);
    movieLayout->addWidget(movieSetTreeView_, 1);
    centerStack_->addWidget(moviePage);

    connect(setsToggleBtn, &QPushButton::toggled, this, [this](bool useSets) {
        if (useSets) {
            movieSetTreeModel_.setMovies(controller_.movieModel()->movies());
        }
        movieView_->setVisible(!useSets);
        movieSetTreeView_->setVisible(useSets);
    });
    connect(controller_.movieModel(), &QAbstractItemModel::modelReset, this, [this]() {
        movieSetTreeModel_.setMovies(controller_.movieModel()->movies());
    });
    connect(movieSetTreeView_, &QTreeView::doubleClicked, this, [this](const QModelIndex& idx) {
        const tfm::qt::SetNodeRef ref{movieSetTreeModel_.nodeRefAt(idx)};
        if (ref.kind == tfm::qt::SetNodeKind::Movie && ref.movieIdx >= 0) {
            controller_.selectMovie(ref.movieIdx);
            openEntityEditDialog();
        }
    });
    connect(movieSetTreeView_, &QTreeView::customContextMenuRequested, this, [this](const QPoint& pos) {
        const QModelIndex idx{movieSetTreeView_->indexAt(pos)};
        const tfm::qt::SetNodeRef ref{movieSetTreeModel_.nodeRefAt(idx)};
        if (ref.kind == tfm::qt::SetNodeKind::Movie && ref.movieIdx >= 0 &&
            static_cast<std::size_t>(ref.movieIdx) < controller_.movieModel()->movies().size()) {
            const bool isLocked{
                controller_.movieModel()->movies()[static_cast<std::size_t>(ref.movieIdx)].lockData};
            QMenu menu{this};
            QAction* lockAct{menu.addAction(isLocked ? tr("Unlock Metadata") : tr("Lock Metadata"))};
            if (menu.exec(movieSetTreeView_->viewport()->mapToGlobal(pos)) == lockAct) {
                static_cast<void>(controller_.setMovieLocked(ref.movieIdx, !isLocked));
            }
            return;
        }
        if (ref.kind != tfm::qt::SetNodeKind::Set || ref.setIdx < 0 ||
            static_cast<std::size_t>(ref.setIdx) >= movieSetTreeModel_.groups().size()) {
            return;
        }
        const std::string& rawName{movieSetTreeModel_.groups()[static_cast<std::size_t>(ref.setIdx)].set.name};
        const QString setName{QString::fromUtf8(rawName.c_str(), static_cast<qsizetype>(rawName.size()))};
        QMenu menu{this};
        QAction* scrapeAct{menu.addAction(tr("Scrape Collection..."))};
        QAction* missingAct{menu.addAction(tr("Check Missing Movies..."))};
        QAction* renameAct{menu.addAction(tr("Rename Set..."))};
        QAction* delAct{menu.addAction(tr("Delete Set (Keep Movies)"))};
        QAction* chosen{menu.exec(movieSetTreeView_->viewport()->mapToGlobal(pos))};
        if (chosen == scrapeAct || chosen == missingAct) {
            bool ok{false};
            const QString colId{QInputDialog::getText(
                this, tr("Scrape TMDb Collection"),
                tr("TMDb collection ID:"), QLineEdit::Normal, QString{}, &ok)};
            if (ok) {
                tfm::scraper::MovieSetResult res{};
                QString err{};
                if (!controller_.fetchMovieSet(colId, res, err)) {
                    QMessageBox::warning(this, tr("Scrape Collection Failed"), err);
                } else if (chosen == missingAct) {
                    const auto missing{controller_.detectMissingSetMovies(res.movies)};
                    QStringList lines{};
                    if (missing.empty()) {
                        lines.push_back(tr("No missing movies found in this collection."));
                    } else {
                        for (const tfm::media::Movie& m : missing) {
                            const QString title{QString::fromUtf8(
                                m.title.c_str(), static_cast<qsizetype>(m.title.size()))};
                            lines.push_back(m.year.has_value()
                                                ? QStringLiteral("- %1 (%2)").arg(title).arg(m.year->value())
                                                : QStringLiteral("- %1").arg(title));
                        }
                    }
                    QMessageBox::information(this, tr("Missing Movies - %1").arg(setName),
                                             lines.join(QLatin1Char{'\n'}));
                } else {
                    QStringList lines{};
                    lines.push_back(QString::fromUtf8(
                        res.set.overview.c_str(), static_cast<qsizetype>(res.set.overview.size())));
                    lines.push_back(tr("Artwork: %1 | Movies: %2")
                                        .arg(static_cast<qulonglong>(res.set.artwork.size()))
                                        .arg(static_cast<qulonglong>(res.movies.size())));
                    for (const tfm::media::Movie& m : res.movies) {
                        const QString title{QString::fromUtf8(
                            m.title.c_str(), static_cast<qsizetype>(m.title.size()))};
                        lines.push_back(m.year.has_value()
                                            ? QStringLiteral("- %1 (%2)").arg(title).arg(m.year->value())
                                            : QStringLiteral("- %1").arg(title));
                    }
                    QMessageBox::information(
                        this,
                        QString::fromUtf8(res.set.name.c_str(),
                                          static_cast<qsizetype>(res.set.name.size())),
                        lines.join(QLatin1Char{'\n'}));
                }
            }
        } else if (chosen == renameAct) {
            bool ok{false};
            const QString next{QInputDialog::getText(this, tr("Rename Movie Set"),
                                                     tr("New set name:"), QLineEdit::Normal, setName, &ok)};
            if (ok && !next.trimmed().isEmpty()) {
                static_cast<void>(controller_.renameMovieSet(setName, next));
            }
        } else if (chosen == delAct) {
            static_cast<void>(controller_.deleteMovieSet(setName));
        }
    });

    // TV Shows page (index 2): flat table (default) + toggleable hierarchical Tree View.
    auto tvPageOwner{std::make_unique<QWidget>(centerStack_)};
    QWidget* tvPage{tvPageOwner.release()};
    auto tvLayoutOwner{std::make_unique<QVBoxLayout>(tvPage)};
    QVBoxLayout* tvLayout{tvLayoutOwner.release()};
    tvLayout->setContentsMargins(0, 0, 0, 0);
    tvLayout->setSpacing(2);
    auto tvBarOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* tvBar{tvBarOwner.release()};
    auto treeToggleOwner{std::make_unique<QPushButton>(tr("Tree View (Show / Season / Episode)"), tvPage)};
    QPushButton* treeToggle{treeToggleOwner.release()};
    treeToggle->setCheckable(true);
    tvBar->addWidget(treeToggle);
    auto missingBtnOwner{std::make_unique<QPushButton>(tr("Missing Episodes..."), tvPage)};
    QPushButton* missingBtn{missingBtnOwner.release()};
    tvBar->addWidget(missingBtn);
    auto orderBtnOwner{std::make_unique<QPushButton>(tr("Episode Order..."), tvPage)};
    QPushButton* orderBtn{orderBtnOwner.release()};
    tvBar->addWidget(orderBtn);
    tvBar->addStretch(1);
    tvLayout->addLayout(tvBar);
    connect(missingBtn, &QPushButton::clicked, this, &MainWindow::openMissingEpisodesDialog);
    connect(orderBtn, &QPushButton::clicked, this, &MainWindow::openEpisodeOrderDialog);

    auto tvTreeOwner{std::make_unique<QTreeView>(tvPage)};
    tvShowTreeView_ = tvTreeOwner.release();
    tvShowTreeView_->setModel(&tvShowTreeModel_);
    tvShowTreeView_->setVisible(false);
    tvShowTreeView_->header()->setStretchLastSection(true);
    tvShowTreeModel_.setShows(controller_.tvShowModel()->shows());

    tvLayout->addWidget(tvShowView_, 1);
    tvLayout->addWidget(tvShowTreeView_, 1);
    centerStack_->addWidget(tvPage);

    connect(treeToggle, &QPushButton::toggled, this, [this](bool useTree) {
        if (useTree) {
            tvShowTreeModel_.setShows(controller_.tvShowModel()->shows());
        }
        tvShowView_->setVisible(!useTree);
        tvShowTreeView_->setVisible(useTree);
    });
    connect(controller_.tvShowModel(), &QAbstractItemModel::modelReset, this, [this]() {
        tvShowTreeModel_.setShows(controller_.tvShowModel()->shows());
    });
    connect(tvShowTreeView_->selectionModel(), &QItemSelectionModel::currentRowChanged, this,
            [this](const QModelIndex& curr, const QModelIndex&) {
                const tfm::qt::TvNodeRef ref{tvShowTreeModel_.nodeRefAt(curr)};
                if (ref.showIdx >= 0) {
                    controller_.selectTvShow(ref.showIdx);
                }
            });
    connect(tvShowTreeView_, &QTreeView::doubleClicked, this, [this](const QModelIndex& idx) {
        const tfm::qt::TvNodeRef ref{tvShowTreeModel_.nodeRefAt(idx)};
        if (ref.kind == tfm::qt::TvNodeKind::Episode) {
            const tfm::media::TvShow* show{controller_.tvShowModel()->showAt(ref.showIdx)};
            if (show == nullptr || ref.seasonIdx < 0 ||
                static_cast<std::size_t>(ref.seasonIdx) >= show->seasons.size()) {
                return;
            }
            const auto& eps{show->seasons[static_cast<std::size_t>(ref.seasonIdx)].episodes};
            if (ref.epIdx < 0 || static_cast<std::size_t>(ref.epIdx) >= eps.size()) {
                return;
            }
            EntityEditDialog dlg{
                eps[static_cast<std::size_t>(ref.epIdx)],
                QString::fromUtf8(show->title.c_str(), static_cast<qsizetype>(show->title.size())),
                this};
            if (dlg.exec() == QDialog::Accepted) {
                (void)controller_.updateEpisode(ref.showIdx, ref.seasonIdx, ref.epIdx,
                                                dlg.buildEpisode());
            }
        } else if (ref.kind == tfm::qt::TvNodeKind::Show) {
            openEntityEditDialog();
        }
    });

    centerStack_->addWidget(musicView_);
    centerStack_->addWidget(syncComparison_);

    // Duplicates page (index 5): mode/decoder selectors, tree view, and confirmed deletion.
    auto dupPageOwner{std::make_unique<QWidget>(centerStack_)};
    QWidget* dupPage{dupPageOwner.release()};
    auto dupLayoutOwner{std::make_unique<QVBoxLayout>(dupPage)};
    QVBoxLayout* dupLayout{dupLayoutOwner.release()};

    auto dupBarOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* dupBar{dupBarOwner.release()};
    dupLayout->addLayout(dupBar);

    auto modeComboOwner{std::make_unique<QComboBox>(dupPage)};
    dupModeCombo_ = modeComboOwner.release();
    dupModeCombo_->addItem(QStringLiteral("Exact Byte-by-Byte Files"));
    dupModeCombo_->addItem(QStringLiteral("Perceptual Media"));
    dupBar->addWidget(dupModeCombo_);

    auto decComboOwner{std::make_unique<QComboBox>(dupPage)};
    dupDecoderCombo_ = decComboOwner.release();
    dupDecoderCombo_->addItem(QStringLiteral("Auto"),
                              static_cast<int>(tfm::media::MediaDecoderBackend::Auto));
    dupDecoderCombo_->addItem(QStringLiteral("FFmpeg"),
                              static_cast<int>(tfm::media::MediaDecoderBackend::Ffmpeg));
    dupDecoderCombo_->addItem(QStringLiteral("GStreamer"),
                              static_cast<int>(tfm::media::MediaDecoderBackend::GStreamer));
    dupDecoderCombo_->addItem(QStringLiteral("Metadata Only"),
                              static_cast<int>(tfm::media::MediaDecoderBackend::BuiltinOnly));
    dupDecoderCombo_->setEnabled(false);
    dupBar->addWidget(dupDecoderCombo_);

    connect(dupModeCombo_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (dupDecoderCombo_ != nullptr) {
            dupDecoderCombo_->setEnabled(idx == 1);
        }
    });

    auto scanDupBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Scan Duplicates"), dupPage)};
    QPushButton* scanDupBtn{scanDupBtnOwner.release()};
    dupBar->addWidget(scanDupBtn);
    connect(scanDupBtn, &QPushButton::clicked, this, [this]() {
        if (dupModeCombo_->currentIndex() == 0) {
            controller_.startExactDupScan();
        } else {
            const auto backend{static_cast<tfm::media::MediaDecoderBackend>(
                dupDecoderCombo_->currentData().toInt())};
            controller_.startMediaDupScan(tfm::media::MediaDupFilter::All, backend);
        }
    });

    auto selectNonKeepOwner{std::make_unique<QPushButton>(QStringLiteral("Select Non-Keep"), dupPage)};
    QPushButton* selectNonKeepBtn{selectNonKeepOwner.release()};
    dupBar->addWidget(selectNonKeepBtn);
    connect(selectNonKeepBtn, &QPushButton::clicked, this, [this]() {
        controller_.duplicateModel()->selectNonKeep();
    });

    auto deleteDupOwner{std::make_unique<QPushButton>(QStringLiteral("Delete Checked..."), dupPage)};
    QPushButton* deleteDupBtn{deleteDupOwner.release()};
    dupBar->addWidget(deleteDupBtn);
    connect(deleteDupBtn, &QPushButton::clicked, this, [this]() {
        const auto paths{controller_.duplicateModel()->checkedPaths()};
        if (paths.empty()) {
            statusBar()->showMessage(QStringLiteral("No duplicate copies checked for deletion"));
            return;
        }
        const std::uint64_t bytes{controller_.duplicateModel()->checkedBytes()};
        const QString msg{
            QStringLiteral("Remove %1 checked file(s) (%2)?")
                .arg(static_cast<int>(paths.size()))
                .arg(QString::fromStdString(tfm::file::formatFileSize(bytes)))};
        QMessageBox box{this};
        box.setIcon(QMessageBox::Warning);
        box.setWindowTitle(QStringLiteral("Confirm Duplicate Removal"));
        box.setText(msg);
        QPushButton* trashBtn{box.addButton(QStringLiteral("Move to Trash"), QMessageBox::AcceptRole)};
        QPushButton* permBtn{box.addButton(QStringLiteral("Delete Permanently"), QMessageBox::DestructiveRole)};
        box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(trashBtn);
        box.exec();
        if (box.clickedButton() == trashBtn) {
            (void)controller_.removeSelectedDuplicates(tfm::file::DeleteMode::MoveToTrash);
        } else if (box.clickedButton() == permBtn) {
            (void)controller_.removeSelectedDuplicates(tfm::file::DeleteMode::Permanent);
        }
    });
    dupBar->addStretch(1);

    auto dupViewOwner{std::make_unique<QTreeView>(dupPage)};
    duplicateView_ = dupViewOwner.release();
    duplicateView_->setModel(controller_.duplicateModel());
    duplicateView_->header()->setStretchLastSection(true);
    dupLayout->addWidget(duplicateView_, 1);

    connect(&controller_, &tfm::qt::FileManagerController::duplicatesUpdated, this,
            [this](int, qint64) {
                if (duplicateView_ != nullptr) {
                    duplicateView_->expandAll();
                }
            });

    centerStack_->addWidget(dupPage);

    // Storage Map page (index 6): interactive Cushion Treemap, Sunburst, and Icicle views.
    auto mapOwner{std::make_unique<StorageMapWidget>(controller_, centerStack_)};
    storageMap_ = mapOwner.release();
    centerStack_->addWidget(storageMap_);

    // Right inspector panel.
    auto tabsOwner{std::make_unique<QTabWidget>(mainSplitter_)};
    inspectorTabs_ = tabsOwner.release();
    inspectorTabs_->setMinimumWidth(260);
    mainSplitter_->addWidget(inspectorTabs_);

    auto mediaFilesOwner{std::make_unique<QTableView>(inspectorTabs_)};
    mediaFilesView_ = mediaFilesOwner.release();
    mediaFilesView_->setModel(controller_.mediaFilesModel());
    mediaFilesView_->setSelectionBehavior(QAbstractItemView::SelectRows);
    mediaFilesView_->horizontalHeader()->setStretchLastSection(true);
    auto movieBadgeDel{std::make_unique<BadgeDelegate>(tfm::qt::MovieTableModel::kBadgesRole, this)};
    movieView_->setItemDelegateForColumn(tfm::qt::MovieTableModel::kColBadges, movieBadgeDel.release());
    auto musicBadgeDel{std::make_unique<BadgeDelegate>(tfm::qt::MusicTableModel::kBadgesRole, this)};
    musicView_->setItemDelegateForColumn(tfm::qt::MusicTableModel::kColBadges, musicBadgeDel.release());
    auto filesBadgeDel{std::make_unique<BadgeDelegate>(tfm::qt::MediaFilesModel::kBadgesRole, this)};
    mediaFilesView_->setItemDelegateForColumn(tfm::qt::MediaFilesModel::kColBadges, filesBadgeDel.release());
    inspectorTabs_->addTab(mediaFilesView_, QStringLiteral("Media Files"));

    connect(movieView_->selectionModel(), &QItemSelectionModel::currentRowChanged, this,
            [this](const QModelIndex& curr, const QModelIndex&) {
                if (curr.isValid()) {
                    controller_.selectMovie(movieProxy_.mapToSource(curr).row());
                }
            });
    connect(tvShowView_->selectionModel(), &QItemSelectionModel::currentRowChanged, this,
            [this](const QModelIndex& curr, const QModelIndex&) {
                if (curr.isValid()) {
                    controller_.selectTvShow(tvShowProxy_.mapToSource(curr).row());
                }
            });
    connect(musicView_->selectionModel(), &QItemSelectionModel::currentRowChanged, this,
            [this](const QModelIndex& curr, const QModelIndex&) {
                if (curr.isValid()) {
                    controller_.selectSong(musicProxy_.mapToSource(curr).row());
                }
            });
    connect(movieView_, &QTableView::doubleClicked, this, [this](const QModelIndex&) {
        openEntityEditDialog();
    });
    connect(tvShowView_, &QTableView::doubleClicked, this, [this](const QModelIndex&) {
        openEntityEditDialog();
    });

    auto visualOwner{std::make_unique<VisualInspectorWidget>(inspectorTabs_)};
    visualInspector_ = visualOwner.release();
    detailsText_ = visualInspector_->detailsEdit();
    inspectorTabs_->addTab(visualInspector_, QStringLiteral("Details"));
    connect(&controller_, &tfm::qt::FileManagerController::selectedInspectorChanged,
            this, [this]() {
                visualInspector_->setInspectorData(controller_.selectedInspector());
            });

    auto nfoOwner{std::make_unique<QPlainTextEdit>(inspectorTabs_)};
    nfoPreview_ = nfoOwner.release();
    nfoPreview_->setReadOnly(true);
    inspectorTabs_->addTab(nfoPreview_, QStringLiteral("Raw NFO"));

    auto trafficOwner{std::make_unique<TrafficInspectorWidget>(256U, inspectorTabs_)};
    trafficInspector_ = trafficOwner.release();
    inspectorTabs_->addTab(trafficInspector_, QStringLiteral("Traffic"));

    connect(navRail_, &QListWidget::currentRowChanged, this, &MainWindow::selectPage);
    connect(filterEdit_, &QLineEdit::textChanged, this, &MainWindow::setFilterText);
    connect(facetBar_, &FacetFilterBar::criteriaChanged,
            this, [this](const tfm::media::MediaFilterCriteria&) { applyFacetFilter(); });
    connect(facetBar_, &FacetFilterBar::savePresetRequested, this, [this]() {
        bool ok{false};
        const QString name{QInputDialog::getText(
            this, QStringLiteral("Save Filter Preset"), QStringLiteral("Preset name:"),
            QLineEdit::Normal, facetBar_->selectedPresetName(), &ok)};
        if (!ok || name.trimmed().isEmpty()) {
            return;
        }
        tfm::media::MediaFilterCriteria crit{facetBar_->currentCriteria()};
        if (filterEdit_ != nullptr) {
            const QString txt{filterEdit_->text().trimmed()};
            if (!txt.isEmpty()) {
                crit.textQuery = txt.toUtf8().toStdString();
            }
        }
        if (controller_.saveFilterPreset(name, crit)) {
            facetBar_->selectPreset(name.trimmed());
        }
    });
    connect(facetBar_, &FacetFilterBar::loadPresetRequested, this, [this](const QString& name) {
        tfm::media::MediaFilterCriteria crit{};
        if (!controller_.loadFilterPreset(name, crit)) {
            return;
        }
        if (filterEdit_ != nullptr) {
            filterEdit_->setText(QString::fromUtf8(
                crit.textQuery.c_str(), static_cast<qsizetype>(crit.textQuery.size())));
        }
        facetBar_->applyCriteria(crit);
    });
    connect(facetBar_, &FacetFilterBar::deletePresetRequested, this, [this](const QString& name) {
        (void)controller_.deleteFilterPreset(name);
    });
    connect(&controller_, &tfm::qt::FileManagerController::uiPrefsChanged,
            this, &MainWindow::syncFilterPresets);
    connect(controller_.movieModel(), &QAbstractItemModel::modelReset,
            this, &MainWindow::syncFacetOptions);
    connect(controller_.tvShowModel(), &QAbstractItemModel::modelReset,
            this, &MainWindow::syncFacetOptions);
    connect(controller_.dataSourceModel(), &QAbstractItemModel::modelReset,
            this, &MainWindow::syncFacetOptions);

    applyAllTableLayouts();
    syncFilterPresets();
    syncFacetOptions();

    navRail_->setCurrentRow(0);
    statusBar()->showMessage(QStringLiteral("Ready"));

    // Top toolbar for multi-source management and scanning.
    setWindowIcon(loadIcon(IconId::AppGui));
    QToolBar* toolbar{addToolBar(QStringLiteral("Library"))};
    toolbar->setIconSize(QSize{16, 16});
    QAction* sourcesAct{toolbar->addAction(loadIcon(IconId::Folder), QStringLiteral("Data Sources..."))};
    QAction* scanAllAct{toolbar->addAction(loadIcon(IconId::Sync), QStringLiteral("Scan All Sources"))};
    QAction* settingsAct{toolbar->addAction(loadIcon(IconId::Sliders), QStringLiteral("Scan Settings..."))};
    QAction* artworkAct{toolbar->addAction(loadIcon(IconId::Image), QStringLiteral("Artwork && Trailers..."))};
    QAction* scrapeMatchAct{toolbar->addAction(loadIcon(IconId::Search), QStringLiteral("Scrape && Match..."))};
    QAction* subsAct{toolbar->addAction(loadIcon(IconId::Subtitles), QStringLiteral("Subtitles..."))};
    QAction* renameAct{toolbar->addAction(loadIcon(IconId::Rename), QStringLiteral("Rename Preview..."))};
    QAction* nfoAct{toolbar->addAction(loadIcon(IconId::Code), QStringLiteral("NFO Tools..."))};
    QAction* diagAct{toolbar->addAction(loadIcon(IconId::Wrench), QStringLiteral("Diagnostics..."))};
    QAction* traktAct{toolbar->addAction(loadIcon(IconId::Sync), QStringLiteral("Trakt Sync..."))};
    QAction* postAct{toolbar->addAction(loadIcon(IconId::Code), QStringLiteral("Post-Process..."))};
    QAction* kodiAct{toolbar->addAction(loadIcon(IconId::Sync), QStringLiteral("Kodi..."))};
    QAction* serverAct{toolbar->addAction(loadIcon(IconId::Sync), QStringLiteral("Server..."))};
    QAction* syncFilterAct{toolbar->addAction(loadIcon(IconId::Sliders), QStringLiteral("Sync Filters..."))};
    QAction* editAct{toolbar->addAction(loadIcon(IconId::Rename), QStringLiteral("Edit..."))};
    QAction* bulkEditAct{toolbar->addAction(loadIcon(IconId::Rename), QStringLiteral("Bulk Edit..."))};
    QAction* exportAct{toolbar->addAction(loadIcon(IconId::Export), QStringLiteral("Export Catalog..."))};
    QAction* reprobeAct{toolbar->addAction(loadIcon(IconId::Film), QStringLiteral("Re-probe Media"))};
    QAction* aspectAct{toolbar->addAction(loadIcon(IconId::Film), QStringLiteral("Detect Aspect"))};
    QAction* stillAct{toolbar->addAction(loadIcon(IconId::Image), QStringLiteral("Grab Still"))};
    connect(sourcesAct, &QAction::triggered, this, &MainWindow::openDataSourcesDialog);
    connect(scanAllAct, &QAction::triggered, &controller_,
            &tfm::qt::FileManagerController::scanAllSources);
    connect(settingsAct, &QAction::triggered, this, &MainWindow::openScanSettingsDialog);
    connect(artworkAct, &QAction::triggered, this, &MainWindow::openArtworkDialog);
    connect(scrapeMatchAct, &QAction::triggered, this, &MainWindow::openScrapeMatchDialog);
    connect(subsAct, &QAction::triggered, this, &MainWindow::openSubtitleDialog);
    connect(renameAct, &QAction::triggered, this, &MainWindow::openRenameDialog);
    connect(nfoAct, &QAction::triggered, this, &MainWindow::openNfoToolsDialog);
    connect(diagAct, &QAction::triggered, this, &MainWindow::openDiagnosticsDialog);
    connect(traktAct, &QAction::triggered, this, &MainWindow::openTraktSyncDialog);
    connect(postAct, &QAction::triggered, this, &MainWindow::openPostProcessDialog);
    connect(kodiAct, &QAction::triggered, this, &MainWindow::openKodiDialog);
    connect(serverAct, &QAction::triggered, this, &MainWindow::openServerDialog);
    connect(syncFilterAct, &QAction::triggered, this, &MainWindow::openSyncFilterDialog);
    connect(editAct, &QAction::triggered, this, &MainWindow::openEntityEditDialog);
    connect(bulkEditAct, &QAction::triggered, this, &MainWindow::openBulkEditDialog);
    connect(exportAct, &QAction::triggered, this, &MainWindow::openExportDialog);
    connect(reprobeAct, &QAction::triggered, this, &MainWindow::reprobeSelected);
    connect(aspectAct, &QAction::triggered, this, &MainWindow::detectSelectedAspect);
    connect(stillAct, &QAction::triggered, this, &MainWindow::grabSelectedStill);

    // Clickable bottom progress bar + anchored remaining-jobs popup (tinyMediaManager style).
    auto taskBarOwner{std::make_unique<TaskProgressBarWidget>(this)};
    taskBar_ = taskBarOwner.release();
    statusBar()->addPermanentWidget(taskBar_);

    auto popupOwner{std::make_unique<TaskPopupDialog>(controller_, this)};
    taskPopup_ = popupOwner.release();
    connect(taskBar_, &TaskProgressBarWidget::clicked, this, &MainWindow::toggleTaskPopup);
}

void MainWindow::selectPage(int index) {
    if ((centerStack_ != nullptr) && (index >= 0) && (index < centerStack_->count())) {
        centerStack_->setCurrentIndex(index);
        syncFacetOptions();
        applyFacetFilter();
    }
}

int MainWindow::currentPage() const noexcept {
    return (centerStack_ != nullptr) ? centerStack_->currentIndex() : -1;
}

void MainWindow::setFilterText(const QString& text) {
    fileProxy_.setFilterFixedString(text);
    musicProxy_.setFilterFixedString(text);
    applyFacetFilter();
}

void MainWindow::applyFacetFilter() {
    tfm::media::MediaFilterCriteria crit{
        (facetBar_ != nullptr) ? facetBar_->currentCriteria()
                               : tfm::media::MediaFilterCriteria{}};
    if (filterEdit_ != nullptr) {
        const QString txt{filterEdit_->text().trimmed()};
        if (!txt.isEmpty()) {
            crit.textQuery = txt.toUtf8().toStdString();
        }
    }
    movieProxy_.setCriteria(crit);
    tvShowProxy_.setCriteria(crit);
    if (facetBar_ != nullptr) {
        if (currentPage() == 2) {
            facetBar_->updateMatchCount(tvShowProxy_.rowCount(), controller_.tvShowModel()->rowCount());
        } else {
            facetBar_->updateMatchCount(movieProxy_.rowCount(), controller_.movieModel()->rowCount());
        }
    }
}

void MainWindow::syncFacetOptions() {
    if (facetBar_ == nullptr) {
        return;
    }
    if (currentPage() == 2) {
        facetBar_->setFacetOptions(controller_.showFacetOptions());
    } else {
        facetBar_->setFacetOptions(controller_.movieFacetOptions());
    }
    facetBar_->setDataSources(controller_.dataSourceChoices());
}

bool MainWindow::applyDarkTheme() {
    initGuiResources();
    QFile qss{QStringLiteral(":/themes/ThemeDark.qss")};
    if (!qss.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }
    setStyleSheet(QString::fromUtf8(qss.readAll()));
    return true;
}

void MainWindow::toggleTaskPopup() {
    if ((taskPopup_ == nullptr) || (taskBar_ == nullptr)) {
        return;
    }
    if (taskPopup_->isVisible()) {
        taskPopup_->hide();
        return;
    }
    const QPoint topRight{taskBar_->mapToGlobal(QPoint{taskBar_->width(), 0})};
    const int x{topRight.x() - taskPopup_->width()};
    const int y{topRight.y() - taskPopup_->height() - 4};
    taskPopup_->move((x > 0) ? x : 0, (y > 0) ? y : 0);
    taskPopup_->show();
}

void MainWindow::openDataSourcesDialog() {
    DataSourcesDialog dlg{controller_, this};
    dlg.exec();
}

void MainWindow::openScanSettingsDialog() {
    ScanSettingsDialog dlg{controller_, this};
    dlg.exec();
}

void MainWindow::openArtworkDialog() {
    ArtworkChooserDialog dlg{controller_, QStringLiteral("."), QStringLiteral("media"), this};
    dlg.exec();
}

void MainWindow::openScrapeMatchDialog() {
    const int page{currentPage()};
    tfm::scraper::ScraperMediaKind kind{tfm::scraper::ScraperMediaKind::Movie};
    int sourceRow{-1};
    if (page == 1 && movieView_ != nullptr) {
        const QModelIndex idx{movieView_->currentIndex()};
        if (idx.isValid()) {
            sourceRow = movieProxy_.mapToSource(idx).row();
        }
        kind = tfm::scraper::ScraperMediaKind::Movie;
    } else if (page == 2 && tvShowView_ != nullptr) {
        const QModelIndex idx{tvShowView_->currentIndex()};
        if (idx.isValid()) {
            sourceRow = tvShowProxy_.mapToSource(idx).row();
        }
        kind = tfm::scraper::ScraperMediaKind::TvShow;
    } else if (page == 3 && musicView_ != nullptr) {
        const QModelIndex idx{musicView_->currentIndex()};
        if (idx.isValid()) {
            sourceRow = musicProxy_.mapToSource(idx).row();
        }
        kind = tfm::scraper::ScraperMediaKind::Song;
    } else {
        statusBar()->showMessage(QStringLiteral("Select a Movie, TV Show, or Song to scrape."));
        return;
    }

    if (sourceRow < 0) {
        statusBar()->showMessage(QStringLiteral("Select an item row first to scrape and match."));
        return;
    }
    ScrapeMatchDialog dlg{controller_, kind, sourceRow, this};
    dlg.exec();
}

void MainWindow::openEntityEditDialog() {
    const int page{currentPage()};
    if (page == 1 && movieView_ != nullptr && movieView_->currentIndex().isValid()) {
        const int srcRow{movieProxy_.mapToSource(movieView_->currentIndex()).row()};
        const tfm::media::Movie* m{controller_.movieModel()->movieAt(srcRow)};
        if (m == nullptr) {
            return;
        }
        EntityEditDialog dlg{*m, this};
        if (dlg.exec() == QDialog::Accepted) {
            static_cast<void>(controller_.updateMovie(srcRow, dlg.buildMovie(), dlg.writeNfoRequested()));
        }
        return;
    }
    if (page == 2 && tvShowView_ != nullptr && tvShowView_->currentIndex().isValid()) {
        const int srcRow{tvShowProxy_.mapToSource(tvShowView_->currentIndex()).row()};
        const tfm::media::TvShow* s{controller_.tvShowModel()->showAt(srcRow)};
        if (s == nullptr) {
            return;
        }
        EntityEditDialog dlg{*s, this};
        if (dlg.exec() == QDialog::Accepted) {
            static_cast<void>(controller_.updateTvShow(srcRow, dlg.buildTvShow(), dlg.writeNfoRequested()));
        }
        return;
    }
    statusBar()->showMessage(QStringLiteral("Select a Movie or TV Show to edit"));
}

void MainWindow::openSubtitleDialog() {
    QString videoPath{};
    if ((currentPage() == 1) && (movieView_ != nullptr) && movieView_->currentIndex().isValid()) {
        const int row{movieProxy_.mapToSource(movieView_->currentIndex()).row()};
        const tfm::media::Movie* m{controller_.movieModel()->movieAt(row)};
        if (m != nullptr && !m->files.empty()) {
            videoPath = QString::fromUtf8(m->files[0U].relativePath.c_str());
        }
    }
    SubtitleSearchDialog dlg{controller_, videoPath, this};
    dlg.exec();
}

void MainWindow::openRenameDialog() {
    QString title{QStringLiteral("Movie")};
    int year{0};
    if ((currentPage() == 1) && (movieView_ != nullptr) && movieView_->currentIndex().isValid()) {
        const int row{movieProxy_.mapToSource(movieView_->currentIndex()).row()};
        const tfm::media::Movie* m{controller_.movieModel()->movieAt(row)};
        if (m != nullptr) {
            title = QString::fromUtf8(m->title.c_str());
            year = m->year.has_value() ? static_cast<int>(m->year->value()) : 0;
        }
    }
    RenamePreviewDialog dlg{controller_, QStringLiteral("."), title, year, this};
    dlg.exec();
}

void MainWindow::openNfoToolsDialog() {
    int sourceRow{0};
    if ((currentPage() == 1) && (movieView_ != nullptr) && movieView_->currentIndex().isValid()) {
        sourceRow = movieProxy_.mapToSource(movieView_->currentIndex()).row();
    }
    NfoToolsDialog dlg{controller_, sourceRow, this};
    dlg.exec();
}

void MainWindow::openDiagnosticsDialog() {
    DiagnosticsDialog dlg{controller_, this};
    dlg.exec();
}

void MainWindow::openTraktSyncDialog() {
    TraktSyncDialog dlg{controller_, this};
    dlg.exec();
}

void MainWindow::openPostProcessDialog() {
    tfm::media::PostProcessScope scope{tfm::media::PostProcessScope::Movies};
    int sourceRow{0};
    const int page{currentPage()};
    if (page == 1 && movieView_ != nullptr && movieView_->currentIndex().isValid()) {
        scope = tfm::media::PostProcessScope::Movies;
        sourceRow = movieProxy_.mapToSource(movieView_->currentIndex()).row();
    } else if (page == 2 && tvShowView_ != nullptr && tvShowView_->currentIndex().isValid()) {
        scope = tfm::media::PostProcessScope::TvShows;
        sourceRow = tvShowProxy_.mapToSource(tvShowView_->currentIndex()).row();
    } else if (page == 3 && musicView_ != nullptr && musicView_->currentIndex().isValid()) {
        scope = tfm::media::PostProcessScope::Music;
        sourceRow = musicProxy_.mapToSource(musicView_->currentIndex()).row();
    }
    PostProcessDialog dlg{controller_, scope, sourceRow, this};
    dlg.exec();
}

void MainWindow::openSyncFilterDialog() {
    SyncFilterDialog dlg{controller_, this};
    dlg.exec();
}

void MainWindow::openBulkEditDialog() {
    const int page{currentPage()};
    QList<int> sourceRows{};
    QString label{};
    bool allowBatch{false};

    if (page == 1 && movieView_ != nullptr && movieView_->selectionModel() != nullptr) {
        label = QStringLiteral("Movie(s)");
        allowBatch = true;
        for (const QModelIndex& idx : movieView_->selectionModel()->selectedRows()) {
            const QModelIndex src{movieProxy_.mapToSource(idx)};
            if (src.isValid()) {
                sourceRows.push_back(src.row());
            }
        }
    } else if (page == 2) {
        label = QStringLiteral("TV Show(s)");
        allowBatch = true;
        if (tvShowTreeView_ != nullptr && tvShowTreeView_->isVisible() &&
            tvShowTreeView_->selectionModel() != nullptr) {
            for (const QModelIndex& idx : tvShowTreeView_->selectionModel()->selectedRows()) {
                const tfm::qt::TvNodeRef ref{tvShowTreeModel_.nodeRefAt(idx)};
                if (ref.showIdx >= 0 && !sourceRows.contains(ref.showIdx)) {
                    sourceRows.push_back(ref.showIdx);
                }
            }
        } else if (tvShowView_ != nullptr && tvShowView_->selectionModel() != nullptr) {
            for (const QModelIndex& idx : tvShowView_->selectionModel()->selectedRows()) {
                const QModelIndex src{tvShowProxy_.mapToSource(idx)};
                if (src.isValid()) {
                    sourceRows.push_back(src.row());
                }
            }
        }
    } else if (page == 3 && musicView_ != nullptr && musicView_->selectionModel() != nullptr) {
        label = QStringLiteral("Song(s)");
        for (const QModelIndex& idx : musicView_->selectionModel()->selectedRows()) {
            const QModelIndex src{musicProxy_.mapToSource(idx)};
            if (src.isValid()) {
                sourceRows.push_back(src.row());
            }
        }
    }

    if (sourceRows.isEmpty()) {
        statusBar()->showMessage(QStringLiteral("Select one or more Movies, TV Shows, or Songs first"));
        return;
    }

    BulkEditDialog dlg{label, static_cast<int>(sourceRows.size()), allowBatch, this};
    if (dlg.exec() != QDialog::Accepted) {
        return;
    }

    const tfm::media::BulkEditPatch patch{dlg.buildPatch()};
    if (page == 1) {
        static_cast<void>(controller_.applyBulkMovieEdit(sourceRows, patch));
        if (dlg.writeNfoRequested()) {
            controller_.enqueueBatchNfoWrite(QStringLiteral("."), sourceRows);
        }
        if (dlg.renameRequested()) {
            controller_.enqueueBatchRename(QStringLiteral("."), sourceRows, dlg.renameTemplate(), true);
        }
    } else if (page == 2) {
        static_cast<void>(controller_.applyBulkShowEdit(sourceRows, patch));
        if (dlg.writeNfoRequested()) {
            controller_.enqueueBatchShowNfoWrite(QStringLiteral("."), sourceRows);
        }
        if (dlg.renameRequested()) {
            controller_.enqueueBatchShowRename(QStringLiteral("."), sourceRows, dlg.renameTemplate(), true);
        }
    } else if (page == 3) {
        static_cast<void>(controller_.applyBulkMusicEdit(sourceRows, patch));
    }
}

void MainWindow::openExportDialog() {
    tfm::media::ExportCatalogKind kind{tfm::media::ExportCatalogKind::Movies};
    const int page{currentPage()};
    if (page == 0) {
        kind = tfm::media::ExportCatalogKind::Files;
    } else if (page == 2) {
        kind = tfm::media::ExportCatalogKind::TvShows;
    } else if (page == 3) {
        kind = tfm::media::ExportCatalogKind::Music;
    }
    CatalogExportDialog dlg{controller_, kind, this};
    dlg.exec();
}

void MainWindow::reprobeSelected() {
    const int page{currentPage()};
    if (page == 1 && movieView_ != nullptr && movieView_->selectionModel() != nullptr) {
        QList<int> rows{};
        for (const QModelIndex& idx : movieView_->selectionModel()->selectedRows()) {
            rows.append(movieProxy_.mapToSource(idx).row());
        }
        controller_.reprobeMovies(rows);
    } else if (page == 3 && musicView_ != nullptr && musicView_->selectionModel() != nullptr) {
        QList<int> rows{};
        for (const QModelIndex& idx : musicView_->selectionModel()->selectedRows()) {
            rows.append(musicProxy_.mapToSource(idx).row());
        }
        controller_.reprobeSongs(rows);
    }
}

void MainWindow::detectSelectedAspect() {
    if (currentPage() != 1 || movieView_ == nullptr || movieView_->selectionModel() == nullptr) {
        return;
    }
    QList<int> rows{};
    for (const QModelIndex& idx : movieView_->selectionModel()->selectedRows()) {
        rows.append(movieProxy_.mapToSource(idx).row());
    }
    controller_.detectMovieAspect(rows);
}

void MainWindow::grabSelectedStill() {
    if (currentPage() != 1 || movieView_ == nullptr || movieView_->selectionModel() == nullptr) {
        return;
    }
    QList<int> rows{};
    for (const QModelIndex& idx : movieView_->selectionModel()->selectedRows()) {
        rows.append(movieProxy_.mapToSource(idx).row());
    }
    controller_.grabMovieStill(rows, 1U, tfm::media::StillImageFormat::Jpeg);
}

void MainWindow::cacheSelectedActors() {
    const int page{currentPage()};
    if (page == 1 && movieView_ != nullptr && movieView_->currentIndex().isValid()) {
        const int row{movieProxy_.mapToSource(movieView_->currentIndex()).row()};
        (void)controller_.cacheMovieActors(row, false);
    } else if (page == 2 && tvShowView_ != nullptr && tvShowView_->currentIndex().isValid()) {
        const int row{tvShowProxy_.mapToSource(tvShowView_->currentIndex()).row()};
        (void)controller_.cacheShowActors(row, false);
    }
}

QTableView* MainWindow::tableViewForKey(const QString& key) const noexcept {
    if (key.compare(QStringLiteral("files"), Qt::CaseInsensitive) == 0) {
        return fileView_;
    }
    if (key.compare(QStringLiteral("movies"), Qt::CaseInsensitive) == 0) {
        return movieView_;
    }
    if (key.compare(QStringLiteral("tvshows"), Qt::CaseInsensitive) == 0) {
        return tvShowView_;
    }
    if (key.compare(QStringLiteral("music"), Qt::CaseInsensitive) == 0) {
        return musicView_;
    }
    return nullptr;
}

std::unique_ptr<QMenu> MainWindow::buildRowContextMenu(int page) {
    auto menu{std::make_unique<QMenu>(this)};
    if (page == 0) {
        QAction* scanAct{menu->addAction(QStringLiteral("Scan All Sources"))};
        QAction* renAct{menu->addAction(QStringLiteral("Rename Preview..."))};
        QAction* expAct{menu->addAction(QStringLiteral("Export Catalog..."))};
        connect(scanAct, &QAction::triggered, &controller_,
                &tfm::qt::FileManagerController::scanAllSources);
        connect(renAct, &QAction::triggered, this, &MainWindow::openRenameDialog);
        connect(expAct, &QAction::triggered, this, &MainWindow::openExportDialog);
    } else if (page == 1) {
        QAction* editAct{menu->addAction(QStringLiteral("Edit Metadata..."))};
        QAction* scrapeAct{menu->addAction(QStringLiteral("Scrape && Match..."))};
        QAction* bulkAct{menu->addAction(QStringLiteral("Bulk Edit..."))};
        QAction* artAct{menu->addAction(QStringLiteral("Artwork && Trailers..."))};
        QAction* subAct{menu->addAction(QStringLiteral("Subtitles..."))};
        QAction* nfoAct{menu->addAction(QStringLiteral("NFO Tools..."))};
        QAction* renAct{menu->addAction(QStringLiteral("Rename Preview..."))};
        menu->addSeparator();
        QAction* probeAct{menu->addAction(QStringLiteral("Re-probe Media"))};
        QAction* aspectAct{menu->addAction(QStringLiteral("Detect Aspect"))};
        QAction* stillAct{menu->addAction(QStringLiteral("Grab Still"))};
        QAction* actorsAct{menu->addAction(QStringLiteral("Cache Actor Headshots"))};
        QAction* postAct{menu->addAction(QStringLiteral("Post-Process..."))};
        menu->addSeparator();
        QAction* expAct{menu->addAction(QStringLiteral("Export Catalog..."))};
        connect(editAct, &QAction::triggered, this, &MainWindow::openEntityEditDialog);
        connect(scrapeAct, &QAction::triggered, this, &MainWindow::openScrapeMatchDialog);
        connect(bulkAct, &QAction::triggered, this, &MainWindow::openBulkEditDialog);
        connect(artAct, &QAction::triggered, this, &MainWindow::openArtworkDialog);
        connect(subAct, &QAction::triggered, this, &MainWindow::openSubtitleDialog);
        connect(nfoAct, &QAction::triggered, this, &MainWindow::openNfoToolsDialog);
        connect(renAct, &QAction::triggered, this, &MainWindow::openRenameDialog);
        connect(probeAct, &QAction::triggered, this, &MainWindow::reprobeSelected);
        connect(aspectAct, &QAction::triggered, this, &MainWindow::detectSelectedAspect);
        connect(stillAct, &QAction::triggered, this, &MainWindow::grabSelectedStill);
        connect(actorsAct, &QAction::triggered, this, &MainWindow::cacheSelectedActors);
        connect(postAct, &QAction::triggered, this, &MainWindow::openPostProcessDialog);
        connect(expAct, &QAction::triggered, this, &MainWindow::openExportDialog);
    } else if (page == 2) {
        QAction* editAct{menu->addAction(QStringLiteral("Edit Metadata..."))};
        QAction* scrapeAct{menu->addAction(QStringLiteral("Scrape && Match..."))};
        QAction* bulkAct{menu->addAction(QStringLiteral("Bulk Edit..."))};
        QAction* artAct{menu->addAction(QStringLiteral("Artwork && Trailers..."))};
        QAction* actorsAct{menu->addAction(QStringLiteral("Cache Actor Headshots"))};
        QAction* expAct{menu->addAction(QStringLiteral("Export Catalog..."))};
        connect(editAct, &QAction::triggered, this, &MainWindow::openEntityEditDialog);
        connect(scrapeAct, &QAction::triggered, this, &MainWindow::openScrapeMatchDialog);
        connect(bulkAct, &QAction::triggered, this, &MainWindow::openBulkEditDialog);
        connect(artAct, &QAction::triggered, this, &MainWindow::openArtworkDialog);
        connect(actorsAct, &QAction::triggered, this, &MainWindow::cacheSelectedActors);
        connect(expAct, &QAction::triggered, this, &MainWindow::openExportDialog);
    } else if (page == 3) {
        QAction* scrapeAct{menu->addAction(QStringLiteral("Scrape && Match..."))};
        QAction* bulkAct{menu->addAction(QStringLiteral("Bulk Edit..."))};
        QAction* probeAct{menu->addAction(QStringLiteral("Re-probe Media"))};
        QAction* expAct{menu->addAction(QStringLiteral("Export Catalog..."))};
        connect(scrapeAct, &QAction::triggered, this, &MainWindow::openScrapeMatchDialog);
        connect(bulkAct, &QAction::triggered, this, &MainWindow::openBulkEditDialog);
        connect(probeAct, &QAction::triggered, this, &MainWindow::reprobeSelected);
        connect(expAct, &QAction::triggered, this, &MainWindow::openExportDialog);
    }
    return menu;
}

std::unique_ptr<QMenu> MainWindow::buildHeaderMenu(QTableView* view, const QString& tableKey) {
    auto menu{std::make_unique<QMenu>(this)};
    if (view == nullptr || view->model() == nullptr) {
        return menu;
    }
    const QAbstractItemModel* model{view->model()};
    const int colCount{model->columnCount()};
    int visibleCount{0};
    for (int col{0}; col < colCount; ++col) {
        if (!view->isColumnHidden(col)) {
            ++visibleCount;
        }
    }

    for (int col{0}; col < colCount; ++col) {
        QString label{model->headerData(col, Qt::Horizontal).toString()};
        if (label.isEmpty()) {
            label = QStringLiteral("Column %1").arg(col);
        }
        QAction* act{menu->addAction(label)};
        act->setCheckable(true);
        const bool isVis{!view->isColumnHidden(col)};
        act->setChecked(isVis);
        // Never allow hiding the final remaining visible column.
        if (isVis && visibleCount <= 1) {
            act->setEnabled(false);
        }
        connect(act, &QAction::toggled, this, [this, view, tableKey, col, act](bool checked) {
            if (!checked) {
                int visNow{0};
                const int n{view->model() != nullptr ? view->model()->columnCount() : 0};
                for (int c{0}; c < n; ++c) {
                    if (!view->isColumnHidden(c)) {
                        ++visNow;
                    }
                }
                if (visNow <= 1) {
                    act->setChecked(true);
                    return;
                }
            }
            view->setColumnHidden(col, !checked);
            captureTableLayout(view, tableKey);
        });
    }

    menu->addSeparator();
    QAction* resetAct{menu->addAction(QStringLiteral("Reset Columns to Default"))};
    connect(resetAct, &QAction::triggered, this, [this, view, tableKey]() {
        resetTableColumns(view, tableKey);
    });
    return menu;
}

void MainWindow::applyTableLayout(QTableView* view, const QString& tableKey) {
    if (view == nullptr || view->model() == nullptr || view->horizontalHeader() == nullptr) {
        return;
    }
    std::optional<tfm::media::TableColumnLayout> opt{controller_.tableLayout(tableKey)};
    if (!opt.has_value()) {
        return;
    }
    const int colCount{view->model()->columnCount()};
    if (colCount <= 0) {
        return;
    }

    tfm::media::TableColumnLayout layout{std::move(*opt)};
    layout.normalize(static_cast<std::uint16_t>(colCount));

    applyingLayout_ = true;
    QHeaderView* header{view->horizontalHeader()};
    for (std::size_t visIdx{0U}; visIdx < layout.visualOrder.size(); ++visIdx) {
        const int logicalCol{static_cast<int>(layout.visualOrder[visIdx])};
        const int curVis{header->visualIndex(logicalCol)};
        if (curVis >= 0 && curVis != static_cast<int>(visIdx)) {
            header->moveSection(curVis, static_cast<int>(visIdx));
        }
    }
    for (int col{0}; col < colCount; ++col) {
        view->setColumnHidden(col, layout.isHidden(static_cast<std::uint16_t>(col)));
    }
    for (int col{0}; col < colCount; ++col) {
        if (static_cast<std::size_t>(col) < layout.columnWidths.size()) {
            const std::uint16_t w{layout.columnWidths[static_cast<std::size_t>(col)]};
            if (w > 0U) {
                view->setColumnWidth(col, static_cast<int>(w));
            }
        }
    }
    view->sortByColumn(static_cast<int>(layout.sortColumn),
                       layout.sortDescending ? Qt::DescendingOrder : Qt::AscendingOrder);
    applyingLayout_ = false;
}

void MainWindow::captureTableLayout(QTableView* view, const QString& tableKey) {
    if (applyingLayout_ || view == nullptr || view->model() == nullptr ||
        view->horizontalHeader() == nullptr) {
        return;
    }
    const int colCount{view->model()->columnCount()};
    if (colCount <= 0) {
        return;
    }
    QHeaderView* header{view->horizontalHeader()};
    tfm::media::TableColumnLayout layout{};
    layout.tableKey = tableKey.toUtf8().toStdString();
    layout.visualOrder.reserve(static_cast<std::size_t>(colCount));
    layout.columnWidths.reserve(static_cast<std::size_t>(colCount));

    for (int vis{0}; vis < colCount; ++vis) {
        const int logical{header->logicalIndex(vis)};
        if (logical >= 0) {
            layout.visualOrder.push_back(static_cast<std::uint16_t>(logical));
        }
    }
    for (int col{0}; col < colCount; ++col) {
        if (view->isColumnHidden(col)) {
            layout.hiddenColumns.push_back(static_cast<std::uint16_t>(col));
        }
        const int w{view->columnWidth(col)};
        layout.columnWidths.push_back(
            (w > 0 && w <= 65535) ? static_cast<std::uint16_t>(w) : 0U);
    }
    const int sortCol{header->sortIndicatorSection()};
    layout.sortColumn = (sortCol >= 0 && sortCol < colCount)
                            ? static_cast<std::uint16_t>(sortCol)
                            : 0U;
    layout.sortDescending = (header->sortIndicatorOrder() == Qt::DescendingOrder);
    layout.normalize(static_cast<std::uint16_t>(colCount));
    controller_.saveTableLayout(layout);
}

void MainWindow::resetTableColumns(QTableView* view, const QString& tableKey) {
    if (view == nullptr || view->model() == nullptr || view->horizontalHeader() == nullptr) {
        return;
    }
    const int colCount{view->model()->columnCount()};
    applyingLayout_ = true;
    QHeaderView* header{view->horizontalHeader()};
    for (int col{0}; col < colCount; ++col) {
        view->setColumnHidden(col, false);
        const int curVis{header->visualIndex(col)};
        if (curVis >= 0 && curVis != col) {
            header->moveSection(curVis, col);
        }
    }
    applyingLayout_ = false;
    (void)controller_.resetTableLayout(tableKey);
}

void MainWindow::setupTableMenus(QTableView* view, const QString& tableKey, int page) {
    if (view == nullptr || view->horizontalHeader() == nullptr) {
        return;
    }
    view->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(view, &QTableView::customContextMenuRequested, this,
            [this, view, page](const QPoint& pos) {
                std::unique_ptr<QMenu> menu{buildRowContextMenu(page)};
                if (menu != nullptr && !menu->isEmpty()) {
                    menu->exec(view->viewport()->mapToGlobal(pos));
                }
            });

    QHeaderView* header{view->horizontalHeader()};
    header->setSectionsMovable(true);
    header->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(header, &QHeaderView::customContextMenuRequested, this,
            [this, view, header, tableKey](const QPoint& pos) {
                std::unique_ptr<QMenu> menu{buildHeaderMenu(view, tableKey)};
                if (menu != nullptr && !menu->isEmpty()) {
                    menu->exec(header->mapToGlobal(pos));
                }
            });
    connect(header, &QHeaderView::sectionMoved, this,
            [this, view, tableKey](int, int, int) { captureTableLayout(view, tableKey); });
    connect(header, &QHeaderView::sectionResized, this,
            [this, view, tableKey](int, int, int) { captureTableLayout(view, tableKey); });
    connect(header, &QHeaderView::sortIndicatorChanged, this,
            [this, view, tableKey](int, Qt::SortOrder) { captureTableLayout(view, tableKey); });
}

void MainWindow::applyAllTableLayouts() {
    applyTableLayout(fileView_, QStringLiteral("files"));
    applyTableLayout(movieView_, QStringLiteral("movies"));
    applyTableLayout(tvShowView_, QStringLiteral("tvshows"));
    applyTableLayout(musicView_, QStringLiteral("music"));
}

void MainWindow::syncFilterPresets() {
    if (facetBar_ != nullptr) {
        facetBar_->setPresetNames(controller_.filterPresetNames());
    }
}

void MainWindow::updateRecoveryBanner(bool pending) {
    if (recoveryBanner_ == nullptr) {
        return;
    }
    recoveryBanner_->setVisible(pending);
    if (pending && (recoveryLabel_ != nullptr)) {
        const QString path{controller_.pendingRenameJournalPath()};
        recoveryLabel_->setText(
            QStringLiteral("Interrupted batch rename detected (%1).").arg(path));
    }
}

void MainWindow::changeEvent(QEvent* event) {
    if (event != nullptr && event->type() == QEvent::LanguageChange) {
        retranslateUi();
    }
    QMainWindow::changeEvent(event);
}

void MainWindow::retranslateUi() {
    if (filterEdit_ != nullptr) {
        filterEdit_->setPlaceholderText(tr("Filter files, movies, music..."));
    }
    if (navRail_ != nullptr && navRail_->count() >= 7) {
        navRail_->item(0)->setText(tr("Files"));
        navRail_->item(1)->setText(tr("Movies"));
        navRail_->item(2)->setText(tr("TV Shows"));
        navRail_->item(3)->setText(tr("Music"));
        navRail_->item(4)->setText(tr("Sync Conflicts"));
        navRail_->item(5)->setText(tr("Duplicates"));
        navRail_->item(6)->setText(tr("Storage Map"));
    }
    if (inspectorTabs_ != nullptr && inspectorTabs_->count() >= 4) {
        inspectorTabs_->setTabText(0, tr("Media Files"));
        inspectorTabs_->setTabText(1, tr("Details"));
        inspectorTabs_->setTabText(2, tr("Raw NFO"));
        inspectorTabs_->setTabText(3, tr("Traffic"));
    }
}

void MainWindow::openKodiDialog() {
    QDialog dlg{this};
    dlg.setWindowTitle(tr("Kodi JSON-RPC"));
    auto rootOwner{std::make_unique<QVBoxLayout>(&dlg)};
    QVBoxLayout* root{rootOwner.release()};

    auto formOwner{std::make_unique<QFormLayout>()};
    QFormLayout* form{formOwner.release()};
    const tfm::scraper::KodiRpcConfig& cur{controller_.kodiConfig()};
    auto urlOwner{std::make_unique<QLineEdit>(
        QString::fromUtf8(cur.baseUrl.c_str(), static_cast<qsizetype>(cur.baseUrl.size())), &dlg)};
    QLineEdit* urlEdit{urlOwner.release()};
    urlEdit->setPlaceholderText(QStringLiteral("http://127.0.0.1:8080"));
    auto userOwner{std::make_unique<QLineEdit>(
        QString::fromUtf8(cur.username.c_str(), static_cast<qsizetype>(cur.username.size())), &dlg)};
    QLineEdit* userEdit{userOwner.release()};
    auto passOwner{std::make_unique<QLineEdit>(
        QString::fromUtf8(cur.password.c_str(), static_cast<qsizetype>(cur.password.size())), &dlg)};
    QLineEdit* passEdit{passOwner.release()};
    passEdit->setEchoMode(QLineEdit::Password);
    form->addRow(tr("Server URL:"), urlEdit);
    form->addRow(tr("Username:"), userEdit);
    form->addRow(tr("Password:"), passEdit);
    root->addLayout(form);

    auto statusOwner{std::make_unique<QLabel>(&dlg)};
    QLabel* statusLbl{statusOwner.release()};
    root->addWidget(statusLbl);

    auto applyCfg = [&]() {
        tfm::scraper::KodiRpcConfig cfg{};
        cfg.baseUrl = urlEdit->text().trimmed().toUtf8().toStdString();
        cfg.username = userEdit->text().toUtf8().toStdString();
        cfg.password = passEdit->text().toUtf8().toStdString();
        controller_.setKodiConfig(cfg);
    };
    auto showRes = [&](const tfm::scraper::KodiRpcResult& res) {
        statusLbl->setText(QString::fromUtf8(res.detail.c_str(), static_cast<qsizetype>(res.detail.size())));
    };

    auto rowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* row{rowOwner.release()};
    auto pingBtn{std::make_unique<QPushButton>(tr("Ping"), &dlg)};
    auto scanVBtn{std::make_unique<QPushButton>(tr("Scan Video"), &dlg)};
    auto scanABtn{std::make_unique<QPushButton>(tr("Scan Audio"), &dlg)};
    auto cleanVBtn{std::make_unique<QPushButton>(tr("Clean Video"), &dlg)};
    auto cleanABtn{std::make_unique<QPushButton>(tr("Clean Audio"), &dlg)};
    connect(pingBtn.get(), &QPushButton::clicked, &dlg, [&]() { applyCfg(); showRes(controller_.kodiPing()); });
    connect(scanVBtn.get(), &QPushButton::clicked, &dlg, [&]() { applyCfg(); showRes(controller_.kodiScanVideo()); });
    connect(scanABtn.get(), &QPushButton::clicked, &dlg, [&]() { applyCfg(); showRes(controller_.kodiScanAudio()); });
    connect(cleanVBtn.get(), &QPushButton::clicked, &dlg, [&]() { applyCfg(); showRes(controller_.kodiCleanVideo()); });
    connect(cleanABtn.get(), &QPushButton::clicked, &dlg, [&]() { applyCfg(); showRes(controller_.kodiCleanAudio()); });
    row->addWidget(pingBtn.release());
    row->addWidget(scanVBtn.release());
    row->addWidget(scanABtn.release());
    row->addWidget(cleanVBtn.release());
    row->addWidget(cleanABtn.release());
    root->addLayout(row);

    dlg.exec();
}

void MainWindow::openServerDialog() {
    QDialog dlg{this};
    dlg.setWindowTitle(tr("Media Server Refresh"));
    auto rootOwner{std::make_unique<QVBoxLayout>(&dlg)};
    QVBoxLayout* root{rootOwner.release()};

    auto formOwner{std::make_unique<QFormLayout>()};
    QFormLayout* form{formOwner.release()};
    const tfm::scraper::MediaServerConfig& cur{controller_.serverConfig()};
    auto kindOwner{std::make_unique<QComboBox>(&dlg)};
    QComboBox* kindCombo{kindOwner.release()};
    kindCombo->addItem(QStringLiteral("Jellyfin"), static_cast<int>(tfm::scraper::MediaServerKind::Jellyfin));
    kindCombo->addItem(QStringLiteral("Emby"), static_cast<int>(tfm::scraper::MediaServerKind::Emby));
    kindCombo->addItem(QStringLiteral("Plex"), static_cast<int>(tfm::scraper::MediaServerKind::Plex));
    kindCombo->setCurrentIndex(static_cast<int>(cur.kind));

    auto urlOwner{std::make_unique<QLineEdit>(
        QString::fromUtf8(cur.baseUrl.c_str(), static_cast<qsizetype>(cur.baseUrl.size())), &dlg)};
    QLineEdit* urlEdit{urlOwner.release()};
    urlEdit->setPlaceholderText(QStringLiteral("http://127.0.0.1:8096"));
    auto keyOwner{std::make_unique<QLineEdit>(
        QString::fromUtf8(cur.apiKey.c_str(), static_cast<qsizetype>(cur.apiKey.size())), &dlg)};
    QLineEdit* keyEdit{keyOwner.release()};
    keyEdit->setEchoMode(QLineEdit::Password);
    auto secOwner{std::make_unique<QLineEdit>(
        QString::fromUtf8(cur.plexSectionId.c_str(), static_cast<qsizetype>(cur.plexSectionId.size())), &dlg)};
    QLineEdit* secEdit{secOwner.release()};
    secEdit->setPlaceholderText(QStringLiteral("all (Plex numeric ID optional)"));

    form->addRow(tr("Server:"), kindCombo);
    form->addRow(tr("Base URL:"), urlEdit);
    form->addRow(tr("API Key / Token:"), keyEdit);
    form->addRow(tr("Plex Section:"), secEdit);
    root->addLayout(form);

    auto statusOwner{std::make_unique<QLabel>(&dlg)};
    QLabel* statusLbl{statusOwner.release()};
    root->addWidget(statusLbl);

    auto refreshBtn{std::make_unique<QPushButton>(tr("Trigger Refresh"), &dlg)};
    connect(refreshBtn.get(), &QPushButton::clicked, &dlg, [&]() {
        tfm::scraper::MediaServerConfig cfg{};
        cfg.kind = static_cast<tfm::scraper::MediaServerKind>(kindCombo->currentData().toInt());
        cfg.baseUrl = urlEdit->text().trimmed().toUtf8().toStdString();
        cfg.apiKey = keyEdit->text().toUtf8().toStdString();
        cfg.plexSectionId = secEdit->text().trimmed().toUtf8().toStdString();
        controller_.setServerConfig(cfg);
        const tfm::scraper::ServerRefreshResult res{controller_.refreshMediaServer()};
        statusLbl->setText(QString::fromUtf8(res.detail.c_str(), static_cast<qsizetype>(res.detail.size())));
    });
    root->addWidget(refreshBtn.release());

    dlg.exec();
}

void MainWindow::openMissingEpisodesDialog() {
    int showRow{0};
    if ((tvShowTreeView_ != nullptr) && tvShowTreeView_->isVisible() &&
        tvShowTreeView_->currentIndex().isValid()) {
        const tfm::qt::TvNodeRef ref{tvShowTreeModel_.nodeRefAt(tvShowTreeView_->currentIndex())};
        if (ref.showIdx >= 0) {
            showRow = ref.showIdx;
        }
    } else if ((tvShowView_ != nullptr) && tvShowView_->currentIndex().isValid()) {
        showRow = tvShowProxy_.mapToSource(tvShowView_->currentIndex()).row();
    }

    const tfm::media::TvShow* show{controller_.tvShowModel()->showAt(showRow)};
    if (show == nullptr) {
        statusBar()->showMessage(tr("Select a TV show first"));
        return;
    }

    QDialog dlg{this};
    dlg.setWindowTitle(tr("Missing Episodes - %1")
                           .arg(QString::fromUtf8(show->title.c_str(),
                                                  static_cast<qsizetype>(show->title.size()))));
    dlg.resize(520, 360);
    auto rootOwner{std::make_unique<QVBoxLayout>(&dlg)};
    QVBoxLayout* root{rootOwner.release()};

    auto topOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* top{topOwner.release()};
    auto spCheckOwner{std::make_unique<QCheckBox>(tr("Include Specials"), &dlg)};
    QCheckBox* spCheck{spCheckOwner.release()};
    auto unCheckOwner{std::make_unique<QCheckBox>(tr("Include Unaired"), &dlg)};
    QCheckBox* unCheck{unCheckOwner.release()};
    top->addWidget(spCheck);
    top->addWidget(unCheck);
    top->addStretch(1);
    root->addLayout(top);

    auto summaryOwner{std::make_unique<QLabel>(&dlg)};
    QLabel* summaryLbl{summaryOwner.release()};
    root->addWidget(summaryLbl);

    auto listOwner{std::make_unique<QPlainTextEdit>(&dlg)};
    QPlainTextEdit* listEdit{listOwner.release()};
    listEdit->setReadOnly(true);
    root->addWidget(listEdit, 1);

    const std::string todayIso{
        QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd")).toStdString()};
    auto refresh = [&]() {
        tfm::media::MissingEpisodeOptions opts{};
        opts.includeSpecials = spCheck->isChecked();
        opts.includeUnaired = unCheck->isChecked();
        opts.todayIso = todayIso;
        const tfm::media::MissingEpisodeReport report{
            controller_.detectMissingEpisodes(showRow, opts)};
        summaryLbl->setText(tr("Missing: %1 | Local: %2 | Skipped specials: %3 | Skipped unaired: %4")
                                .arg(report.missing.size())
                                .arg(report.localCount)
                                .arg(report.specialsSkipped)
                                .arg(report.unairedSkipped));
        QStringList lines{};
        for (const tfm::media::MissingEpisodeEntry& e : report.missing) {
            lines.push_back(QStringLiteral("S%1E%2 - %3 (%4)")
                                .arg(e.seasonNumber, 2, 10, QLatin1Char{'0'})
                                .arg(e.episodeNumber, 2, 10, QLatin1Char{'0'})
                                .arg(QString::fromUtf8(e.title.c_str(),
                                                       static_cast<qsizetype>(e.title.size())))
                                .arg(e.aired.empty()
                                         ? QStringLiteral("TBD")
                                         : QString::fromUtf8(e.aired.c_str(),
                                                             static_cast<qsizetype>(e.aired.size()))));
        }
        listEdit->setPlainText(lines.join(QLatin1Char{'\n'}));
    };

    connect(spCheck, &QCheckBox::toggled, &dlg, [&](bool) { refresh(); });
    connect(unCheck, &QCheckBox::toggled, &dlg, [&](bool) { refresh(); });
    refresh();
    dlg.exec();
}

void MainWindow::openEpisodeOrderDialog() {
    int showRow{0};
    if ((tvShowTreeView_ != nullptr) && tvShowTreeView_->isVisible() &&
        tvShowTreeView_->currentIndex().isValid()) {
        const tfm::qt::TvNodeRef ref{tvShowTreeModel_.nodeRefAt(tvShowTreeView_->currentIndex())};
        if (ref.showIdx >= 0) {
            showRow = ref.showIdx;
        }
    } else if ((tvShowView_ != nullptr) && tvShowView_->currentIndex().isValid()) {
        showRow = tvShowProxy_.mapToSource(tvShowView_->currentIndex()).row();
    }

    const tfm::media::TvShow* show{controller_.tvShowModel()->showAt(showRow)};
    if (show == nullptr) {
        statusBar()->showMessage(tr("Select a TV show first"));
        return;
    }

    QDialog dlg{this};
    dlg.setWindowTitle(tr("Episode Order Compare - %1")
                           .arg(QString::fromUtf8(show->title.c_str(),
                                                  static_cast<qsizetype>(show->title.size()))));
    dlg.resize(560, 380);
    auto rootOwner{std::make_unique<QVBoxLayout>(&dlg)};
    QVBoxLayout* root{rootOwner.release()};

    auto topOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* top{topOwner.release()};
    auto orderOwner{std::make_unique<QComboBox>(&dlg)};
    QComboBox* orderCombo{orderOwner.release()};
    auto fetchOwner{std::make_unique<QPushButton>(tr("Fetch Remote Groups"), &dlg)};
    QPushButton* fetchBtn{fetchOwner.release()};
    top->addWidget(orderCombo);
    top->addWidget(fetchBtn);
    top->addStretch(1);
    root->addLayout(top);

    auto statusOwner{std::make_unique<QLabel>(&dlg)};
    QLabel* statusLbl{statusOwner.release()};
    root->addWidget(statusLbl);

    auto tableOwner{std::make_unique<QPlainTextEdit>(&dlg)};
    QPlainTextEdit* diffEdit{tableOwner.release()};
    diffEdit->setReadOnly(true);
    root->addWidget(diffEdit, 1);

    auto buildLocalGroup = [&](tfm::media::EpisodeOrder order) {
        tfm::media::EpisodeGroup grp{};
        grp.order = order;
        if (order == tfm::media::EpisodeOrder::Absolute) {
            std::uint16_t absEp{1U};
            for (const tfm::media::Season& s : show->seasons) {
                for (const tfm::media::Episode& ep : s.episodes) {
                    if (s.seasonNumber > 0U) {
                        grp.entries.push_back({ep.seasonNumber, ep.episodeNumber, 1U, absEp});
                        ++absEp;
                    }
                }
            }
        }
        return grp;
    };

    std::vector<tfm::media::EpisodeGroup> groups{};
    auto seedLocalGroups = [&]() {
        groups.clear();
        orderCombo->clear();
        const struct {
            const char* label;
            tfm::media::EpisodeOrder order;
        } kLocal[]{
            {"Aired", tfm::media::EpisodeOrder::Aired},
            {"DVD", tfm::media::EpisodeOrder::Dvd},
            {"Absolute (Local)", tfm::media::EpisodeOrder::Absolute},
            {"Streaming", tfm::media::EpisodeOrder::Streaming},
            {"Digital", tfm::media::EpisodeOrder::Digital}};
        for (const auto& item : kLocal) {
            orderCombo->addItem(QString::fromLatin1(item.label),
                                static_cast<int>(groups.size()));
            groups.push_back(buildLocalGroup(item.order));
        }
    };
    seedLocalGroups();

    auto currentGroup = [&]() -> tfm::media::EpisodeGroup {
        const int idx{orderCombo->currentData().toInt()};
        if (idx >= 0 && static_cast<std::size_t>(idx) < groups.size()) {
            return groups[static_cast<std::size_t>(idx)];
        }
        return tfm::media::EpisodeGroup{};
    };

    auto refresh = [&]() {
        const auto diffs{controller_.compareEpisodeOrder(showRow, currentGroup())};
        QStringList lines{};
        for (const tfm::media::EpisodeOrderDiff& d : diffs) {
            lines.push_back(QStringLiteral("S%1E%2 -> S%3E%4  %5%6")
                                .arg(d.sourceSeason, 2, 10, QLatin1Char{'0'})
                                .arg(d.sourceEpisode, 2, 10, QLatin1Char{'0'})
                                .arg(d.targetSeason, 2, 10, QLatin1Char{'0'})
                                .arg(d.targetEpisode, 2, 10, QLatin1Char{'0'})
                                .arg(QString::fromUtf8(d.title.c_str(),
                                                       static_cast<qsizetype>(d.title.size())))
                                .arg(d.changed ? QStringLiteral("  [CHANGED]") : QString{}));
        }
        diffEdit->setPlainText(lines.join(QLatin1Char{'\n'}));
    };

    connect(fetchBtn, &QPushButton::clicked, &dlg, [&]() {
        std::vector<tfm::media::EpisodeGroup> remote{};
        QString err{};
        if (!controller_.fetchEpisodeGroups(showRow, remote, err)) {
            statusLbl->setText(err.isEmpty() ? tr("Remote fetch unavailable; using local fallback.")
                                             : err);
            return;
        }
        if (remote.empty()) {
            statusLbl->setText(tr("No remote episode groups found for this show."));
            return;
        }
        seedLocalGroups();
        const int firstRemote{orderCombo->count()};
        for (tfm::media::EpisodeGroup& grp : remote) {
            const auto slug{tfm::media::EpisodeOrdering::orderSlug(grp.order)};
            const QString label{QStringLiteral("[%1] %2 (%3 eps)")
                                    .arg(QString::fromLatin1(slug.data(),
                                                             static_cast<qsizetype>(slug.size())))
                                    .arg(QString::fromUtf8(grp.name.c_str(),
                                                           static_cast<qsizetype>(grp.name.size())))
                                    .arg(static_cast<qulonglong>(grp.entries.size()))};
            orderCombo->addItem(label, static_cast<int>(groups.size()));
            groups.push_back(std::move(grp));
        }
        orderCombo->setCurrentIndex(firstRemote);
        statusLbl->setText(tr("Loaded %1 remote episode group(s).").arg(orderCombo->count() - firstRemote));
        refresh();
    });

    auto applyBtn{std::make_unique<QPushButton>(tr("Apply Order"), &dlg)};
    connect(orderCombo, &QComboBox::currentIndexChanged, &dlg, [&](int) { refresh(); });
    connect(applyBtn.get(), &QPushButton::clicked, &dlg, [&]() {
        if (controller_.applyEpisodeOrder(showRow, currentGroup(), false)) {
            dlg.accept();
        }
    });
    root->addWidget(applyBtn.release());
    refresh();
    dlg.exec();
}

} // namespace tfm::gui
