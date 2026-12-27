/// @file TaskPopupDialog.cpp
/// @brief Implementation of anchored TaskPopupDialog showing remaining jobs.
#include "TaskPopupDialog.h"

#include <cstdint>

#include <memory>

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QVBoxLayout>

#include "ThemePalette.h"

namespace tfm::gui {

TaskPopupDialog::TaskPopupDialog(tfm::qt::FileManagerController& controller, QWidget* parent)
    : QDialog{parent, Qt::Popup}, controller_{controller} {
    setWindowTitle(QStringLiteral("Background Jobs"));
    resize(520, 260);

    auto rootOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* root{rootOwner.release()};

    auto headerOwner{std::make_unique<QLabel>(QStringLiteral("Active & Remaining Jobs"), this)};
    root->addWidget(headerOwner.release());

    auto tableOwner{std::make_unique<QTableView>(this)};
    tableView_ = tableOwner.release();
    tableView_->setModel(controller_.taskListModel());
    tableView_->setSelectionBehavior(QAbstractItemView::SelectRows);
    tableView_->setSelectionMode(QAbstractItemView::SingleSelection);
    tableView_->horizontalHeader()->setStretchLastSection(true);
    tableView_->verticalHeader()->setMinimumSectionSize(tfm::gui::kTableRowHeight);
    tableView_->verticalHeader()->setDefaultSectionSize(tfm::gui::kTableRowHeight);
    enableSmoothScroll(tableView_);
    root->addWidget(tableView_, 1);

    auto btnRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* btnRow{btnRowOwner.release()};
    root->addLayout(btnRow);

    auto cancelSelOwner{std::make_unique<QPushButton>(QStringLiteral("Cancel Selected"), this)};
    cancelSelBtn_ = cancelSelOwner.release();
    btnRow->addWidget(cancelSelBtn_);

    auto cancelAllOwner{std::make_unique<QPushButton>(QStringLiteral("Cancel All"), this)};
    cancelAllBtn_ = cancelAllOwner.release();
    btnRow->addWidget(cancelAllBtn_);

    auto clearOwner{std::make_unique<QPushButton>(QStringLiteral("Clear Finished"), this)};
    clearBtn_ = clearOwner.release();
    btnRow->addWidget(clearBtn_);

    connect(cancelSelBtn_, &QPushButton::clicked, this, [this]() {
        const QModelIndex idx{tableView_->currentIndex()};
        if (idx.isValid()) {
            const std::uint64_t id{controller_.taskListModel()->taskIdAt(idx.row())};
            if (id > 0U) {
                static_cast<void>(controller_.cancelTask(id));
            }
        }
    });
    connect(cancelAllBtn_, &QPushButton::clicked, this, [this]() {
        controller_.cancelAllTasks();
    });
    connect(clearBtn_, &QPushButton::clicked, this, [this]() {
        controller_.pruneFinishedTasks();
    });
}

} // namespace tfm::gui
