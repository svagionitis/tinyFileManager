/// @file SyncPlanModel.cpp
/// @brief Implementation of side-by-side SyncPlanModel with per-row overrides.
#include "SyncPlanModel.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <utility>
#include <vector>

#include <QString>

#include "DisplayFormat.h"
#include "FreeSpaceChecker.h"
#include "SyncPlanOverrides.h"

namespace tfm::qt {

namespace {

QString actionLabel(tfm::sync::SyncActionKind kind) {
    switch (kind) {
        case tfm::sync::SyncActionKind::PushFile:
            return QStringLiteral("-> Push");
        case tfm::sync::SyncActionKind::PullFile:
            return QStringLiteral("<- Pull");
        case tfm::sync::SyncActionKind::MoveRemote:
            return QStringLiteral("-> Move");
        case tfm::sync::SyncActionKind::MoveLocal:
            return QStringLiteral("<- Move");
        case tfm::sync::SyncActionKind::DeleteLocal:
            return QStringLiteral("x Del Local");
        case tfm::sync::SyncActionKind::DeleteRemote:
            return QStringLiteral("x Del Remote");
        case tfm::sync::SyncActionKind::Conflict:
            return QStringLiteral("! Conflict");
        case tfm::sync::SyncActionKind::NoOp:
        default:
            return QStringLiteral("- Skip");
    }
}

QString statusLabel(const tfm::sync::SyncAction& effective, tfm::sync::SyncActionOverride ovr) {
    if (ovr == tfm::sync::SyncActionOverride::Skip ||
        effective.kind == tfm::sync::SyncActionKind::NoOp) {
        return QStringLiteral("Skipped");
    }
    if (ovr != tfm::sync::SyncActionOverride::Default) {
        return QStringLiteral("Overridden");
    }
    if (effective.kind == tfm::sync::SyncActionKind::Conflict) {
        return QStringLiteral("Conflict");
    }
    return QStringLiteral("Planned");
}

} // namespace

SyncPlanModel::SyncPlanModel(QObject* parent) : QAbstractTableModel{parent} {}

void SyncPlanModel::setPlan(tfm::sync::SyncPlan plan,
                            tfm::sync::DeletionPolicy deletionPolicy,
                            tfm::sync::ConflictPolicy conflictPolicy) {
    beginResetModel();
    basePlan_ = std::move(plan);
    overrides_.assign(basePlan_.actions.size(), tfm::sync::SyncActionOverride::Default);
    deletionPolicy_ = deletionPolicy;
    conflictPolicy_ = conflictPolicy;
    endResetModel();
    emit planChanged();
}

void SyncPlanModel::clearPlan() {
    beginResetModel();
    basePlan_.actions.clear();
    overrides_.clear();
    endResetModel();
    emit planChanged();
}

bool SyncPlanModel::setRowOverride(int row, tfm::sync::SyncActionOverride ovr) {
    if (row < 0 || static_cast<std::size_t>(row) >= basePlan_.actions.size()) {
        return false;
    }
    const std::size_t idx{static_cast<std::size_t>(row)};
    if (!tfm::sync::SyncPlanOverrides::canOverride(basePlan_.actions[idx], ovr)) {
        return false;
    }
    if (overrides_[idx] == ovr) {
        return true;
    }
    overrides_[idx] = ovr;
    emit dataChanged(index(row, 0), index(row, kColumnCount - 1));
    emit planChanged();
    return true;
}

tfm::sync::SyncActionOverride SyncPlanModel::rowOverride(int row) const noexcept {
    if (row < 0 || static_cast<std::size_t>(row) >= overrides_.size()) {
        return tfm::sync::SyncActionOverride::Default;
    }
    return overrides_[static_cast<std::size_t>(row)];
}

void SyncPlanModel::setAllChecked(bool checked) {
    if (overrides_.empty()) {
        return;
    }
    const tfm::sync::SyncActionOverride target{
        checked ? tfm::sync::SyncActionOverride::Default : tfm::sync::SyncActionOverride::Skip};
    overrides_.assign(basePlan_.actions.size(), target);
    emit dataChanged(index(0, 0), index(static_cast<int>(overrides_.size()) - 1, kColumnCount - 1));
    emit planChanged();
}

void SyncPlanModel::resetOverrides() {
    setAllChecked(true);
}

tfm::sync::SyncPlan SyncPlanModel::effectivePlan() const {
    return tfm::sync::SyncPlanOverrides::applyAll(basePlan_, overrides_);
}

SyncPlanSummary SyncPlanModel::summary() const {
    const tfm::sync::SyncPlan eff{effectivePlan()};
    SyncPlanSummary out{};
    for (const tfm::sync::SyncAction& a : eff.actions) {
        switch (a.kind) {
            case tfm::sync::SyncActionKind::PushFile:
            case tfm::sync::SyncActionKind::MoveRemote:
                ++out.pushCount;
                break;
            case tfm::sync::SyncActionKind::PullFile:
            case tfm::sync::SyncActionKind::MoveLocal:
                ++out.pullCount;
                break;
            case tfm::sync::SyncActionKind::DeleteLocal:
            case tfm::sync::SyncActionKind::DeleteRemote:
                ++out.deleteCount;
                break;
            case tfm::sync::SyncActionKind::Conflict:
                ++out.conflictCount;
                break;
            case tfm::sync::SyncActionKind::NoOp:
                ++out.skipCount;
                break;
        }
    }
    const tfm::sync::SpaceRequirement req{
        tfm::sync::FreeSpaceChecker::computeRequired(eff, deletionPolicy_, conflictPolicy_, 0U)};
    out.localRequiredBytes = req.localBytes;
    out.remoteRequiredBytes = req.remoteBytes;
    return out;
}

int SyncPlanModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(basePlan_.actions.size());
}

