/// @file SyncComparisonWidget.cpp
/// @brief Implementation of FreeFileSync-style Pre-Sync Comparison Grid widget.
#include "SyncComparisonWidget.h"

#include <memory>

#include <QAbstractItemView>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QModelIndexList>
#include <QSplitter>
#include <QVBoxLayout>

#include "DisplayFormat.h"
#include "SyncPlanModel.h"
#include "ThemePalette.h"

namespace tfm::gui {

SyncComparisonWidget::SyncComparisonWidget(tfm::qt::FileManagerController& controller,
                                           QWidget* parent)
    : QWidget{parent}, controller_{controller} {
    auto rootOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* root{rootOwner.release()};

    // Row 1: Directory inputs, sync variant selector, Compare, Filters, Apply Sync.
    auto topBarOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* topBar{topBarOwner.release()};

    auto locOwner{std::make_unique<QLineEdit>(this)};
    localDirEdit_ = locOwner.release();
    localDirEdit_->setPlaceholderText(QStringLiteral("Local folder path..."));
    topBar->addWidget(localDirEdit_, 1);

    auto remOwner{std::make_unique<QLineEdit>(this)};
    remoteDirEdit_ = remOwner.release();
    remoteDirEdit_->setPlaceholderText(QStringLiteral("Remote / USB / SMB folder path..."));
    topBar->addWidget(remoteDirEdit_, 1);

    auto varOwner{std::make_unique<QComboBox>(this)};
    variantCombo_ = varOwner.release();
    variantCombo_->addItem(QStringLiteral("Two-Way"),
                           static_cast<int>(tfm::sync::SyncVariant::TwoWay));
    variantCombo_->addItem(QStringLiteral("Mirror"),
                           static_cast<int>(tfm::sync::SyncVariant::Mirror));
    variantCombo_->addItem(QStringLiteral("Update"),
                           static_cast<int>(tfm::sync::SyncVariant::Update));
    topBar->addWidget(variantCombo_);

    auto cmpBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Compare"), this)};
    QPushButton* cmpBtn{cmpBtnOwner.release()};
    topBar->addWidget(cmpBtn);

    auto fltBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Filters..."), this)};
    QPushButton* fltBtn{fltBtnOwner.release()};
    topBar->addWidget(fltBtn);

    auto appBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Apply Sync"), this)};
    applyBtn_ = appBtnOwner.release();
    applyBtn_->setEnabled(false);
    topBar->addWidget(applyBtn_);
    root->addLayout(topBar);

    // Row 2: Per-row override actions and live byte-requirement summary.
    auto ovrBarOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* ovrBar{ovrBarOwner.release()};

    auto pushBtnOwner{std::make_unique<QPushButton>(QStringLiteral("-> Push"), this)};
    QPushButton* pushBtn{pushBtnOwner.release()};
    ovrBar->addWidget(pushBtn);

    auto pullBtnOwner{std::make_unique<QPushButton>(QStringLiteral("<- Pull"), this)};
    QPushButton* pullBtn{pullBtnOwner.release()};
    ovrBar->addWidget(pullBtn);

    auto skipBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Skip"), this)};
    QPushButton* skipBtn{skipBtnOwner.release()};
    ovrBar->addWidget(skipBtn);

    auto resetBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Reset"), this)};
    QPushButton* resetBtn{resetBtnOwner.release()};
    ovrBar->addWidget(resetBtn);

    ovrBar->addStretch(1);

    auto sumOwner{std::make_unique<QLabel>(QStringLiteral("Run Compare to preview sync actions"), this)};
    summaryLabel_ = sumOwner.release();
    ovrBar->addWidget(summaryLabel_);
    root->addLayout(ovrBar);

    // Main splitter: side-by-side SyncPlan table on top, Sync Conflicts table below.
    auto splitOwner{std::make_unique<QSplitter>(Qt::Vertical, this)};
    QSplitter* split{splitOwner.release()};

    auto planViewOwner{std::make_unique<QTableView>(split)};
    planView_ = planViewOwner.release();
    planView_->setModel(controller_.syncPlanModel());
    planView_->setSelectionBehavior(QAbstractItemView::SelectRows);
    planView_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    planView_->horizontalHeader()->setStretchLastSection(true);
    planView_->verticalHeader()->setMinimumSectionSize(tfm::gui::kTableRowHeight);
    planView_->verticalHeader()->setDefaultSectionSize(tfm::gui::kTableRowHeight);
    enableSmoothScroll(planView_);
    split->addWidget(planView_);

    auto confViewOwner{std::make_unique<QTableView>(split)};
    conflictView_ = confViewOwner.release();
    conflictView_->setModel(controller_.conflictModel());
    conflictView_->setSelectionBehavior(QAbstractItemView::SelectRows);
    conflictView_->horizontalHeader()->setStretchLastSection(true);
    conflictView_->verticalHeader()->setMinimumSectionSize(tfm::gui::kTableRowHeight);
    conflictView_->verticalHeader()->setDefaultSectionSize(tfm::gui::kTableRowHeight);
    enableSmoothScroll(conflictView_);
    split->addWidget(conflictView_);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 1);
    root->addWidget(split, 1);

