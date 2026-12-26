/// @file FileTypes.h
/// @brief Core filesystem status codes, metadata records, and enums for FileCore.
#pragma once

#include <cstdint>

#include <string>
#include <string_view>

namespace tfm::file {

/// @enum FileError
/// @brief Status codes returned by fallible IFileSystem operations.
enum class FileError : std::uint8_t {
    Ok = 0U,           ///< Operation completed successfully.
    NotFound,          ///< Target path does not exist.
    PermissionDenied,  ///< Insufficient permissions for operation.
    AlreadyExists,     ///< Destination path already exists.
    InvalidPath,       ///< Path failed validation (e.g. traversal or NUL byte).
    IoError,           ///< Underlying OS or storage I/O failure.
    SyncFailed         ///< Disk durability barrier (fsync / FlushFileBuffers) failed.
};

/// @struct FileStat
/// @brief Portable file or directory metadata record.
/// @details Fields are ordered largest-alignment-first to minimize padding.
struct FileStat final {
    std::uint64_t sizeBytes{0U};   ///< File size in bytes (0 for directories).
    std::int64_t mtimeMs{0};       ///< Last modification time in UTC epoch milliseconds.
    bool isDirectory{false};       ///< True if entry is a directory.
    std::uint64_t deviceId{0U};    ///< Volume/device identifier (0 if unavailable).
    std::uint64_t fileId{0U};      ///< OS inode or file index within device (0 if unavailable).

    /// @brief Check whether OS-level file identity (device + inode/index) is populated.
    /// @return True when both deviceId and fileId are non-zero.
    [[nodiscard]] bool hasFileIdentity() const noexcept {
        return (deviceId != 0U) && (fileId != 0U);
    }

    /// @brief Check whether another FileStat refers to the same underlying file (hardlink).
    /// @param[in] other FileStat to compare against.
    /// @return True if both records have valid identity and identical (deviceId, fileId).
    [[nodiscard]] bool sameFileIdentity(const FileStat& other) const noexcept {
        return hasFileIdentity() && other.hasFileIdentity() &&
               (deviceId == other.deviceId) && (fileId == other.fileId);
    }
};

/// @struct DirEntry
/// @brief Single directory entry returned by IFileSystem::listDir.
struct DirEntry final {
    std::string name{};            ///< Bare entry filename (no parent separators).
    FileStat stat{};               ///< Cached metadata for this entry.
};

/// @enum StorageKind
/// @brief Physical or network storage classification for concurrency budgeting.
enum class StorageKind : std::uint8_t {
    Unknown = 0U,   ///< Storage medium could not be determined.
    LocalSsd,       ///< Local solid-state or non-rotational drive.
    LocalHdd,       ///< Local rotational hard disk drive.
    NetworkShare    ///< Remote network mount (SMB, NFS, CIFS, UNC, FUSE).
};

/// @struct DeviceRootInfo
/// @brief Canonical physical device or network share identifier for a scan root.
struct DeviceRootInfo final {
    std::string deviceId{"default"};                ///< Stable volume or share identifier.
    StorageKind storageKind{StorageKind::Unknown};  ///< Detected storage medium kind.
};

/// @enum ListOrder
/// @brief Ordering policy for IFileSystem::listDirFast().
enum class ListOrder : std::uint8_t {
    Sorted = 0U,    ///< Sort entries lexicographically by filename.
    Unsorted        ///< Preserve native OS enumeration order for speed.
};

/// @enum SymlinkPolicy
/// @brief Handling policy for symbolic links and directory reparse points during scan.
enum class SymlinkPolicy : std::uint8_t {
    Skip = 0U,      ///< Ignore symbolic links and reparse points (prevents cycles).
    FollowDirect    ///< Include direct symlink targets (still bounded by maxDepth).
};

/// @enum DeleteMode
/// @brief File deletion strategy choosing OS Recycle Bin / Trash versus permanent unlink.
enum class DeleteMode : std::uint8_t {
    MoveToTrash = 0U, ///< Move target to OS Recycle Bin / FreeDesktop Trash (default).
    Permanent         ///< Permanently unlink target via IFileSystem::removeFile().
};

/// @enum CompareVariant
/// @brief File comparison strategy modeled after FreeFileSync comparison modes.
enum class CompareVariant : std::uint8_t {
    FileTimeAndSize = 0U, ///< Compare file size and modification time within tolerance.
    FileSize,             ///< Compare file size only (ignore timestamps).
    FileContent           ///< Compare byte content via SHA-256 (short-circuits on size).
};

/// @enum ExactCompareStrategy
/// @brief Duplicate comparison strategy for ExactDuplicateFinder.
enum class ExactCompareStrategy : std::uint8_t {
    DirectByteByByte = 0U, ///< FreeFileSync-style streaming byte compare with early exit (default).
    HashThenByteVerify,    ///< Partial + full SHA-256 bucketing followed by streaming memcmp.
    HashOnly               ///< Partial + full SHA-256 bucketing without final memcmp pass.
};

/// @brief Convert a FileError enumerator to a static ASCII label.
/// @param[in] err Error code to describe.
/// @return Non-owning ASCII view describing the error code.
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] std::string_view fileErrorName(FileError err) noexcept;

/// @brief Convert a StorageKind enumerator to a static ASCII label.
/// @param[in] kind Storage kind to describe.
/// @return Non-owning ASCII view describing the storage kind.
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] std::string_view storageKindName(StorageKind kind) noexcept;

/// @brief Convert an ExactCompareStrategy enumerator to its canonical config/CLI slug.
/// @param[in] strategy Comparison strategy to format.
/// @return Non-owning ASCII view ("byte", "hash-verify", or "hash").
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] std::string_view compareStrategyName(ExactCompareStrategy strategy) noexcept;

/// @brief Parse an ASCII strategy slug ("byte", "hash-verify", "hash") case-insensitively.
/// @param[in] text Input strategy token.
/// @param[out] outStrategy Populated when parsing succeeds.
/// @return True if text matched a known strategy; false otherwise.
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] bool parseCompareStrategy(std::string_view text,
                                        ExactCompareStrategy& outStrategy) noexcept;

/// @brief Join two path segments with a single forward slash separator.
/// @param[in] base Directory prefix (trailing '/' and '\\' trimmed).
/// @param[in] rel Relative suffix (leading '/' and '\\' trimmed).
/// @return Combined path string, or the non-empty argument if the other is empty.
[[nodiscard]] std::string joinRelPath(std::string_view base, std::string_view rel);

} // namespace tfm::file
