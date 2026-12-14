/// @file FreeSpaceChecker.h
/// @brief Zero-heap pre-flight free-space accounting and verification for SyncEngine.
#pragma once

#include <cstdint>

#include <string_view>

#include "IFileSystem.h"
#include "ISyncChannel.h"
#include "SyncTypes.h"

namespace tfm::sync {

/// @struct SpaceRequirement
/// @brief Saturated byte counts required on local and remote filesystems before sync.
struct SpaceRequirement final {
    std::uint64_t localBytes{0U};
    std::uint64_t remoteBytes{0U};
};

/// @class FreeSpaceChecker
/// @brief Computes required destination bytes without heap allocations and verifies
///        available free space before any SyncPlan transfer executes.
class FreeSpaceChecker final {
public:
    /// @brief Compute saturated local and remote byte requirements for a SyncPlan.
    /// @details Performs zero dynamic heap allocations (CERT ERR55-CPP) and saturates
    ///          sums at UINT64_MAX to guard against integer overflow on adversarial plans.
    /// @param[in] plan Planned sync actions to account for.
    /// @param[in] deletionPolicy Active deletion/versioning policy.
    /// @param[in] conflictPolicy Active conflict resolution policy.
    /// @param[in] safetyMarginBytes Optional extra headroom added to any side with > 0 writes.
    /// @return SpaceRequirement holding required local and remote bytes.
    [[nodiscard]] static SpaceRequirement computeRequired(
        const SyncPlan& plan,
        DeletionPolicy deletionPolicy,
        ConflictPolicy conflictPolicy,
        std::uint64_t safetyMarginBytes = 0U) noexcept;

    /// @brief Verify local and remote filesystems have sufficient free space for plan.
    /// @details Skips querying a side whose required byte count is zero.
    /// @param[in] localFs Local filesystem interface.
    /// @param[in] localRoot Local sync root directory.
    /// @param[in] channel Remote sync channel interface.
    /// @param[in] plan Planned sync actions to verify.
    /// @param[in] config Sync configuration providing policies and safety margin.
    /// @return SyncError::Ok if space is sufficient, SyncError::InsufficientSpace if not,
    ///         or an I/O error if free space could not be queried.
    [[nodiscard]] static SyncError verify(const tfm::file::IFileSystem& localFs,
                                          std::string_view localRoot,
                                          const ISyncChannel& channel,
                                          const SyncPlan& plan,
                                          const SyncConfig& config);
};

} // namespace tfm::sync
