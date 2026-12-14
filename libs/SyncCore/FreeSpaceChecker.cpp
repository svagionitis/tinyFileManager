/// @file FreeSpaceChecker.cpp
/// @brief Implementation of zero-heap pre-flight free-space accounting and verification.
#include "FreeSpaceChecker.h"

#include <cstdint>

#include <limits>
#include <string_view>

#include "FileTypes.h"

namespace tfm::sync {

namespace {

[[nodiscard]] std::uint64_t addSat(std::uint64_t lhs, std::uint64_t rhs) noexcept {
    constexpr std::uint64_t kMax{std::numeric_limits<std::uint64_t>::max()};
    if (lhs > (kMax - rhs)) {
        return kMax;
    }
    return lhs + rhs;
}

} // namespace

SpaceRequirement FreeSpaceChecker::computeRequired(const SyncPlan& plan,
                                                   DeletionPolicy deletionPolicy,
                                                   ConflictPolicy conflictPolicy,
                                                   std::uint64_t safetyMarginBytes) noexcept {
    (void)deletionPolicy;
    SpaceRequirement req{};

    for (const SyncAction& action : plan.actions) {
        if (action.kind == SyncActionKind::PushFile) {
            if (action.localEntry.has_value()) {
                req.remoteBytes = addSat(req.remoteBytes, action.localEntry->size.value());
            }
            continue;
        }

        if (action.kind == SyncActionKind::PullFile) {
            if (action.remoteEntry.has_value()) {
                req.localBytes = addSat(req.localBytes, action.remoteEntry->size.value());
            }
            continue;
        }

        if (action.kind == SyncActionKind::Conflict) {
            if (conflictPolicy == ConflictPolicy::KeepBoth) {
                if (action.remoteEntry.has_value()) {
                    req.localBytes = addSat(req.localBytes, action.remoteEntry->size.value());
                }
            } else if (conflictPolicy == ConflictPolicy::LocalWins) {
                if (action.localEntry.has_value()) {
                    req.remoteBytes = addSat(req.remoteBytes, action.localEntry->size.value());
                }
            } else if (conflictPolicy == ConflictPolicy::RemoteWins) {
                if (action.remoteEntry.has_value()) {
                    req.localBytes = addSat(req.localBytes, action.remoteEntry->size.value());
                }
            } else if (conflictPolicy == ConflictPolicy::NewestMtime) {
                const bool hasLocal{action.localEntry.has_value()};
                const bool hasRemote{action.remoteEntry.has_value()};
                if (hasLocal && hasRemote) {
                    const std::int64_t locMtime{action.localEntry->mtime.value()};
                    const std::int64_t remMtime{action.remoteEntry->mtime.value()};
                    if (locMtime > remMtime) {
                        req.remoteBytes = addSat(req.remoteBytes, action.localEntry->size.value());
                    } else {
                        req.localBytes = addSat(req.localBytes, action.remoteEntry->size.value());
                    }
                } else if (hasLocal) {
                    req.remoteBytes = addSat(req.remoteBytes, action.localEntry->size.value());
                } else if (hasRemote) {
                    req.localBytes = addSat(req.localBytes, action.remoteEntry->size.value());
                }
            }
        }
    }

    if (req.localBytes > 0U) {
        req.localBytes = addSat(req.localBytes, safetyMarginBytes);
    }
    if (req.remoteBytes > 0U) {
        req.remoteBytes = addSat(req.remoteBytes, safetyMarginBytes);
    }
    return req;
}

SyncError FreeSpaceChecker::verify(const tfm::file::IFileSystem& localFs,
                                   std::string_view localRoot,
                                   const ISyncChannel& channel,
                                   const SyncPlan& plan,
                                   const SyncConfig& config) {
    const SpaceRequirement req{computeRequired(
        plan, config.deletionPolicy, config.conflictPolicy, config.freeSpaceMarginBytes)};

    if (req.localBytes > 0U) {
        std::uint64_t localFree{0U};
        const tfm::file::FileError err{localFs.queryFreeSpace(localRoot, localFree)};
        if (err != tfm::file::FileError::Ok) {
            return SyncError::IoError;
        }
        if (localFree < req.localBytes) {
            return SyncError::InsufficientSpace;
        }
    }

    if (req.remoteBytes > 0U) {
        std::uint64_t remoteFree{0U};
        const SyncError err{channel.queryRemoteFreeSpace(remoteFree)};
        if (err != SyncError::Ok) {
            return err;
        }
        if (remoteFree < req.remoteBytes) {
            return SyncError::InsufficientSpace;
        }
    }

    return SyncError::Ok;
}

} // namespace tfm::sync
