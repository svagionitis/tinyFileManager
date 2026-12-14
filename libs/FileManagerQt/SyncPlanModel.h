/// @file SyncPlanModel.h
/// @brief Qt6 QAbstractTableModel adapter for side-by-side SyncPlan preview & overrides.
#pragma once

#include <cstddef>
#include <cstdint>

#include <vector>

#include <QAbstractTableModel>
#include <QModelIndex>
#include <QObject>
#include <QVariant>

#include "SyncTypes.h"

namespace tfm::qt {

/// @struct SyncPlanSummary
/// @brief Live action counts and required destination bytes for the overridden SyncPlan.
struct SyncPlanSummary final {
    std::size_t pushCount{0U};
    std::size_t pullCount{0U};
    std::size_t deleteCount{0U};
    std::size_t skipCount{0U};
    std::size_t conflictCount{0U};
    std::uint64_t localRequiredBytes{0U};
    std::uint64_t remoteRequiredBytes{0U};
};

/// @class SyncPlanModel
/// @brief Side-by-side FreeFileSync-style table model supporting per-row checkboxes
///        and Push / Pull / Skip / Default direction overrides.
class SyncPlanModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    static constexpr int kColInclude{0};
    static constexpr int kColLocalPath{1};
    static constexpr int kColLocalSize{2};
    static constexpr int kColAction{3};
    static constexpr int kColRemotePath{4};
    static constexpr int kColRemoteSize{5};
    static constexpr int kColStatus{6};
    static constexpr int kColumnCount{7};

    static constexpr int kOverrideRole{Qt::UserRole + 1};

    /// @brief Construct an empty SyncPlanModel.
    /// @param[in] parent Optional Qt parent object.
    explicit SyncPlanModel(QObject* parent = nullptr);

    /// @brief Replace the previewed SyncPlan and reset all overrides to Default.
    /// @param[in] plan Planned actions from SyncEngine::planOnce().
    /// @param[in] deletionPolicy Active deletion policy for byte accounting.
    /// @param[in] conflictPolicy Active conflict policy for byte accounting.
    void setPlan(tfm::sync::SyncPlan plan,
                 tfm::sync::DeletionPolicy deletionPolicy = tfm::sync::DeletionPolicy::Versioning,
                 tfm::sync::ConflictPolicy conflictPolicy = tfm::sync::ConflictPolicy::ManualQueue);

    /// @brief Clear all rows and reset state.
    void clearPlan();

    /// @brief Apply a validated SyncActionOverride to a single row.
    /// @param[in] row Zero-based row index.
    /// @param[in] ovr Requested override (Default, Push, Pull, Skip).
    /// @return True if row was valid and override passed SyncPlanOverrides::canOverride().
    [[nodiscard]] bool setRowOverride(int row, tfm::sync::SyncActionOverride ovr);

    /// @brief Query the active override for a row.
    /// @param[in] row Zero-based row index.
    /// @return Current override, or SyncActionOverride::Default if out of range.
    [[nodiscard]] tfm::sync::SyncActionOverride rowOverride(int row) const noexcept;

    /// @brief Toggle all rows included (Default) or skipped (Skip).
    /// @param[in] checked True to reset all rows to Default; false to mark all Skip.
    void setAllChecked(bool checked);

    /// @brief Reset every row's override back to SyncActionOverride::Default.
    void resetOverrides();

    /// @brief Build the effective SyncPlan with all current per-row overrides applied.
    /// @return Effective SyncPlan ready for SyncEngine::executePlan().
    [[nodiscard]] tfm::sync::SyncPlan effectivePlan() const;

    /// @brief Compute live action counts and required byte totals for the effective plan.
    /// @return SyncPlanSummary snapshot.
    [[nodiscard]] SyncPlanSummary summary() const;

    /// @copydoc QAbstractTableModel::rowCount
    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex{}) const override;

    /// @copydoc QAbstractTableModel::columnCount
    [[nodiscard]] int columnCount(const QModelIndex& parent = QModelIndex{}) const override;

    /// @copydoc QAbstractTableModel::flags
    [[nodiscard]] Qt::ItemFlags flags(const QModelIndex& index) const override;

    /// @copydoc QAbstractTableModel::data
    [[nodiscard]] QVariant data(const QModelIndex& index,
                                int role = Qt::DisplayRole) const override;

    /// @copydoc QAbstractTableModel::setData
    bool setData(const QModelIndex& index, const QVariant& value, int role) override;

    /// @copydoc QAbstractTableModel::headerData
    [[nodiscard]] QVariant headerData(int section,
                                      Qt::Orientation orientation,
                                      int role = Qt::DisplayRole) const override;

signals:
    /// @brief Emitted whenever the plan or any row override changes.
    void planChanged();

private:
    [[nodiscard]] tfm::sync::SyncAction effectiveAction(std::size_t idx) const;

    tfm::sync::SyncPlan basePlan_{};
    std::vector<tfm::sync::SyncActionOverride> overrides_{};
    tfm::sync::DeletionPolicy deletionPolicy_{tfm::sync::DeletionPolicy::Versioning};
    tfm::sync::ConflictPolicy conflictPolicy_{tfm::sync::ConflictPolicy::ManualQueue};
};

} // namespace tfm::qt
