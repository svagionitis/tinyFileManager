/// @file MainWindowPages.cpp
/// @brief Workspace page builders and empty-state helpers for MainWindow.
#include "MainWindow.h"

#include <cstddef>
#include <cstdint>

#include <memory>
#include <string>

#include <QAbstractItemModel>
#include <QAction>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPoint>
#include <QPushButton>
#include <QStatusBar>
#include <QStringList>
#include <QTreeView>
#include <QVBoxLayout>

#include "BadgeDelegate.h"
#include "DisplayFormat.h"
#include "EntityEditDialog.h"
#include "MediaFilesModel.h"
#include "MovieTableModel.h"
#include "MusicTableModel.h"
#include "ThemePalette.h"
#include "TvShowTableModel.h"
#include "UiMotion.h"

namespace tfm::gui {

void MainWindow::buildMoviesPage() {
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

}

void MainWindow::buildTvShowsPage() {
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

}

void MainWindow::buildDuplicatesPage() {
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

}

void MainWindow::buildInspectorPane() {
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
    // Apply column widths after adding to the tab widget so QHeaderView retains them.
    mediaFilesView_->setColumnWidth(tfm::qt::MediaFilesModel::kColKind, 56);
    mediaFilesView_->setColumnWidth(tfm::qt::MediaFilesModel::kColPath, 160);
    mediaFilesView_->setColumnWidth(tfm::qt::MediaFilesModel::kColSize, 68);
    mediaFilesView_->setColumnWidth(tfm::qt::MediaFilesModel::kColBadges, 72);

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


} // namespace tfm::gui