    connect(cmpBtn, &QPushButton::clicked, this, [this]() { static_cast<void>(triggerCompare()); });
    connect(fltBtn, &QPushButton::clicked, this, &SyncComparisonWidget::filtersRequested);
    connect(applyBtn_, &QPushButton::clicked, this, [this]() {
        static_cast<void>(controller_.applySyncPlan());
    });
    connect(pushBtn, &QPushButton::clicked, this, [this]() {
        static_cast<void>(overrideSelected(tfm::sync::SyncActionOverride::Push));
    });
    connect(pullBtn, &QPushButton::clicked, this, [this]() {
        static_cast<void>(overrideSelected(tfm::sync::SyncActionOverride::Pull));
    });
    connect(skipBtn, &QPushButton::clicked, this, [this]() {
        static_cast<void>(overrideSelected(tfm::sync::SyncActionOverride::Skip));
    });
    connect(resetBtn, &QPushButton::clicked, this, [this]() {
        controller_.syncPlanModel()->resetOverrides();
    });
    connect(controller_.syncPlanModel(), &tfm::qt::SyncPlanModel::planChanged, this,
            &SyncComparisonWidget::refreshSummary);
}

void SyncComparisonWidget::setDirectories(const QString& localDir, const QString& remoteDir) {
    if (localDirEdit_ != nullptr) {
        localDirEdit_->setText(localDir);
    }
    if (remoteDirEdit_ != nullptr) {
        remoteDirEdit_->setText(remoteDir);
    }
}

bool SyncComparisonWidget::triggerCompare() {
    if (localDirEdit_ == nullptr || remoteDirEdit_ == nullptr || variantCombo_ == nullptr) {
        return false;
    }
    const auto variant{static_cast<tfm::sync::SyncVariant>(variantCombo_->currentData().toInt())};
    return controller_.compareFolders(localDirEdit_->text().trimmed(),
                                      remoteDirEdit_->text().trimmed(),
                                      variant,
                                      tfm::sync::ConflictPolicy::ManualQueue);
}

int SyncComparisonWidget::overrideSelected(tfm::sync::SyncActionOverride ovr) {
    if (planView_ == nullptr || planView_->selectionModel() == nullptr) {
        return 0;
    }
    const QModelIndexList rows{planView_->selectionModel()->selectedRows()};
    int applied{0};
    for (const QModelIndex& idx : rows) {
        if (controller_.syncPlanModel()->setRowOverride(idx.row(), ovr)) {
            ++applied;
        }
    }
    return applied;
}

QString SyncComparisonWidget::summaryText() const {
    return (summaryLabel_ != nullptr) ? summaryLabel_->text() : QString{};
}

void SyncComparisonWidget::refreshSummary() {
    const int totalRows{controller_.syncPlanModel()->rowCount()};
    if (applyBtn_ != nullptr) {
        applyBtn_->setEnabled(totalRows > 0);
    }
    if (summaryLabel_ == nullptr) {
        return;
    }
    if (totalRows == 0) {
        summaryLabel_->setText(QStringLiteral("No pending sync actions"));
        return;
    }
    const tfm::qt::SyncPlanSummary sum{controller_.syncPlanModel()->summary()};
    summaryLabel_->setText(
        QStringLiteral("Push: %1 (%2) | Pull: %3 (%4) | Del: %5 | Skip: %6 | Conflicts: %7")
            .arg(static_cast<int>(sum.pushCount))
            .arg(QString::fromStdString(tfm::file::formatFileSize(sum.remoteRequiredBytes)))
            .arg(static_cast<int>(sum.pullCount))
            .arg(QString::fromStdString(tfm::file::formatFileSize(sum.localRequiredBytes)))
            .arg(static_cast<int>(sum.deleteCount))
            .arg(static_cast<int>(sum.skipCount))
            .arg(static_cast<int>(sum.conflictCount)));
}

} // namespace tfm::gui
