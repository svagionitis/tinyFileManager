/// @file SyncEngine.h
/// @brief Transport-agnostic FreeFileSync-inspired 3-way synchronization engine.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "IFileSystem.h"
#include "ISyncChannel.h"
#include "SyncTypes.h"
#include "SyncValueObjects.h"

namespace tfm::sync {

/// @class SyncEngine
/// @brief Orchestrates 3-way planning, conflict resolution, fail-safe atomic copy, and versioning.
class SyncEngine final {
public:
    /// @brief Construct a SyncEngine bound to a local filesystem root and pluggable ISyncChannel.
    /// @param[in] localFs Non-owning reference to local IFileSystem.
    /// @param[in] localRoot Local library root directory path.
    /// @param[in] channel Non-owning reference to any ISyncChannel (MQTT, Folder, TCP, HTTP).
    /// @param[in] localNodeId Validated local node identifier.
    /// @param[in] config Sync variant, conflict, deletion, and size policies.
    SyncEngine(tfm::file::IFileSystem& localFs,
               std::string localRoot,
               ISyncChannel& channel,
               NodeId localNodeId,
               SyncConfig config);

    /// @brief Execute one full 3-way synchronization cycle.
    /// @param[out] outSummary Populated with transfer, move, delete, archive, and conflict counts.
    /// @return SyncError::Ok (or SyncError::ConflictPending if manual conflicts remain).
    [[nodiscard]] SyncError syncOnce(SyncSummary& outSummary);

private:
    [[nodiscard]] std::string joinLocal(std::string_view rel) const;
    [[nodiscard]] SyncError scanLocal(std::vector<SyncEntry>& outEntries) const;
    [[nodiscard]] SyncError scanDir(std::string_view dirPath,
                                    std::string_view relPrefix,
                                    std::size_t depth,
                                    std::vector<SyncEntry>& outEntries) const;
    [[nodiscard]] SyncError archiveLocal(const tfm::file::RelativePath& relPath,
                                         SyncSummary& summary);
    [[nodiscard]] SyncError writeVerifiedLocal(const tfm::file::RelativePath& relPath,
                                               const tfm::file::ContentHash& expectedHash,
                                               const std::vector<std::uint8_t>& bytes,
                                               SyncSummary& summary);
    [[nodiscard]] SyncError execPush(const SyncEntry& entry, SyncSummary& summary);
    [[nodiscard]] SyncError execPull(const SyncEntry& entry, SyncSummary& summary);
    [[nodiscard]] SyncError execConflict(const SyncAction& action, SyncSummary& summary);

    tfm::file::IFileSystem& localFs_;
    std::string localRoot_{};
    ISyncChannel& channel_;
    NodeId localNodeId_;
    SyncConfig config_{};
};

} // namespace tfm::sync
