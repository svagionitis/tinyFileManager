/// @file MainWindow.cpp
/// @brief Implementation of Tier 3 Qt6 MainWindow.
#include "MainWindow.h"

#include <cstdint>

#include <memory>

#include <QAction>
#include <QComboBox>
#include <QFile>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QPoint>
#include <QPushButton>
#include <QStatusBar>
#include <QToolBar>
#include <QTreeView>
#include <QVBoxLayout>

#include "ArtworkChooserDialog.h"
#include "BadgeDelegate.h"
#include "BulkEditDialog.h"
#include "CatalogExportDialog.h"
#include "DiagnosticsDialog.h"
#include "NfoToolsDialog.h"
#include "RenamePreviewDialog.h"
#include "ScrapeMatchDialog.h"
#include "SubtitleSearchDialog.h"
#include "SyncFilterDialog.h"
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
}

void MainWindow::setupUi() {
    auto centralOwner{std::make_unique<QWidget>(this)};
    QWidget* central{centralOwner.release()};
    setCentralWidget(central);

    auto rootLayoutOwner{std::make_unique<QVBoxLayout>(central)};
    QVBoxLayout* rootLayout{rootLayoutOwner.release()};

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
    navRail_->addItem(QStringLiteral("Files"));
    navRail_->addItem(QStringLiteral("Movies"));
    navRail_->addItem(QStringLiteral("TV Shows"));
    navRail_->addItem(QStringLiteral("Music"));
    navRail_->addItem(QStringLiteral("Sync Conflicts"));
    navRail_->addItem(QStringLiteral("Duplicates"));
    navRail_->addItem(QStringLiteral("Storage Map"));
    navRail_->setMaximumWidth(180);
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

    auto syncCmpOwner{std::make_unique<SyncComparisonWidget>(controller_, centerStack_)};
    syncComparison_ = syncCmpOwner.release();
    conflictView_ = syncComparison_->conflictView();
    connect(syncComparison_, &SyncComparisonWidget::filtersRequested, this,
            &MainWindow::openSyncFilterDialog);

    centerStack_->addWidget(fileView_);
    centerStack_->addWidget(movieView_);
    centerStack_->addWidget(tvShowView_);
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
            QStringLiteral("Permanently delete %1 checked file(s) (%2)?")
                .arg(static_cast<int>(paths.size()))
                .arg(QString::fromStdString(tfm::file::formatFileSize(bytes)))};
        const QMessageBox::StandardButton ans{
            QMessageBox::warning(this, QStringLiteral("Confirm Duplicate Deletion"), msg,
                                 QMessageBox::Yes | QMessageBox::No, QMessageBox::No)};
        if (ans == QMessageBox::Yes) {
            (void)controller_.removeSelectedDuplicates();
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

    auto detailsOwner{std::make_unique<QPlainTextEdit>(inspectorTabs_)};
    detailsText_ = detailsOwner.release();
    detailsText_->setReadOnly(true);
    inspectorTabs_->addTab(detailsText_, QStringLiteral("Details"));
    connect(&controller_, &tfm::qt::FileManagerController::selectedDetailsChanged,
            detailsText_, &QPlainTextEdit::setPlainText);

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

    navRail_->setCurrentRow(0);
    statusBar()->showMessage(QStringLiteral("Ready"));

    // Top toolbar for multi-source management and scanning.
    QToolBar* toolbar{addToolBar(QStringLiteral("Library"))};
    QAction* sourcesAct{toolbar->addAction(QStringLiteral("Data Sources..."))};
    QAction* scanAllAct{toolbar->addAction(QStringLiteral("Scan All Sources"))};
    QAction* settingsAct{toolbar->addAction(QStringLiteral("Scan Settings..."))};
    QAction* artworkAct{toolbar->addAction(QStringLiteral("Artwork && Trailers..."))};
    QAction* scrapeMatchAct{toolbar->addAction(QStringLiteral("Scrape && Match..."))};
    QAction* subsAct{toolbar->addAction(QStringLiteral("Subtitles..."))};
    QAction* renameAct{toolbar->addAction(QStringLiteral("Rename Preview..."))};
    QAction* nfoAct{toolbar->addAction(QStringLiteral("NFO Tools..."))};
    QAction* diagAct{toolbar->addAction(QStringLiteral("Diagnostics..."))};
    QAction* syncFilterAct{toolbar->addAction(QStringLiteral("Sync Filters..."))};
    QAction* bulkEditAct{toolbar->addAction(QStringLiteral("Bulk Edit..."))};
    QAction* exportAct{toolbar->addAction(QStringLiteral("Export Catalog..."))};
    QAction* reprobeAct{toolbar->addAction(QStringLiteral("Re-probe Media"))};
    QAction* aspectAct{toolbar->addAction(QStringLiteral("Detect Aspect"))};
    QAction* stillAct{toolbar->addAction(QStringLiteral("Grab Still"))};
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
    connect(syncFilterAct, &QAction::triggered, this, &MainWindow::openSyncFilterDialog);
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
        facetBar_->updateMatchCount(movieProxy_.rowCount(), controller_.movieModel()->rowCount());
    }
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
    } else if (page == 2 && tvShowView_ != nullptr && tvShowView_->selectionModel() != nullptr) {
        label = QStringLiteral("TV Show(s)");
        for (const QModelIndex& idx : tvShowView_->selectionModel()->selectedRows()) {
            const QModelIndex src{tvShowProxy_.mapToSource(idx)};
            if (src.isValid()) {
                sourceRows.push_back(src.row());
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

} // namespace tfm::gui
