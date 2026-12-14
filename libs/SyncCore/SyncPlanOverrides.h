/// @file SyncPlanOverrides.h
/// @brief Pure C++17 validation and application of per-row SyncPlan overrides.
#pragma once

#include <vector>

#include "SyncTypes.h"

namespace tfm::sync {

/// @class SyncPlanOverrides
/// @brief Validates and applies user per-row Push / Pull / Skip / Default overrides
///        to a previewed SyncPlan before execution.
class SyncPlanOverrides final {
public:
    /// @brief Check whether a given SyncActionOverride is physically valid for action.
    /// @details Zero heap allocations (CERT ERR55-CPP): `Push` requires `localEntry`,
    ///          `Pull` requires `remoteEntry`, and `Default`/`Skip` are always valid.
    /// @param[in] action Planned sync action to inspect.
    /// @param[in] ovr Requested override.
    /// @return True if the override can be applied safely.
    [[nodiscard]] static bool canOverride(const SyncAction& action,
                                          SyncActionOverride ovr) noexcept;

    /// @brief Apply a validated override to a single SyncAction in place.
    /// @details Zero heap allocations (CERT ERR55-CPP). Leaves action untouched when
    ///          canOverride() is false.
    /// @param[in,out] action Action to update in place.
    /// @param[in] ovr Override to apply.
    /// @return True if applied (or Default); false if invalid for this action.
    [[nodiscard]] static bool applySingle(SyncAction& action,
                                          SyncActionOverride ovr) noexcept;

    /// @brief Produce an effective SyncPlan by applying parallel per-row overrides.
    /// @details Safely bounds-checks overrides against basePlan.actions; extra entries
    ///          are ignored and missing entries default to SyncActionOverride::Default.
    /// @param[in] basePlan Original plan emitted by SyncPlanner.
    /// @param[in] overrides Parallel per-row overrides.
    /// @return New SyncPlan with all valid overrides applied.
    [[nodiscard]] static SyncPlan applyAll(
        const SyncPlan& basePlan,
        const std::vector<SyncActionOverride>& overrides);
};

} // namespace tfm::sync
