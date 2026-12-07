/// @file SyncPlanner.h
/// @brief FreeFileSync-inspired 3-way sync planner with SHA-256 move detection.
#pragma once

#include <cstdint>

#include <vector>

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
};

} // namespace tfm::sync
