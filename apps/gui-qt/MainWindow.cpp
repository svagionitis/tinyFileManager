/// @file MainWindow.cpp
/// @brief Implementation of Tier 3 Qt6 MainWindow.
#include "MainWindow.h"

#include <memory>

#include <QFile>
#include <QHeaderView>
#include <QStatusBar>
#include <QVBoxLayout>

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

    movieProxy_.setSourceModel(controller_.movieModel());
    movieProxy_.setFilterCaseSensitivity(Qt::CaseInsensitive);
    movieProxy_.setFilterKeyColumn(-1);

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
    musicView_ = makeTable(&musicProxy_);
    conflictView_ = makeTable(controller_.conflictModel());

    centerStack_->addWidget(fileView_);
    centerStack_->addWidget(movieView_);
    centerStack_->addWidget(musicView_);
    centerStack_->addWidget(conflictView_);

    // Right inspector panel.
    auto tabsOwner{std::make_unique<QTabWidget>(mainSplitter_)};
    inspectorTabs_ = tabsOwner.release();
    inspectorTabs_->setMinimumWidth(260);
    mainSplitter_->addWidget(inspectorTabs_);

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
    musicProxy_.setFilterFixedString(text);
}

bool MainWindow::applyDarkTheme() {
    Q_INIT_RESOURCE(resources);
    QFile qss{QStringLiteral(":/themes/ThemeDark.qss")};
    if (!qss.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }
    setStyleSheet(QString::fromUtf8(qss.readAll()));
    return true;
}

} // namespace tfm::gui
