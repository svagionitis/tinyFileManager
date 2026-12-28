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
#include <QApplication>
#include <QComboBox>
#include <QCheckBox>
#include <QCloseEvent>
#include <QDate>
#include <QDialog>
#include <QEvent>
#include <QFile>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeySequence>
#include <QListWidgetItem>
#include <QMenu>
#include <QMessageBox>
#include <QPoint>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSize>
#include <QSizePolicy>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

#include "ArtworkChooserDialog.h"
#include "BadgeDelegate.h"
#include "BulkEditDialog.h"
#include "CatalogExportDialog.h"
#include "DiagnosticsDialog.h"
#include "EntityEditDialog.h"
#include "EpisodeOrderDialog.h"
#include "IconFactory.h"
#include "KodiRpcDialog.h"
#include "MediaServerDialog.h"
#include "MissingEpisodesDialog.h"
#include "NfoToolsDialog.h"
#include "PostProcessDialog.h"
#include "RenamePreviewDialog.h"
#include "ScrapeMatchDialog.h"
#include "SubtitleSearchDialog.h"
#include "SyncFilterDialog.h"
#include "ThemePalette.h"
#include "TraktSyncDialog.h"
#include "UiMotion.h"
#include "DisplayFormat.h"
#include "FileTableModel.h"
#include "MediaFilesModel.h"
#include "MovieTableModel.h"
#include "MusicTableModel.h"
#include "TvShowTableModel.h"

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
        animateReveal(recoveryBanner_, false);
    });

    auto filterOwner{std::make_unique<QLineEdit>(central)};
    filterEdit_ = filterOwner.release();
    filterEdit_->setObjectName(QStringLiteral("filterEdit"));
    filterEdit_->setClearButtonEnabled(true);
    filterEdit_->setPlaceholderText(tr("Filter files, movies, music... (Ctrl+F)"));
    rootLayout->addWidget(filterEdit_);

    auto splitterOwner{std::make_unique<QSplitter>(central)};
    mainSplitter_ = splitterOwner.release();
    mainSplitter_->setObjectName(QStringLiteral("mainSplitter"));
    mainSplitter_->setChildrenCollapsible(false);
    rootLayout->addWidget(mainSplitter_, 1);

    // Left navigation rail.
    auto railOwner{std::make_unique<QListWidget>(mainSplitter_)};
    navRail_ = railOwner.release();
    navRail_->setObjectName(QStringLiteral("navRail"));
    navRail_->setUniformItemSizes(true);
    navRail_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    navRail_->setTextElideMode(Qt::ElideRight);
    enableSmoothScroll(navRail_);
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
    navRail_->setMinimumWidth(160);
    navRail_->setMaximumWidth(200);
    mainSplitter_->addWidget(navRail_);

    // Center pane: FacetFilterBar + stacked table views with proxy filtering.
    auto centerWrapOwner{std::make_unique<QWidget>(mainSplitter_)};
    QWidget* centerWrap{centerWrapOwner.release()};
    // Prevent mainSplitter_ from collapsing centerWrap to 0px when facetBar_ is hidden.
    centerWrap->setMinimumWidth(320);
    auto centerLayoutOwner{std::make_unique<QVBoxLayout>(centerWrap)};
    QVBoxLayout* centerLayout{centerLayoutOwner.release()};
    centerLayout->setContentsMargins(0, 0, 0, 0);

    auto facetOwner{std::make_unique<FacetFilterBar>(centerWrap)};
    facetBar_ = facetOwner.release();
    facetBar_->setVisible(false);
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
        view->horizontalHeader()->setStretchLastSection(false);
        view->verticalHeader()->setMinimumSectionSize(tfm::gui::kTableRowHeight);
        view->verticalHeader()->setDefaultSectionSize(tfm::gui::kTableRowHeight);
        enableSmoothScroll(view);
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

    setupEmptyState(fileSlot_, fileView_, controller_.fileModel(), &fileProxy_,
                    QStringLiteral("file"), false, centerStack_);
    centerStack_->addWidget(fileSlot_.stack);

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
    movieSetTreeView_->setUniformRowHeights(true);
    enableSmoothScroll(movieSetTreeView_);
    movieSetTreeModel_.setMovies(controller_.movieModel()->movies());

    setupEmptyState(movieSlot_, movieView_, controller_.movieModel(), &movieProxy_,
                    QStringLiteral("movie"), true, moviePage);
    movieLayout->addWidget(movieSlot_.stack, 1);
    movieLayout->addWidget(movieSetTreeView_, 1);
    centerStack_->addWidget(moviePage);

    connect(setsToggleBtn, &QPushButton::toggled, this, [this](bool useSets) {
        if (useSets) {
            movieSetTreeModel_.setMovies(controller_.movieModel()->movies());
        }
        if (movieSlot_.stack != nullptr) {
            movieSlot_.stack->setVisible(!useSets);
        }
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
    tvShowTreeView_->setUniformRowHeights(true);
    enableSmoothScroll(tvShowTreeView_);
    tvShowTreeModel_.setShows(controller_.tvShowModel()->shows());

    setupEmptyState(tvSlot_, tvShowView_, controller_.tvShowModel(), &tvShowProxy_,
                    QStringLiteral("tv"), true, tvPage);
    tvLayout->addWidget(tvSlot_.stack, 1);
    tvLayout->addWidget(tvShowTreeView_, 1);
    centerStack_->addWidget(tvPage);

    connect(treeToggle, &QPushButton::toggled, this, [this](bool useTree) {
        if (useTree) {
            tvShowTreeModel_.setShows(controller_.tvShowModel()->shows());
        }
        if (tvSlot_.stack != nullptr) {
            tvSlot_.stack->setVisible(!useTree);
        }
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

    setupEmptyState(musicSlot_, musicView_, controller_.musicModel(), &musicProxy_,
                    QStringLiteral("music"), false, centerStack_);
    centerStack_->addWidget(musicSlot_.stack);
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
    duplicateView_->setUniformRowHeights(true);
    enableSmoothScroll(duplicateView_);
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

    // Right inspector panel (hidden until selection or explicit toggle).
    auto tabsOwner{std::make_unique<QTabWidget>(mainSplitter_)};
    inspectorTabs_ = tabsOwner.release();
    inspectorTabs_->setObjectName(QStringLiteral("inspectorTabs"));
    inspectorTabs_->setUsesScrollButtons(false);
    inspectorTabs_->setMinimumWidth(260);
    mainSplitter_->addWidget(inspectorTabs_);

    // Give extra horizontal space to the center pane and keep rail labels untruncated.
    mainSplitter_->setStretchFactor(0, 0);
    mainSplitter_->setStretchFactor(1, 1);
    mainSplitter_->setStretchFactor(2, 0);
    mainSplitter_->setSizes({170, 670, 260});

    auto mediaFilesOwner{std::make_unique<QTableView>(inspectorTabs_)};
    mediaFilesView_ = mediaFilesOwner.release();
    mediaFilesView_->setModel(controller_.mediaFilesModel());
    mediaFilesView_->setSelectionBehavior(QAbstractItemView::SelectRows);
    QHeaderView* mfHeader{mediaFilesView_->horizontalHeader()};
    mfHeader->setStretchLastSection(false);
    // Avoid ResizeToContents and Stretch lock; keep all columns user-resizable.
    mfHeader->setSectionResizeMode(tfm::qt::MediaFilesModel::kColKind, QHeaderView::Interactive);
    mfHeader->setSectionResizeMode(tfm::qt::MediaFilesModel::kColPath, QHeaderView::Interactive);
    mfHeader->setSectionResizeMode(tfm::qt::MediaFilesModel::kColSize, QHeaderView::Interactive);
    mfHeader->setSectionResizeMode(tfm::qt::MediaFilesModel::kColBadges, QHeaderView::Interactive);
    mediaFilesView_->setColumnWidth(tfm::qt::MediaFilesModel::kColKind, 56);
    mediaFilesView_->setColumnWidth(tfm::qt::MediaFilesModel::kColPath, 160);
    mediaFilesView_->setColumnWidth(tfm::qt::MediaFilesModel::kColSize, 68);
    mediaFilesView_->setColumnWidth(tfm::qt::MediaFilesModel::kColBadges, 72);
    mediaFilesView_->setColumnHidden(tfm::qt::MediaFilesModel::kColModified, true);
    mediaFilesView_->verticalHeader()->setMinimumSectionSize(tfm::gui::kTableRowHeight);
    mediaFilesView_->verticalHeader()->setDefaultSectionSize(tfm::gui::kTableRowHeight);
    enableSmoothScroll(mediaFilesView_);
    auto movieBadgeDel{std::make_unique<BadgeDelegate>(tfm::qt::MovieTableModel::kBadgesRole, this)};
    movieView_->setItemDelegateForColumn(tfm::qt::MovieTableModel::kColBadges, movieBadgeDel.release());
    auto movieWatchedDel{std::make_unique<BadgeDelegate>(
        DelegateMode::StatusDot, Qt::DisplayRole, this)};
    movieView_->setItemDelegateForColumn(tfm::qt::MovieTableModel::kColWatched, movieWatchedDel.release());
    auto tvStatusDel{std::make_unique<BadgeDelegate>(
        DelegateMode::StatusDot, Qt::DisplayRole, this)};
    tvShowView_->setItemDelegateForColumn(tfm::qt::TvShowTableModel::kColStatus, tvStatusDel.release());
    auto musicBadgeDel{std::make_unique<BadgeDelegate>(tfm::qt::MusicTableModel::kBadgesRole, this)};
    musicView_->setItemDelegateForColumn(tfm::qt::MusicTableModel::kColBadges, musicBadgeDel.release());
    auto filesBadgeDel{std::make_unique<BadgeDelegate>(tfm::qt::MediaFilesModel::kBadgesRole, this)};
    mediaFilesView_->setItemDelegateForColumn(tfm::qt::MediaFilesModel::kColBadges, filesBadgeDel.release());

    auto enableHover = [](QAbstractItemView* view) {
        if ((view != nullptr) && (view->viewport() != nullptr)) {
            view->viewport()->setMouseTracking(true);
        }
    };
    enableHover(movieView_);
    enableHover(tvShowView_);
    enableHover(musicView_);
    enableHover(mediaFilesView_);
    inspectorTabs_->addTab(mediaFilesView_, tr("Files"));

    connect(movieView_->selectionModel(), &QItemSelectionModel::currentRowChanged, this,
            [this](const QModelIndex& curr, const QModelIndex&) {
                if (curr.isValid()) {
                    controller_.selectMovie(movieProxy_.mapToSource(curr).row());
                    setInspectorVisible(true);
                }
            });
    connect(tvShowView_->selectionModel(), &QItemSelectionModel::currentRowChanged, this,
            [this](const QModelIndex& curr, const QModelIndex&) {
                if (curr.isValid()) {
                    controller_.selectTvShow(tvShowProxy_.mapToSource(curr).row());
                    setInspectorVisible(true);
                }
            });
    connect(musicView_->selectionModel(), &QItemSelectionModel::currentRowChanged, this,
            [this](const QModelIndex& curr, const QModelIndex&) {
                if (curr.isValid()) {
                    controller_.selectSong(musicProxy_.mapToSource(curr).row());
                    setInspectorVisible(true);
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
    inspectorTabs_->addTab(visualInspector_, tr("Details"));
    connect(&controller_, &tfm::qt::FileManagerController::selectedInspectorChanged,
            this, [this]() {
                visualInspector_->setInspectorData(controller_.selectedInspector());
            });

    auto nfoOwner{std::make_unique<QPlainTextEdit>(inspectorTabs_)};
    nfoPreview_ = nfoOwner.release();
    nfoPreview_->setReadOnly(true);
    inspectorTabs_->addTab(nfoPreview_, tr("NFO"));

    auto trafficOwner{std::make_unique<TrafficInspectorWidget>(256U, inspectorTabs_)};
    trafficInspector_ = trafficOwner.release();
    inspectorTabs_->addTab(trafficInspector_, tr("Traffic"));
    inspectorTabs_->setTabVisible(3, false);
    inspectorTabs_->setVisible(false);

    connect(inspectorTabs_, &QTabWidget::currentChanged, this, [this](int idx) {
        if (inspectorTabs_ != nullptr) {
            animateTabFade(inspectorTabs_->widget(idx));
        }
    });

    auto timerOwner{std::make_unique<QTimer>(this)};
    filterDebounceTimer_ = timerOwner.release();
    filterDebounceTimer_->setSingleShot(true);
    filterDebounceTimer_->setInterval(kFilterDebounceMs);
    connect(filterDebounceTimer_, &QTimer::timeout, this, [this]() {
        if (filterEdit_ != nullptr) {
            setFilterText(filterEdit_->text());
        }
    });
    connect(navRail_, &QListWidget::currentRowChanged, this, &MainWindow::selectPage);
    connect(filterEdit_, &QLineEdit::textChanged, this, [this](const QString&) {
        if (filterDebounceTimer_ != nullptr) {
            filterDebounceTimer_->start();
        }
    });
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

    // Top toolbar with primary labelled actions and grouped secondary menus.
    setWindowIcon(loadIcon(IconId::AppGui));
    setupToolbar();

    // Clickable bottom progress bar + anchored remaining-jobs popup (tinyMediaManager style).
    auto taskBarOwner{std::make_unique<TaskProgressBarWidget>(this)};
    taskBar_ = taskBarOwner.release();
    statusBar()->addPermanentWidget(taskBar_);

    auto popupOwner{std::make_unique<TaskPopupDialog>(controller_, this)};
    taskPopup_ = popupOwner.release();
    connect(taskBar_, &TaskProgressBarWidget::clicked, this, &MainWindow::toggleTaskPopup);

    restoreWindowLayout();
}

void MainWindow::setupToolbar() {
    mainToolBar_ = addToolBar(tr("Library"));
    mainToolBar_->setObjectName(QStringLiteral("libraryToolBar"));
    mainToolBar_->setMovable(false);
    mainToolBar_->setFloatable(false);
    mainToolBar_->setIconSize(QSize{16, 16});
    mainToolBar_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);

    auto addPrimary = [this](IconId iconId, const QString& label, const QString& tip) -> QAction* {
        QAction* act{mainToolBar_->addAction(loadIcon(iconId), label)};
        act->setToolTip(tip);
        act->setMenuRole(QAction::NoRole);
        return act;
    };

    QAction* sourcesAct{addPrimary(IconId::Database, tr("Sources"), tr("Data Sources..."))};
    scanAllAct_ = addPrimary(IconId::ScanRefresh, tr("Scan"), tr("Scan All Sources (F5 / Ctrl+R)"));
    QAction* scrapeMatchAct{addPrimary(IconId::Search, tr("Scrape"), tr("Scrape && Match..."))};
    QAction* renameAct{addPrimary(IconId::Rename, tr("Rename"), tr("Rename Preview..."))};
    QAction* editAct{addPrimary(IconId::Edit, tr("Edit"), tr("Edit..."))};

    connect(sourcesAct, &QAction::triggered, this, &MainWindow::openDataSourcesDialog);
    connect(scanAllAct_, &QAction::triggered, &controller_,
            &tfm::qt::FileManagerController::scanAllSources);
    connect(scrapeMatchAct, &QAction::triggered, this, &MainWindow::openScrapeMatchDialog);
    connect(renameAct, &QAction::triggered, this, &MainWindow::openRenameDialog);
    connect(editAct, &QAction::triggered, this, &MainWindow::openEntityEditDialog);

    auto spacerOwner{std::make_unique<QWidget>(mainToolBar_)};
    spacerOwner->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    mainToolBar_->addWidget(spacerOwner.release());

    auto makeMenuBtn = [this](const QString& title,
                              const QString& btnName,
                              const QString& menuName,
                              QMenu*& outMenu) -> QToolButton* {
        auto btnOwner{std::make_unique<QToolButton>(mainToolBar_)};
        QToolButton* btn{btnOwner.release()};
        btn->setObjectName(btnName);
        btn->setText(title);
        btn->setPopupMode(QToolButton::InstantPopup);
        btn->setToolButtonStyle(Qt::ToolButtonTextOnly);
        auto menuOwner{std::make_unique<QMenu>(btn)};
        outMenu = menuOwner.release();
        outMenu->setObjectName(menuName);
        btn->setMenu(outMenu);
        mainToolBar_->addWidget(btn);
        return btn;
    };

    auto addMenuAct = [](QMenu* menu, IconId iconId, const QString& text) -> QAction* {
        QAction* act{menu->addAction(loadIcon(iconId), text)};
        // Prevent platform plugins from relocating Settings/Diagnostics out of menus.
        act->setMenuRole(QAction::NoRole);
        return act;
    };

    mediaMenuBtn_ = makeMenuBtn(
        tr("Media"), QStringLiteral("mediaMenuBtn"), QStringLiteral("mediaMenu"), mediaMenu_);
    QAction* artworkAct{addMenuAct(mediaMenu_, IconId::Image, tr("Artwork && Trailers..."))};
    QAction* subsAct{addMenuAct(mediaMenu_, IconId::Subtitles, tr("Subtitles..."))};
    QAction* bulkEditAct{addMenuAct(mediaMenu_, IconId::BulkEdit, tr("Bulk Edit..."))};
    mediaMenu_->addSeparator();
    QAction* reprobeAct{addMenuAct(mediaMenu_, IconId::Probe, tr("Re-probe Media"))};
    QAction* aspectAct{addMenuAct(mediaMenu_, IconId::AspectRatio, tr("Detect Aspect"))};
    QAction* stillAct{addMenuAct(mediaMenu_, IconId::Camera, tr("Grab Still"))};

    toolsMenuBtn_ = makeMenuBtn(
        tr("Tools"), QStringLiteral("toolsMenuBtn"), QStringLiteral("toolsMenu"), toolsMenu_);
    QAction* nfoAct{addMenuAct(toolsMenu_, IconId::Code, tr("NFO Tools..."))};
    QAction* exportAct{addMenuAct(toolsMenu_, IconId::Export, tr("Export Catalog..."))};
    QAction* postAct{addMenuAct(toolsMenu_, IconId::Terminal, tr("Post-Process..."))};
    toolsMenu_->addSeparator();
    QAction* settingsAct{addMenuAct(toolsMenu_, IconId::Sliders, tr("Scan Settings..."))};
    QAction* diagAct{addMenuAct(toolsMenu_, IconId::Wrench, tr("Diagnostics..."))};
    toolsMenu_->addSeparator();
    inspectorToggleAct_ = toolsMenu_->addAction(tr("Show Inspector"));
    inspectorToggleAct_->setObjectName(QStringLiteral("toggleInspectorAct"));
    inspectorToggleAct_->setCheckable(true);
    inspectorToggleAct_->setChecked(false);
    inspectorToggleAct_->setMenuRole(QAction::NoRole);
    trafficToggleAct_ = toolsMenu_->addAction(tr("Show Traffic Inspector"));
    trafficToggleAct_->setObjectName(QStringLiteral("toggleTrafficAct"));
    trafficToggleAct_->setCheckable(true);
    trafficToggleAct_->setChecked(false);
    trafficToggleAct_->setMenuRole(QAction::NoRole);

    connect(inspectorToggleAct_, &QAction::toggled, this,
            [this](bool checked) { setInspectorVisible(checked); });
    connect(trafficToggleAct_, &QAction::toggled, this, [this](bool checked) {
        if (inspectorTabs_ == nullptr) {
            return;
        }
        // Capture before hiding tab 3; Qt otherwise shifts currentIndex to tab 2 first.
        const bool wasOnTraffic{inspectorTabs_->currentIndex() == 3};
        inspectorTabs_->setTabVisible(3, checked);
        if (checked) {
            setInspectorVisible(true);
            inspectorTabs_->setCurrentIndex(3);
        } else if (wasOnTraffic) {
            inspectorTabs_->setCurrentIndex(0);
        }
    });

    syncMenuBtn_ = makeMenuBtn(
        tr("Sync"), QStringLiteral("syncMenuBtn"), QStringLiteral("syncMenu"), syncMenu_);
    QAction* traktAct{addMenuAct(syncMenu_, IconId::CloudSync, tr("Trakt Sync..."))};
    QAction* kodiAct{addMenuAct(syncMenu_, IconId::Cast, tr("Kodi..."))};
    QAction* serverAct{addMenuAct(syncMenu_, IconId::Server, tr("Server..."))};
    syncMenu_->addSeparator();
    QAction* syncFilterAct{addMenuAct(syncMenu_, IconId::Filter, tr("Sync Filters..."))};

    connect(artworkAct, &QAction::triggered, this, &MainWindow::openArtworkDialog);
    connect(subsAct, &QAction::triggered, this, &MainWindow::openSubtitleDialog);
    connect(bulkEditAct, &QAction::triggered, this, &MainWindow::openBulkEditDialog);
    connect(reprobeAct, &QAction::triggered, this, &MainWindow::reprobeSelected);
    connect(aspectAct, &QAction::triggered, this, &MainWindow::detectSelectedAspect);
    connect(stillAct, &QAction::triggered, this, &MainWindow::grabSelectedStill);
    connect(nfoAct, &QAction::triggered, this, &MainWindow::openNfoToolsDialog);
    connect(exportAct, &QAction::triggered, this, &MainWindow::openExportDialog);
    connect(postAct, &QAction::triggered, this, &MainWindow::openPostProcessDialog);
    connect(settingsAct, &QAction::triggered, this, &MainWindow::openScanSettingsDialog);
    connect(diagAct, &QAction::triggered, this, &MainWindow::openDiagnosticsDialog);
    connect(traktAct, &QAction::triggered, this, &MainWindow::openTraktSyncDialog);
    connect(kodiAct, &QAction::triggered, this, &MainWindow::openKodiDialog);
    connect(serverAct, &QAction::triggered, this, &MainWindow::openServerDialog);
    connect(syncFilterAct, &QAction::triggered, this, &MainWindow::openSyncFilterDialog);
    setupShortcuts();
}

void MainWindow::setupShortcuts() {
    if (scanAllAct_ != nullptr) {
        scanAllAct_->setShortcuts({QKeySequence{Qt::Key_F5}, QKeySequence{Qt::CTRL | Qt::Key_R}});
        scanAllAct_->setShortcutContext(Qt::WindowShortcut);
    }
    if (inspectorToggleAct_ != nullptr) {
        inspectorToggleAct_->setShortcut(QKeySequence{Qt::CTRL | Qt::Key_I});
        inspectorToggleAct_->setShortcutContext(Qt::WindowShortcut);
    }

    auto focusOwner{std::make_unique<QShortcut>(QKeySequence{Qt::CTRL | Qt::Key_F}, this)};
    QShortcut* focusSc{focusOwner.release()};
    focusSc->setObjectName(QStringLiteral("shortcutFocusFilter"));
    focusSc->setContext(Qt::WindowShortcut);
    connect(focusSc, &QShortcut::activated, this, [this]() {
        if (filterEdit_ != nullptr) {
            filterEdit_->setFocus(Qt::ShortcutFocusReason);
            filterEdit_->selectAll();
        }
    });

    if (filterEdit_ != nullptr) {
        // Scope Esc to filterEdit_ so dialogs/popups keep their own Esc handling.
        auto clearOwner{std::make_unique<QShortcut>(QKeySequence{Qt::Key_Escape}, filterEdit_)};
        QShortcut* clearSc{clearOwner.release()};
        clearSc->setObjectName(QStringLiteral("shortcutClearFilter"));
        clearSc->setContext(Qt::WidgetShortcut);
        connect(clearSc, &QShortcut::activated, this, [this]() {
            if (filterEdit_ != nullptr && !filterEdit_->text().isEmpty()) {
                filterEdit_->clear();
                setFilterText(QString{});
            }
        });
    }

    for (int i{0}; i < 7; ++i) {
        auto pageOwner{std::make_unique<QShortcut>(QKeySequence{Qt::CTRL | (Qt::Key_1 + i)}, this)};
        QShortcut* pageSc{pageOwner.release()};
        pageSc->setObjectName(QStringLiteral("shortcutPage%1").arg(i + 1));
        pageSc->setContext(Qt::WindowShortcut);
        connect(pageSc, &QShortcut::activated, this, [this, i]() {
            if (navRail_ != nullptr && i < navRail_->count()) {
                navRail_->setCurrentRow(i);
            }
        });
    }
}

void MainWindow::setInspectorVisible(bool visible) {
    if (inspectorTabs_ == nullptr) {
        return;
    }
    if (inspectorToggleAct_ != nullptr) {
        const QSignalBlocker blocker{inspectorToggleAct_};
        inspectorToggleAct_->setChecked(visible);
    }
    inspectorTabs_->setVisible(visible);
    if (visible && mainSplitter_ != nullptr) {
        QList<int> sizes{mainSplitter_->sizes()};
        if (sizes.size() == 3 && sizes[2] < 260) {
            const int deficit{260 - sizes[2]};
            sizes[2] = 260;
            sizes[1] = std::max(320, sizes[1] - deficit);
            mainSplitter_->setSizes(sizes);
        }
    }
}

void MainWindow::setupEmptyState(EmptyStateSlot& slot,
                                 QTableView* view,
                                 QAbstractItemModel* source,
                                 QAbstractItemModel* proxy,
                                 const QString& prefix,
                                 bool hasFacets,
                                 QWidget* parent) {
    slot.source = source;
    slot.proxy = proxy;
    slot.hasFacets = hasFacets;

    auto stackOwner{std::make_unique<QStackedWidget>(parent)};
    slot.stack = stackOwner.release();
    slot.stack->setObjectName(prefix + QStringLiteral("PageStack"));
    slot.stack->addWidget(view);

    auto emptyOwner{std::make_unique<QWidget>(slot.stack)};
    QWidget* emptyPage{emptyOwner.release()};
    emptyPage->setObjectName(prefix + QStringLiteral("EmptyPage"));
    auto emptyLayoutOwner{std::make_unique<QVBoxLayout>(emptyPage)};
    QVBoxLayout* emptyLayout{emptyLayoutOwner.release()};
    emptyLayout->addStretch(1);

    auto emptyLblOwner{std::make_unique<QLabel>(emptyPage)};
    slot.label = emptyLblOwner.release();
    slot.label->setObjectName(prefix + QStringLiteral("EmptyLabel"));
    slot.label->setAlignment(Qt::AlignCenter);
    emptyLayout->addWidget(slot.label);

    auto emptyBtnOwner{std::make_unique<QPushButton>(emptyPage)};
    slot.button = emptyBtnOwner.release();
    slot.button->setObjectName(prefix + QStringLiteral("EmptyBtn"));
    emptyLayout->addWidget(slot.button, 0, Qt::AlignHCenter);
    emptyLayout->addStretch(1);
    slot.stack->addWidget(emptyPage);

    EmptyStateSlot* slotPtr{&slot};
    connect(slot.button, &QPushButton::clicked, this, [this, slotPtr]() {
        if (slotPtr->source != nullptr && slotPtr->source->rowCount() == 0) {
            openDataSourcesDialog();
            return;
        }
        if (filterEdit_ != nullptr) {
            filterEdit_->clear();
        }
        setFilterText(QString{});
        if (slotPtr->hasFacets && facetBar_ != nullptr) {
            facetBar_->clearFilters();
        }
    });

    auto onChanged = [this, slotPtr]() { updateEmptyState(*slotPtr); };
    if (source != nullptr) {
        connect(source, &QAbstractItemModel::modelReset, this, onChanged);
        connect(source, &QAbstractItemModel::rowsInserted, this, onChanged);
        connect(source, &QAbstractItemModel::rowsRemoved, this, onChanged);
    }
    if (proxy != nullptr) {
        connect(proxy, &QAbstractItemModel::modelReset, this, onChanged);
        connect(proxy, &QAbstractItemModel::rowsInserted, this, onChanged);
        connect(proxy, &QAbstractItemModel::rowsRemoved, this, onChanged);
        connect(proxy, &QAbstractItemModel::layoutChanged, this, onChanged);
    }
    updateEmptyState(slot);
}

void MainWindow::updateEmptyState(EmptyStateSlot& slot) {
    if (slot.stack == nullptr || slot.label == nullptr || slot.button == nullptr) {
        return;
    }
    if (slot.source == nullptr || slot.source->rowCount() == 0) {
        slot.label->setText(tr("No sources scanned yet"));
        slot.button->setText(tr("Add Data Source..."));
        slot.stack->setCurrentIndex(1);
        return;
    }
    if (slot.proxy != nullptr && slot.proxy->rowCount() == 0) {
        slot.label->setText(tr("No items match the current filter"));
        slot.button->setText(tr("Clear Filter"));
        slot.stack->setCurrentIndex(1);
        return;
    }
    slot.stack->setCurrentIndex(0);
}

void MainWindow::updateFilterChrome(int page) {
    if (filterEdit_ == nullptr) {
        return;
    }
    const bool filterable{page >= 0 && page <= 3};
    filterEdit_->setVisible(filterable);
    switch (page) {
        case 0:
            filterEdit_->setPlaceholderText(tr("Filter files... (Ctrl+F)"));
            break;
        case 1:
            filterEdit_->setPlaceholderText(tr("Filter movies... (Ctrl+F)"));
            break;
        case 2:
            filterEdit_->setPlaceholderText(tr("Filter TV shows... (Ctrl+F)"));
            break;
        case 3:
            filterEdit_->setPlaceholderText(tr("Filter music... (Ctrl+F)"));
            break;
        default:
            break;
    }
}

void MainWindow::selectPage(int index) {
    if ((centerStack_ != nullptr) && (index >= 0) && (index < centerStack_->count())) {
        const bool isMedia{index == 1 || index == 2};
        centerStack_->setCurrentIndex(index);
        updateFilterChrome(index);
        if (facetBar_ != nullptr) {
            facetBar_->setVisible(isMedia);
        }
        if (isMedia) {
            syncFacetOptions();
            applyFacetFilter();
        }
    }
}

int MainWindow::currentPage() const noexcept {
    return (centerStack_ != nullptr) ? centerStack_->currentIndex() : -1;
}

void MainWindow::setFilterText(const QString& text) {
    if (filterDebounceTimer_ != nullptr) {
        filterDebounceTimer_->stop();
    }
    if (filterEdit_ != nullptr && filterEdit_->text() != text) {
        // Keep filterEdit_ in sync so applyFacetFilter() reads the programmatic query.
        const QSignalBlocker blocker{filterEdit_};
        filterEdit_->setText(text);
    }
    fileProxy_.setFilterFixedString(text);
    musicProxy_.setFilterFixedString(text);
    applyFacetFilter();
}

bool MainWindow::hasPendingFilter() const noexcept {
    return (filterDebounceTimer_ != nullptr) && filterDebounceTimer_->isActive();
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
    const int page{currentPage()};
    if (facetBar_ != nullptr && (page == 1 || page == 2)) {
        if (page == 2) {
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
    if (qApp == nullptr) {
        return false;
    }
    return tfm::gui::applyDarkTheme(*qApp);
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
        auto applyWidths = [view](const std::vector<int>& widths) {
            QHeaderView* header{view->horizontalHeader()};
            header->setStretchLastSection(false);
            for (std::size_t col{0U}; col < widths.size(); ++col) {
                const int c{static_cast<int>(col)};
                // Keep all columns Interactive so users can resize freely without ResizeToContents.
                header->setSectionResizeMode(c, QHeaderView::Interactive);
                view->setColumnWidth(c, widths[col]);
            }
        };
        if (tableKey == QStringLiteral("files")) {
            applyWidths({480, 72, 88, 140});
        } else if (tableKey == QStringLiteral("movies")) {
            applyWidths({280, 64, 80, 76, 180});
        } else if (tableKey == QStringLiteral("tvshows")) {
            applyWidths({280, 64, 76, 80, 120});
        } else if (tableKey == QStringLiteral("music")) {
            applyWidths({160, 160, 56, 240, 80, 160});
        } else {
            sampleResizeColumns(view);
        }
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
    animateReveal(recoveryBanner_, pending);
    if (pending && (recoveryLabel_ != nullptr)) {
        const QString path{controller_.pendingRenameJournalPath()};
        recoveryLabel_->setText(
            QStringLiteral("Interrupted batch rename detected (%1).").arg(path));
    }
}

void MainWindow::restoreWindowLayout() {
    tfm::media::WindowLayout layout{controller_.windowLayout()};
    layout.normalize();
    lastInspectorWidth_ = layout.inspectorWidth;
    resize(static_cast<int>(layout.width), static_cast<int>(layout.height));

    const bool showTraffic{layout.trafficVisible};
    const bool showInspector{layout.inspectorVisible || showTraffic};
    if (trafficToggleAct_ != nullptr) {
        const QSignalBlocker blocker{trafficToggleAct_};
        trafficToggleAct_->setChecked(showTraffic);
    }
    if (inspectorTabs_ != nullptr) {
        inspectorTabs_->setTabVisible(3, showTraffic);
        if (showTraffic) {
            inspectorTabs_->setCurrentIndex(3);
        }
    }
    setInspectorVisible(showInspector);

    if (mainSplitter_ != nullptr) {
        if (showInspector) {
            mainSplitter_->setSizes({static_cast<int>(layout.navWidth),
                                     static_cast<int>(layout.centerWidth),
                                     static_cast<int>(layout.inspectorWidth)});
        } else {
            mainSplitter_->setSizes({static_cast<int>(layout.navWidth),
                                     static_cast<int>(layout.centerWidth) +
                                         static_cast<int>(layout.inspectorWidth),
                                     0});
        }
    }
}

void MainWindow::captureWindowLayout() {
    tfm::media::WindowLayout layout{};
    const int w{width()};
    const int h{height()};
    layout.width = (w > 0 && w <= 65535) ? static_cast<std::uint16_t>(w)
                                         : tfm::media::WindowLayout::kDefaultWidth;
    layout.height = (h > 0 && h <= 65535) ? static_cast<std::uint16_t>(h)
                                          : tfm::media::WindowLayout::kDefaultHeight;
    layout.trafficVisible = (trafficToggleAct_ != nullptr) && trafficToggleAct_->isChecked();
    layout.inspectorVisible =
        ((inspectorToggleAct_ != nullptr) && inspectorToggleAct_->isChecked()) ||
        layout.trafficVisible;
    layout.inspectorWidth = lastInspectorWidth_;

    if (mainSplitter_ != nullptr) {
        const QList<int> sizes{mainSplitter_->sizes()};
        if (sizes.size() == 3) {
            if (sizes[0] > 0 && sizes[0] <= 65535) {
                layout.navWidth = static_cast<std::uint16_t>(sizes[0]);
            }
            if (sizes[1] > 0 && sizes[1] <= 65535) {
                layout.centerWidth = static_cast<std::uint16_t>(sizes[1]);
            }
            if (layout.inspectorVisible && sizes[2] >= tfm::media::WindowLayout::kMinInspectorWidth &&
                sizes[2] <= 65535) {
                layout.inspectorWidth = static_cast<std::uint16_t>(sizes[2]);
                lastInspectorWidth_ = layout.inspectorWidth;
            }
        }
    }
    layout.normalize();
    controller_.saveWindowLayout(layout);
}

void MainWindow::closeEvent(QCloseEvent* event) {
    captureWindowLayout();
    QMainWindow::closeEvent(event);
}

void MainWindow::changeEvent(QEvent* event) {
    if (event != nullptr && event->type() == QEvent::LanguageChange) {
        retranslateUi();
    }
    QMainWindow::changeEvent(event);
}

void MainWindow::retranslateUi() {
    updateFilterChrome(currentPage());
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
        inspectorTabs_->setTabText(0, tr("Files"));
        inspectorTabs_->setTabText(1, tr("Details"));
        inspectorTabs_->setTabText(2, tr("NFO"));
        inspectorTabs_->setTabText(3, tr("Traffic"));
    }
    if (inspectorToggleAct_ != nullptr) {
        inspectorToggleAct_->setText(tr("Show Inspector"));
    }
    if (trafficToggleAct_ != nullptr) {
        trafficToggleAct_->setText(tr("Show Traffic Inspector"));
    }
    if (mainToolBar_ != nullptr) {
        mainToolBar_->setWindowTitle(tr("Library"));
    }
    if (mediaMenuBtn_ != nullptr) {
        mediaMenuBtn_->setText(tr("Media"));
    }
    if (toolsMenuBtn_ != nullptr) {
        toolsMenuBtn_->setText(tr("Tools"));
    }
    if (syncMenuBtn_ != nullptr) {
        syncMenuBtn_->setText(tr("Sync"));
    }
    updateEmptyState(fileSlot_);
    updateEmptyState(movieSlot_);
    updateEmptyState(tvSlot_);
    updateEmptyState(musicSlot_);
}

int MainWindow::currentShowRow() const noexcept {
    if ((tvShowTreeView_ != nullptr) && tvShowTreeView_->isVisible() &&
        tvShowTreeView_->currentIndex().isValid()) {
        const tfm::qt::TvNodeRef ref{tvShowTreeModel_.nodeRefAt(tvShowTreeView_->currentIndex())};
        if (ref.showIdx >= 0) {
            return ref.showIdx;
        }
    }
    if ((tvShowView_ != nullptr) && tvShowView_->currentIndex().isValid()) {
        return tvShowProxy_.mapToSource(tvShowView_->currentIndex()).row();
    }
    return 0;
}

void MainWindow::openKodiDialog() {
    KodiRpcDialog dlg{controller_, this};
    dlg.exec();
}

void MainWindow::openServerDialog() {
    MediaServerDialog dlg{controller_, this};
    dlg.exec();
}

void MainWindow::openMissingEpisodesDialog() {
    const int showRow{currentShowRow()};
    if (controller_.tvShowModel()->showAt(showRow) == nullptr) {
        statusBar()->showMessage(tr("Select a TV show first"));
        return;
    }
    MissingEpisodesDialog dlg{controller_, showRow, this};
    dlg.exec();
}

void MainWindow::openEpisodeOrderDialog() {
    const int showRow{currentShowRow()};
    if (controller_.tvShowModel()->showAt(showRow) == nullptr) {
        statusBar()->showMessage(tr("Select a TV show first"));
        return;
    }
    EpisodeOrderDialog dlg{controller_, showRow, this};
    dlg.exec();
}

} // namespace tfm::gui
