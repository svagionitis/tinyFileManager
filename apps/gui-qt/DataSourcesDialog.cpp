/// @file DataSourcesDialog.cpp
/// @brief Implementation of multi-source DataSourcesDialog.
#include "DataSourcesDialog.h"

#include <memory>

#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QVBoxLayout>

#include "ThemePalette.h"

namespace tfm::gui {

DataSourcesDialog::DataSourcesDialog(tfm::qt::FileManagerController& controller, QWidget* parent)
    : QDialog{parent}, controller_{controller} {
    setWindowTitle(QStringLiteral("Scan Data Sources"));
    resize(620, 340);

    auto rootOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* root{rootOwner.release()};

    auto tableOwner{std::make_unique<QTableView>(this)};
    tableView_ = tableOwner.release();
    tableView_->setModel(controller_.dataSourceModel());
    tableView_->setSelectionBehavior(QAbstractItemView::SelectRows);
    tableView_->setSelectionMode(QAbstractItemView::SingleSelection);
    tableView_->horizontalHeader()->setStretchLastSection(true);
    enableSmoothScroll(tableView_);
    root->addWidget(tableView_, 1);

    auto addRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* addRow{addRowOwner.release()};
    root->addLayout(addRow);

    auto pathOwner{std::make_unique<QLineEdit>(this)};
    pathEdit_ = pathOwner.release();
    pathEdit_->setPlaceholderText(QStringLiteral("Folder path to scan..."));
    addRow->addWidget(pathEdit_, 1);

    auto kindOwner{std::make_unique<QComboBox>(this)};
    kindCombo_ = kindOwner.release();
    kindCombo_->addItem(QStringLiteral("Files"),
                        static_cast<int>(tfm::media::DataSourceKind::GenericFiles));
    kindCombo_->addItem(QStringLiteral("Movies"),
                        static_cast<int>(tfm::media::DataSourceKind::Movies));
    kindCombo_->addItem(QStringLiteral("TV Shows"),
                        static_cast<int>(tfm::media::DataSourceKind::TvShows));
    kindCombo_->addItem(QStringLiteral("Music"),
                        static_cast<int>(tfm::media::DataSourceKind::Music));
    addRow->addWidget(kindCombo_);

    auto browseOwner{std::make_unique<QPushButton>(QStringLiteral("Browse..."), this)};
    browseBtn_ = browseOwner.release();
    addRow->addWidget(browseBtn_);

    auto addBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Add"), this)};
    addBtn_ = addBtnOwner.release();
    addRow->addWidget(addBtn_);

    auto footerOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* footer{footerOwner.release()};
    root->addLayout(footer);

    auto removeOwner{std::make_unique<QPushButton>(QStringLiteral("Remove Selected"), this)};
    removeBtn_ = removeOwner.release();
    footer->addWidget(removeBtn_);

    auto scanOwner{std::make_unique<QPushButton>(QStringLiteral("Scan All Sources"), this)};
    scanAllBtn_ = scanOwner.release();
    footer->addWidget(scanAllBtn_);

    auto dataLocOwner{std::make_unique<QLabel>(
        QStringLiteral("Config: %1\nCatalog DB: %2")
            .arg(controller_.configPath())
            .arg(controller_.catalogDbPath()),
        this)};
    root->addWidget(dataLocOwner.release());

    connect(browseBtn_, &QPushButton::clicked, this, [this]() {
        const QString dir{QFileDialog::getExistingDirectory(
            this, QStringLiteral("Select Scan Folder"))};
        if (!dir.isEmpty()) {
            pathEdit_->setText(dir);
        }
    });

    connect(addBtn_, &QPushButton::clicked, this, [this]() {
        const auto kind{static_cast<tfm::media::DataSourceKind>(
            kindCombo_->currentData().toInt())};
        if (controller_.addDataSource(pathEdit_->text().trimmed(), kind)) {
            pathEdit_->clear();
        }
    });

    connect(removeBtn_, &QPushButton::clicked, this, [this]() {
        const QModelIndex idx{tableView_->currentIndex()};
        if (idx.isValid()) {
            static_cast<void>(controller_.removeDataSource(idx.row()));
        }
    });

    connect(scanAllBtn_, &QPushButton::clicked, this, [this]() {
        controller_.scanAllSources();
    });
}

} // namespace tfm::gui
