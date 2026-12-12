/// @file SyncPlanner.cpp
/// @brief Implementation of 3-way SyncPlanner with SHA-256 move/rename detection.
#include "SyncPlanner.h"

#include <cstddef>
#include <cstdint>

#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace tfm::sync {

namespace {

[[nodiscard]] std::int64_t absDiff(std::int64_t a, std::int64_t b) noexcept {
    return (a >= b) ? (a - b) : (b - a);
}

[[nodiscard]] bool entriesMatch(const SyncEntry& lhs,
                                const SyncEntry& rhs,
                                std::int64_t mtimeToleranceMs) noexcept {
    if (!lhs.hash.isZero() && !rhs.hash.isZero()) {
        return lhs.hash == rhs.hash;
    }
    return (lhs.size == rhs.size) &&
           (absDiff(lhs.mtime.value(), rhs.mtime.value()) <= mtimeToleranceMs);
}

void indexEntries(const std::vector<SyncEntry>& list,
                  std::map<std::string, SyncEntry>& outMap,
                  std::set<std::string>& allPaths) {
    for (const SyncEntry& e : list) {
        if (e.deleted) {
            continue;
        }
        outMap[e.path.str()] = e;
        allPaths.insert(e.path.str());
    }
}

[[nodiscard]] SyncAction planTwoWay(const SyncEntry* base,
                                    const SyncEntry* loc,
                                    const SyncEntry* rem,
                                    std::int64_t mtimeTol) {
    SyncAction act{};
    if ((loc != nullptr) && (rem != nullptr)) {
        if (entriesMatch(*loc, *rem, mtimeTol)) {
            act.kind = SyncActionKind::NoOp;
            return act;
        }
        if (base == nullptr) {
            act.kind = SyncActionKind::Conflict;
            act.conflictKind = ConflictKind::BothModified;
            act.localEntry = *loc;
            act.remoteEntry = *rem;
            return act;
        }
        const bool locSameAsBase{entriesMatch(*loc, *base, mtimeTol)};
        const bool remSameAsBase{entriesMatch(*rem, *base, mtimeTol)};
        if (locSameAsBase && !remSameAsBase) {
            act.kind = SyncActionKind::PullFile;
            act.remoteEntry = *rem;
            return act;
        }
        if (!locSameAsBase && remSameAsBase) {
            act.kind = SyncActionKind::PushFile;
            act.localEntry = *loc;
            return act;
        }
        act.kind = SyncActionKind::Conflict;
        act.conflictKind = ConflictKind::BothModified;
        act.localEntry = *loc;
        act.remoteEntry = *rem;
        return act;
    }

    if ((loc != nullptr) && (rem == nullptr)) {
        if (base == nullptr) {
            act.kind = SyncActionKind::PushFile;
            act.localEntry = *loc;
            return act;
        }
        if (entriesMatch(*loc, *base, mtimeTol)) {
            act.kind = SyncActionKind::DeleteLocal;
            act.localEntry = *loc;
            return act;
        }
        act.kind = SyncActionKind::Conflict;
        act.conflictKind = ConflictKind::ModifyDelete;
        act.localEntry = *loc;
        return act;
    }

    if ((loc == nullptr) && (rem != nullptr)) {
        if (base == nullptr) {
            act.kind = SyncActionKind::PullFile;
            act.remoteEntry = *rem;
            return act;
        }
        if (entriesMatch(*rem, *base, mtimeTol)) {
            act.kind = SyncActionKind::DeleteRemote;
            act.remoteEntry = *rem;
            return act;
        }
        act.kind = SyncActionKind::Conflict;
        act.conflictKind = ConflictKind::ModifyDelete;
        act.remoteEntry = *rem;
        return act;
    }

    act.kind = SyncActionKind::NoOp;
    return act;
}

void collapseMoves(std::vector<SyncAction>& actions) {
    std::vector<bool> consumed(actions.size(), false);

    // Collapse DeleteRemote(old) + PushFile(new) with identical SHA-256 -> MoveRemote.
    for (std::size_t i{0U}; i < actions.size(); ++i) {
        if (consumed[i] || (actions[i].kind != SyncActionKind::PushFile) ||
            !actions[i].localEntry.has_value() || actions[i].localEntry->hash.isZero()) {
            continue;
        }
        for (std::size_t j{0U}; j < actions.size(); ++j) {
            if (consumed[j] || (actions[j].kind != SyncActionKind::DeleteRemote) ||
                !actions[j].remoteEntry.has_value()) {
                continue;
            }
            if (actions[i].localEntry->hash == actions[j].remoteEntry->hash) {
                actions[i].kind = SyncActionKind::MoveRemote;
                actions[i].moveFromPath = actions[j].remoteEntry->path;
                consumed[j] = true;
                break;
            }
        }
    }

    // Collapse DeleteLocal(old) + PullFile(new) with identical SHA-256 -> MoveLocal.
    for (std::size_t i{0U}; i < actions.size(); ++i) {
        if (consumed[i] || (actions[i].kind != SyncActionKind::PullFile) ||
            !actions[i].remoteEntry.has_value() || actions[i].remoteEntry->hash.isZero()) {
            continue;
        }
        for (std::size_t j{0U}; j < actions.size(); ++j) {
            if (consumed[j] || (actions[j].kind != SyncActionKind::DeleteLocal) ||
                !actions[j].localEntry.has_value()) {
                continue;
            }
            if (actions[i].remoteEntry->hash == actions[j].localEntry->hash) {
                actions[i].kind = SyncActionKind::MoveLocal;
                actions[i].moveFromPath = actions[j].localEntry->path;
                consumed[j] = true;
                break;
            }
        }
    }

    std::vector<SyncAction> compacted{};
    compacted.reserve(actions.size());
    for (std::size_t i{0U}; i < actions.size(); ++i) {
        if (!consumed[i]) {
            compacted.push_back(std::move(actions[i]));
        }
    }
    actions = std::move(compacted);
}

} // namespace

