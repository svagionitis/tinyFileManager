/// @file SyncPlanner.h
/// @brief FreeFileSync-inspired 3-way sync planner with SHA-256 move detection.
#pragma once

#include <cstddef>
#include <cstdint>

#include <vector>

#include "SyncFilter.h"
#include "SyncTypes.h"

namespace tfm::sync {

/// @class SyncPlanner
/// @brief Computes deterministic SyncPlans from baseline, local, and remote manifests.
class SyncPlanner final {
public:
    /// @brief Build a 3-way SyncPlan with variant rules and SHA-256 move detection.
    /// @param[in] baseline Last-synced snapshot (SyncStateDb).
    /// @param[in] local Current local snapshot.
    /// @param[in] remote Current remote snapshot.
    /// @param[in] variant Sync direction policy (TwoWay, Mirror, Update).
    /// @param[in] mtimeToleranceMs Tolerance window for FAT/SMB timestamps.
    /// @return Computed SyncPlan.
    [[nodiscard]] static SyncPlan plan(const std::vector<SyncEntry>& baseline,
                                       const std::vector<SyncEntry>& local,
                                       const std::vector<SyncEntry>& remote,
                                       SyncVariant variant,
                                       std::int64_t mtimeToleranceMs = 2000);

    /// @brief Build a filtered 3-way SyncPlan applying global and per-pair filters symmetrically.
    /// @details Excluded entries are stripped from baseline, local, and remote before diffing
    ///          so previously-synced excluded files never generate false Delete actions.
    /// @param[in] baseline Last-synced snapshot (SyncStateDb).
    /// @param[in] local Current local snapshot.
    /// @param[in] remote Current remote snapshot.
    /// @param[in] variant Sync direction policy (TwoWay, Mirror, Update).
    /// @param[in] mtimeToleranceMs Tolerance window for FAT/SMB timestamps.
    /// @param[in] globalFilter Global include/exclude, size, and time-span filter.
    /// @param[in] pairFilter Per-folder-pair filter (InheritAndMerge or OverrideGlobal).
    /// @param[in] nowEpochMs Deterministic UTC epoch ms for modification-age filters.
    /// @param[out] outFilteredOut Optional count of unique excluded paths.
    /// @return Computed SyncPlan containing only accepted paths.
    [[nodiscard]] static SyncPlan planFiltered(const std::vector<SyncEntry>& baseline,
                                               const std::vector<SyncEntry>& local,
                                               const std::vector<SyncEntry>& remote,
                                               SyncVariant variant,
                                               std::int64_t mtimeToleranceMs,
                                               const SyncFilterSet& globalFilter,
                                               const FolderPairFilter& pairFilter,
                                               std::int64_t nowEpochMs,
                                               std::size_t* outFilteredOut = nullptr);
};

} // namespace tfm::sync
