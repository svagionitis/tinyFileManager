/// @file MainWindow.cpp
/// @brief Implementation of Tier 3 Qt6 MainWindow.
#include "MainWindow.h"

#include <memory>

#include <QAction>
#include <QFile>
#include <QHeaderView>
#include <QPoint>
#include <QStatusBar>
#include <QToolBar>
#include <QVBoxLayout>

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
    navRail_->setMaximumWidth(180);
    mainSplitter_->addWidget(navRail_);

    // Center stacked table views with proxy filtering.
    auto stackOwner{std::make_unique<QStackedWidget>(mainSplitter_)};
    centerStack_ = stackOwner.release();
    mainSplitter_->addWidget(centerStack_);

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
        view->horizontalHeader()->setStretchLastSection(true);
        return view;
    };

    fileView_ = makeTable(&fileProxy_);
    movieView_ = makeTable(&movieProxy_);
    tvShowView_ = makeTable(&tvShowProxy_);
    musicView_ = makeTable(&musicProxy_);
    conflictView_ = makeTable(controller_.conflictModel());

    centerStack_->addWidget(fileView_);
    centerStack_->addWidget(movieView_);
    centerStack_->addWidget(tvShowView_);
    centerStack_->addWidget(musicView_);
    centerStack_->addWidget(conflictView_);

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

    auto detailsOwner{std::make_unique<QPlainTextEdit>(inspectorTabs_)};
    detailsText_ = detailsOwner.release();
    detailsText_->setReadOnly(true);
    inspectorTabs_->addTab(detailsText_, QStringLiteral("Details"));

    auto nfoOwner{std::make_unique<QPlainTextEdit>(inspectorTabs_)};
    nfoPreview_ = nfoOwner.release();
    nfoPreview_->setReadOnly(true);
    inspectorTabs_->addTab(nfoPreview_, QStringLiteral("Raw NFO"));

    auto trafficOwner{std::make_unique<TrafficInspectorWidget>(256U, inspectorTabs_)};
    trafficInspector_ = trafficOwner.release();
    inspectorTabs_->addTab(trafficInspector_, QStringLiteral("Traffic"));

    connect(navRail_, &QListWidget::currentRowChanged, this, &MainWindow::selectPage);
    connect(filterEdit_, &QLineEdit::textChanged, this, &MainWindow::setFilterText);

    navRail_->setCurrentRow(0);
    statusBar()->showMessage(QStringLiteral("Ready"));

    // Top toolbar for multi-source management and scanning.
    QToolBar* toolbar{addToolBar(QStringLiteral("Library"))};
    QAction* sourcesAct{toolbar->addAction(QStringLiteral("Data Sources..."))};
    QAction* scanAllAct{toolbar->addAction(QStringLiteral("Scan All Sources"))};
    QAction* settingsAct{toolbar->addAction(QStringLiteral("Scan Settings..."))};
    connect(sourcesAct, &QAction::triggered, this, &MainWindow::openDataSourcesDialog);
    connect(scanAllAct, &QAction::triggered, &controller_,
            &tfm::qt::FileManagerController::scanAllSources);
    connect(settingsAct, &QAction::triggered, this, &MainWindow::openScanSettingsDialog);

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
    movieProxy_.setFilterFixedString(text);
    tvShowProxy_.setFilterFixedString(text);
    musicProxy_.setFilterFixedString(text);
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

} // namespace tfm::gui