SyncPlan SyncPlanner::plan(const std::vector<SyncEntry>& baseline,
                           const std::vector<SyncEntry>& local,
                           const std::vector<SyncEntry>& remote,
                           SyncVariant variant,
                           std::int64_t mtimeToleranceMs) {
    std::map<std::string, SyncEntry> baseMap{};
    std::map<std::string, SyncEntry> localMap{};
    std::map<std::string, SyncEntry> remoteMap{};
    std::set<std::string> allPaths{};

    indexEntries(baseline, baseMap, allPaths);
    indexEntries(local, localMap, allPaths);
    indexEntries(remote, remoteMap, allPaths);

    SyncPlan result{};
    result.actions.reserve(allPaths.size());

    for (const std::string& p : allPaths) {
        const auto bIt{baseMap.find(p)};
        const auto lIt{localMap.find(p)};
        const auto rIt{remoteMap.find(p)};

        const SyncEntry* base{(bIt != baseMap.end()) ? &bIt->second : nullptr};
        const SyncEntry* loc{(lIt != localMap.end()) ? &lIt->second : nullptr};
        const SyncEntry* rem{(rIt != remoteMap.end()) ? &rIt->second : nullptr};

        SyncAction act{};
        if (variant == SyncVariant::TwoWay) {
            act = planTwoWay(base, loc, rem, mtimeToleranceMs);
        } else if (variant == SyncVariant::Mirror) {
            if ((loc != nullptr) &&
                ((rem == nullptr) || !entriesMatch(*loc, *rem, mtimeToleranceMs))) {
                act.kind = SyncActionKind::PushFile;
                act.localEntry = *loc;
            } else if ((loc == nullptr) && (rem != nullptr)) {
                act.kind = SyncActionKind::DeleteRemote;
                act.remoteEntry = *rem;
            }
        } else {
            // SyncVariant::Update (additive only; never deletes).
            if ((loc != nullptr) && (rem == nullptr)) {
                act.kind = SyncActionKind::PushFile;
                act.localEntry = *loc;
            } else if ((loc != nullptr) && (rem != nullptr) &&
                       !entriesMatch(*loc, *rem, mtimeToleranceMs) &&
                       (loc->mtime.value() > rem->mtime.value() + mtimeToleranceMs)) {
                act.kind = SyncActionKind::PushFile;
                act.localEntry = *loc;
            }
        }

        if (act.kind != SyncActionKind::NoOp) {
            result.actions.push_back(std::move(act));
        }
    }

    collapseMoves(result.actions);
    return result;
}

SyncPlan SyncPlanner::planFiltered(const std::vector<SyncEntry>& baseline,
                                   const std::vector<SyncEntry>& local,
                                   const std::vector<SyncEntry>& remote,
                                   SyncVariant variant,
                                   std::int64_t mtimeToleranceMs,
                                   const SyncFilterSet& globalFilter,
                                   const FolderPairFilter& pairFilter,
                                   std::int64_t nowEpochMs,
                                   std::size_t* outFilteredOut) {
    if (outFilteredOut != nullptr) {
        *outFilteredOut = 0U;
    }
    const bool noGlobal{globalFilter.isDefault()};
    const bool noPair{pairFilter.filter.isDefault()};
    if (noGlobal && noPair) {
        return plan(baseline, local, remote, variant, mtimeToleranceMs);
    }

    std::set<std::string> excludedPaths{};
    auto filterList = [&](const std::vector<SyncEntry>& src) -> std::vector<SyncEntry> {
        std::vector<SyncEntry> kept{};
        kept.reserve(src.size());
        for (const SyncEntry& e : src) {
            if (e.deleted) {
                continue;
            }
            if (SyncFilter::accepts(e.path.view(), e.size.value(), e.mtime.value(),
                                    globalFilter, pairFilter, nowEpochMs)) {
                kept.push_back(e);
            } else {
                excludedPaths.insert(e.path.str());
            }
        }
        return kept;
    };

    const std::vector<SyncEntry> fBase{filterList(baseline)};
    const std::vector<SyncEntry> fLocal{filterList(local)};
    const std::vector<SyncEntry> fRemote{filterList(remote)};

    if (outFilteredOut != nullptr) {
        *outFilteredOut = excludedPaths.size();
    }
    return plan(fBase, fLocal, fRemote, variant, mtimeToleranceMs);
}

} // namespace tfm::sync
