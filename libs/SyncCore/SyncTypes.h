/// @file SyncTypes.h
/// @brief Domain enums, config structs, and sync entry models for SyncCore.
#pragma once

#include <cstddef>
#include <cstdint>

#include <optional>
#include <string>
#include <vector>

#include "FileValueObjects.h"
#include "SyncFilter.h"
#include "SyncValueObjects.h"

namespace tfm::sync {

/// @enum SyncError
/// @brief Non-throwing status codes for SyncCore operations.
enum class SyncError : std::uint8_t {
    Ok = 0U,          ///< Operation completed successfully.
    InvalidArg,       ///< Caller supplied invalid path, ID, or config.
    Disconnected,     ///< Transport or channel is not connected.
    ProtocolError,    ///< Remote peer violated wire protocol or checksum.
    HashMismatch,     ///< Transfer payload failed SHA-256 verification.
    SizeExceeded,     ///< Payload exceeded configured safety limit.
    IoError,          ///< Filesystem or socket I/O failed.
    NotFound,         ///< Requested remote file or manifest does not exist.
    AuthError,        ///< Broker or server rejected credentials.
    ConflictPending,  ///< One or more conflicts require manual resolution.
    Locked,           ///< Local or remote directory is locked by another sync.
    InsufficientSpace ///< Destination filesystem lacks required free space.
};

/// @enum SyncChannelKind
/// @brief Supported pluggable synchronization transport backends.
enum class SyncChannelKind : std::uint8_t {
    Mqtt = 0U,     ///< MQTT v3.1.1 broker pub/sub transport.
    LocalFolder,   ///< Direct filesystem / USB / mounted SMB or NFS folder.
    DirectTcp,     ///< Brokerless LAN peer-to-peer TCP framed transport.
    HttpRest       ///< HTTP/1.1 REST / WebDAV-compatible endpoint.
};

/// @enum SyncVariant
/// @brief FreeFileSync-inspired synchronization direction policy.
enum class SyncVariant : std::uint8_t {
    TwoWay = 0U,   ///< Bidirectional sync propagating changes and flagging conflicts.
    Mirror,        ///< One-way mirror forcing remote/target to match local/source.
    Update         ///< Additive-only sync copying new/updated files without deletes.
};

/// @enum ConflictPolicy
/// @brief Deterministic resolution strategy when local and remote diverge.
enum class ConflictPolicy : std::uint8_t {
    ManualQueue = 0U, ///< Record conflict for user decision; never overwrite.
    KeepBoth,         ///< Preserve local and save remote copy with .conflict suffix.
    LocalWins,        ///< Push local version over remote.
    RemoteWins,       ///< Pull remote version over local.
    NewestMtime       ///< Winner determined by newest UTC mtime (tie -> KeepBoth).
};

/// @enum DeletionPolicy
/// @brief Policy for files overwritten or removed during sync.
enum class DeletionPolicy : std::uint8_t {
    Permanent = 0U, ///< Overwrite or delete destination directly.
    Versioning      ///< Archive replaced/deleted file under .tfm-versions/<epochMs>/.
};

/// @enum SyncActionKind
/// @brief Planned action emitted by SyncPlanner for a single path.
enum class SyncActionKind : std::uint8_t {
    NoOp = 0U,
    PushFile,
    PullFile,
    MoveLocal,
    MoveRemote,
    DeleteLocal,
    DeleteRemote,
    Conflict
};

/// @enum SyncActionOverride
/// @brief Per-row user override applied to a previewed SyncAction before execution.
enum class SyncActionOverride : std::uint8_t {
    Default = 0U, ///< Keep the action computed by SyncPlanner.
    Push,         ///< Force PushFile (requires localEntry).
    Pull,         ///< Force PullFile (requires remoteEntry).
    Skip          ///< Suppress execution (rewritten to SyncActionKind::NoOp).
};

/// @enum ConflictKind
/// @brief Classification of a 3-way synchronization conflict.
enum class ConflictKind : std::uint8_t {
    None = 0U,
    BothModified,   ///< Both local and remote modified differently since baseline.
    ModifyDelete    ///< One side modified while the other deleted since baseline.
};

/// @struct SyncEntry
/// @brief Snapshot record for a single file in baseline, local, or remote manifests.
struct SyncEntry final {
    tfm::file::RelativePath path{
        tfm::file::RelativePath::create("placeholder").value()};
    tfm::file::ContentHash hash{};
    tfm::file::FileSize size{0U};
    tfm::file::FileTimestamp mtime{0};
    SyncRevision revision{0U};
    bool deleted{false};
};

/// @struct SyncAction
/// @brief Single executable step in a computed SyncPlan.
struct SyncAction final {
    SyncActionKind kind{SyncActionKind::NoOp};
    ConflictKind conflictKind{ConflictKind::None};
    std::optional<SyncEntry> localEntry{};
    std::optional<SyncEntry> remoteEntry{};
    std::optional<tfm::file::RelativePath> moveFromPath{};
};

/// @struct SyncPlan
/// @brief Immutable list of planned sync actions produced by SyncPlanner.
struct SyncPlan final {
    std::vector<SyncAction> actions{};
};

/// @struct SyncConflict
/// @brief Recorded conflict for manual or logged inspection.
struct SyncConflict final {
    ConflictKind kind{ConflictKind::None};
    std::optional<SyncEntry> localEntry{};
    std::optional<SyncEntry> remoteEntry{};
};

/// @struct SyncConfig
/// @brief Runtime configuration for SyncEngine.
struct SyncConfig final {
    SyncVariant variant{SyncVariant::TwoWay};
    ConflictPolicy conflictPolicy{ConflictPolicy::ManualQueue};
    DeletionPolicy deletionPolicy{DeletionPolicy::Versioning};
    std::int64_t mtimeToleranceMs{2000};
    std::uint64_t maxInlineFileBytes{64ULL * 1024ULL * 1024ULL};
    std::int64_t nowEpochMs{0};
    SyncFilterSet globalFilter{};
    FolderPairFilter pairFilter{};
    std::size_t streamChunkBytes{256U * 1024U};
    std::uint64_t maxBandwidthBytesPerSec{0U};
    bool enableResume{true};
    bool enableLockfiles{true};
    std::int64_t lockStaleAfterMs{1800000};
    bool enableFreeSpaceCheck{true};
    std::uint64_t freeSpaceMarginBytes{0U};
};

/// @struct SyncSummary
/// @brief Aggregate statistics returned after a SyncEngine::syncOnce() run.
struct SyncSummary final {
    std::size_t pushedFiles{0U};
    std::size_t pulledFiles{0U};
    std::size_t movedLocal{0U};
    std::size_t movedRemote{0U};
    std::size_t deletedLocal{0U};
    std::size_t deletedRemote{0U};
    std::size_t archivedVersions{0U};
    std::vector<SyncConflict> unresolvedConflicts{};
    std::size_t filteredOut{0U};
    std::uint64_t streamedBytes{0U};
    std::size_t resumedFiles{0U};
    bool lockReclaimed{false};
};

} // namespace tfm::sync