int SyncPlanModel::columnCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return kColumnCount;
}

Qt::ItemFlags SyncPlanModel::flags(const QModelIndex& index) const {
    if (!index.isValid()) {
        return Qt::NoItemFlags;
    }
    Qt::ItemFlags baseFlags{Qt::ItemIsEnabled | Qt::ItemIsSelectable};
    if (index.column() == kColInclude) {
        baseFlags |= Qt::ItemIsUserCheckable;
    }
    return baseFlags;
}

tfm::sync::SyncAction SyncPlanModel::effectiveAction(std::size_t idx) const {
    tfm::sync::SyncAction action{basePlan_.actions[idx]};
    static_cast<void>(tfm::sync::SyncPlanOverrides::applySingle(action, overrides_[idx]));
    return action;
}

QVariant SyncPlanModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 ||
        static_cast<std::size_t>(index.row()) >= basePlan_.actions.size()) {
        return QVariant{};
    }
    const std::size_t idx{static_cast<std::size_t>(index.row())};
    const tfm::sync::SyncAction eff{effectiveAction(idx)};
    const tfm::sync::SyncActionOverride ovr{overrides_[idx]};

    if (role == kOverrideRole) {
        return static_cast<int>(ovr);
    }

    if (role == Qt::CheckStateRole && index.column() == kColInclude) {
        const bool included{eff.kind != tfm::sync::SyncActionKind::NoOp};
        return included ? Qt::Checked : Qt::Unchecked;
    }

    if (role != Qt::DisplayRole) {
        return QVariant{};
    }

    switch (index.column()) {
        case kColInclude:
            return QString{};
        case kColLocalPath:
            return eff.localEntry.has_value()
                ? QString::fromUtf8(eff.localEntry->path.str().c_str())
                : QStringLiteral("(missing)");
        case kColLocalSize:
            return eff.localEntry.has_value()
                ? QString::fromStdString(tfm::file::formatFileSize(eff.localEntry->size.value()))
                : QStringLiteral("-");
        case kColAction:
            return actionLabel(eff.kind);
        case kColRemotePath:
            return eff.remoteEntry.has_value()
                ? QString::fromUtf8(eff.remoteEntry->path.str().c_str())
                : QStringLiteral("(missing)");
        case kColRemoteSize:
            return eff.remoteEntry.has_value()
                ? QString::fromStdString(tfm::file::formatFileSize(eff.remoteEntry->size.value()))
                : QStringLiteral("-");
        case kColStatus:
            return statusLabel(eff, ovr);
        default:
            return QVariant{};
    }
}

bool SyncPlanModel::setData(const QModelIndex& index, const QVariant& value, int role) {
    if (!index.isValid() || index.column() != kColInclude || role != Qt::CheckStateRole) {
        return false;
    }
    const bool checked{value.toInt() == Qt::Checked};
    return setRowOverride(index.row(),
                          checked ? tfm::sync::SyncActionOverride::Default
                                  : tfm::sync::SyncActionOverride::Skip);
}

QVariant SyncPlanModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return QVariant{};
    }
    switch (section) {
        case kColInclude:
            return QStringLiteral("Use");
        case kColLocalPath:
            return QStringLiteral("Local Path");
        case kColLocalSize:
            return QStringLiteral("Local Size");
        case kColAction:
            return QStringLiteral("Action");
        case kColRemotePath:
            return QStringLiteral("Remote Path");
        case kColRemoteSize:
            return QStringLiteral("Remote Size");
        case kColStatus:
            return QStringLiteral("Status");
        default:
            return QVariant{};
    }
}

} // namespace tfm::qt
