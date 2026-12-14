/// @file SyncPlanOverrides.cpp
/// @brief Implementation of zero-heap SyncActionOverride validation and plan rewriting.
#include "SyncPlanOverrides.h"

#include <cstddef>

#include <vector>

namespace tfm::sync {

bool SyncPlanOverrides::canOverride(const SyncAction& action, SyncActionOverride ovr) noexcept {
    if (ovr == SyncActionOverride::Default || ovr == SyncActionOverride::Skip) {
        return true;
    }
    if (ovr == SyncActionOverride::Push) {
        return action.localEntry.has_value();
    }
    if (ovr == SyncActionOverride::Pull) {
        return action.remoteEntry.has_value();
    }
    return false;
}

bool SyncPlanOverrides::applySingle(SyncAction& action, SyncActionOverride ovr) noexcept {
    if (!canOverride(action, ovr)) {
        return false;
    }
    if (ovr == SyncActionOverride::Default) {
        return true;
    }
    if (ovr == SyncActionOverride::Skip) {
        action.kind = SyncActionKind::NoOp;
        action.conflictKind = ConflictKind::None;
        action.moveFromPath.reset();
        return true;
    }
    if (ovr == SyncActionOverride::Push) {
        action.kind = SyncActionKind::PushFile;
        action.conflictKind = ConflictKind::None;
        action.moveFromPath.reset();
        return true;
    }
    if (ovr == SyncActionOverride::Pull) {
        action.kind = SyncActionKind::PullFile;
        action.conflictKind = ConflictKind::None;
        action.moveFromPath.reset();
        return true;
    }
    return false;
}

SyncPlan SyncPlanOverrides::applyAll(const SyncPlan& basePlan,
                                     const std::vector<SyncActionOverride>& overrides) {
    SyncPlan result{basePlan};
    const std::size_t count{
        (overrides.size() < result.actions.size()) ? overrides.size() : result.actions.size()};
    for (std::size_t i{0U}; i < count; ++i) {
        static_cast<void>(applySingle(result.actions[i], overrides[i]));
    }
    return result;
}

} // namespace tfm::sync
