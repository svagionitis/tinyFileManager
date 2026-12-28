/// @file MainWindow.cpp
/// @brief Core shell implementation of Tier 3 Qt6 MainWindow.
#include "MainWindow.h"

#include <cstdint>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

#include <QAbstractItemModel>
#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QEvent>
#include <QFile>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeySequence>
#include <QListWidgetItem>
#include <QMenu>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSize>
#include <QSizePolicy>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include "IconFactory.h"
#include "ThemePalette.h"
#include "UiMotion.h"

static void initGuiResources() {
    Q_INIT_RESOURCE(resources);
}

namespace tfm::gui {

MainWindow::MainWindow(tfm::qt::FileManagerController& controller, QWidget* parent)
    : QMainWindow{parent}, controller_{controller} {
    setWindowTitle(QStringLiteral("tinyFileManager"));
    resize(static_cast<int>(tfm::media::WindowLayout::kDefaultWidth),
           static_cast<int>(tfm::media::WindowLayout::kDefaultHeight));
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
    navRail_->setMinimumWidth(static_cast<int>(tfm::media::WindowLayout::kMinNavWidth));
    navRail_->setMaximumWidth(static_cast<int>(tfm::media::WindowLayout::kMaxNavWidth));
    mainSplitter_->addWidget(navRail_);

    // Center pane: FacetFilterBar + stacked table views with proxy filtering.
    auto centerWrapOwner{std::make_unique<QWidget>(mainSplitter_)};
    QWidget* centerWrap{centerWrapOwner.release()};
    // Prevent mainSplitter_ from collapsing centerWrap to 0px when facetBar_ is hidden.
    centerWrap->setMinimumWidth(static_cast<int>(tfm::media::WindowLayout::kMinCenterWidth));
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

    buildMoviesPage();
    buildTvShowsPage();

    setupEmptyState(musicSlot_, musicView_, controller_.musicModel(), &musicProxy_,
                    QStringLiteral("music"), false, centerStack_);
    centerStack_->addWidget(musicSlot_.stack);
    centerStack_->addWidget(syncComparison_);


    buildDuplicatesPage();

    // Storage Map page (index 6): interactive Cushion Treemap, Sunburst, and Icicle views.
    auto mapOwner{std::make_unique<StorageMapWidget>(controller_, centerStack_)};
    storageMap_ = mapOwner.release();
    centerStack_->addWidget(storageMap_);


    buildInspectorPane();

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
    QAction* scraperCfgAct{addMenuAct(toolsMenu_, IconId::Lock, tr("Scraper Settings..."))};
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
    connect(scraperCfgAct, &QAction::triggered, this, &MainWindow::openScraperSettingsDialog);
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


} // namespace tfm::gui
