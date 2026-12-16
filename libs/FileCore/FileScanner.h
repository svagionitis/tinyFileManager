/// @file FileScanner.h
/// @brief Iterative, depth-bounded directory scanner with sidecar grouping and snapshot diffs.
#pragma once

#include <cstddef>
#include <cstdint>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "CancelToken.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "ScanSettings.h"

namespace tfm::log {
class LogEngine;
} // namespace tfm::log

namespace tfm::file {

class IFileSystem;

/// @struct ScanOptions
/// @brief Configuration parameters for FileScanner::scan().
struct ScanOptions final {
    std::vector<std::string> ignoreGlobs{}; ///< Simple wildcard patterns ('*', '?') to skip.
    std::size_t maxDepth{32U};              ///< Maximum directory depth (0 = root children only).
    bool includeHidden{false};              ///< Include dot-prefixed files/directories when true.
};

/// @struct ScannedEntry
/// @brief Classified file entry produced by FileScanner::scan().
struct ScannedEntry final {
    RelativePath path;                      ///< Root-relative normalized path.
    FileStat stat{};                        ///< Cached size and modification timestamp.
    MediaFileKind kind{MediaFileKind::Other}; ///< Classified media or generic file kind.
};

/// @struct MediaGroup
/// @brief Primary video file coupled with co-located sidecars in the same directory.
struct MediaGroup final {
    ScannedEntry primary;                   ///< Primary video entry.
    std::vector<ScannedEntry> sidecars{};   ///< Coupled NFO, subtitles, artwork, trailers.
};

/// @enum DeltaKind
/// @brief Change classification produced by FileScanner::diffSnapshots().
enum class DeltaKind : std::uint8_t {
    Added = 0U,   ///< Entry present only in new snapshot.
    Modified,     ///< Entry size or mtime changed between snapshots.
    Removed       ///< Entry present only in old snapshot.
};

/// @struct ScanDelta
/// @brief Single change record between two scan snapshots.
struct ScanDelta final {
    RelativePath path;                      ///< Affected root-relative path.
    DeltaKind kind{DeltaKind::Added};       ///< Type of change.
};

/// @struct ScanProgress
/// @brief Throttled progress snapshot emitted during parallel scans.
struct ScanProgress final {
    std::uint64_t dirsVisited{0U};          ///< Number of directories enumerated so far.
    std::uint64_t dirsDiscovered{0U};       ///< Total directories queued/discovered so far.
    std::uint64_t filesFound{0U};           ///< Number of files accepted so far.
    std::string currentDir{};               ///< Most recently scanned directory path.
    std::string currentFile{};              ///< Most recently scanned file path (if any).

    /// @brief Compute determinate progress percentage in [0, 100].
    /// @param[in] estimatedTotalFiles Optional known total files (e.g. from prior scan).
    /// @return Percentage in [0, 100], or -1 if no work units are known yet.
    [[nodiscard]] int percentComplete(std::uint64_t estimatedTotalFiles = 0U) const noexcept;
};

/// @brief Callback invoked outside internal scanner locks with progress updates.
using ScanProgressFn = std::function<void(const ScanProgress&)>;

/// @struct ScanRootResult
/// @brief Per-root output produced by FileScanner::scanMulti().
struct ScanRootResult final {
    std::string rootDir{};                  ///< Original root directory path.
    DeviceRootInfo device{};                ///< Resolved physical device or network root.
    FileError error{FileError::Ok};         ///< Root-level scan status.
    std::vector<ScannedEntry> entries{};    ///< Deterministic sorted entries for this root.
};

/// @struct CompareOptions
/// @brief Options controlling FileScanner::diffSnapshots() comparison semantics.
struct CompareOptions final {
    CompareVariant variant{CompareVariant::FileTimeAndSize}; ///< Comparison strategy.
    std::int64_t mtimeToleranceMs{0};       ///< Allowed mtime delta (ms) for FileTimeAndSize.
    const IFileSystem* oldFs{nullptr};      ///< Filesystem for old snapshot (FileContent mode).
    std::string oldRootDir{};               ///< Root dir for old snapshot (FileContent mode).
    const IFileSystem* newFs{nullptr};      ///< Filesystem for new snapshot (FileContent mode).
    std::string newRootDir{};               ///< Root dir for new snapshot (FileContent mode).
    std::uint32_t parallelOps{1U};          ///< Parallel workers for FileContent hashing.
};

/// @class FileScanner
/// @brief Iterative and device-grouped parallel filesystem scanner with comparison variants.
class FileScanner final {
public:
    /// @brief Match a filename against a simple '*' / '?' wildcard pattern (zero std::regex).
    /// @param[in] text Input filename or path segment.
    /// @param[in] pattern Wildcard glob pattern.
    /// @return True if text matches pattern (ASCII case-insensitive).
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool matchesGlob(std::string_view text,
                                          std::string_view pattern) noexcept;

    /// @brief Iteratively scan a root directory via IFileSystem.
    /// @param[in] fs Filesystem seam.
    /// @param[in] rootDir Absolute or mock root directory path.
    /// @param[in] options Depth, hidden-file, and ignore-glob settings.
    /// @param[in] cancel Cooperative cancellation token.
    /// @param[out] outEntries Cleared and populated with sorted ScannedEntry items.
    /// @return FileError::Ok on success, or an error code on root failure/cancellation.
    [[nodiscard]] static FileError scan(const IFileSystem& fs,
                                        std::string_view rootDir,
                                        const ScanOptions& options,
                                        const CancelToken& cancel,
                                        std::vector<ScannedEntry>& outEntries);

    /// @brief Scan a single root using FreeFileSync-style per-device parallel traversal.
    /// @param[in] fs Filesystem seam.
    /// @param[in] rootDir Directory path to scan.
    /// @param[in] settings Concurrency, symlink, depth, and filter settings.
    /// @param[in] cancel Cooperative cancellation token.
    /// @param[out] outEntries Cleared and populated with deterministic sorted entries.
    /// @param[in] progressFn Optional throttled progress callback.
    /// @param[in] logger Optional LogEngine for storage-aware scan activity and diagnostics.
    /// @return FileError::Ok on success, or an error code on root failure/cancellation.
    [[nodiscard]] static FileError scanWithSettings(const IFileSystem& fs,
                                                    std::string_view rootDir,
                                                    const ScanSettings& settings,
                                                    const CancelToken& cancel,
                                                    std::vector<ScannedEntry>& outEntries,
                                                    ScanProgressFn progressFn = {},
                                                    tfm::log::LogEngine* logger = nullptr);

    /// @brief Scan multiple roots grouped by physical device with per-device concurrency caps.
    /// @param[in] fs Filesystem seam.
    /// @param[in] rootDirs List of root directory paths to scan.
    /// @param[in] settings Concurrency, symlink, depth, and filter settings.
    /// @param[in] cancel Cooperative cancellation token.
    /// @param[out] outResults Cleared and populated in rootDirs order with per-root results.
    /// @param[in] progressFn Optional throttled progress callback.
    /// @param[in] logger Optional LogEngine for storage-aware scan activity and diagnostics.
    /// @return FileError::Ok if completed (inspect per-root errors), or IoError if canceled.
    [[nodiscard]] static FileError scanMulti(const IFileSystem& fs,
                                             const std::vector<std::string>& rootDirs,
                                             const ScanSettings& settings,
                                             const CancelToken& cancel,
                                             std::vector<ScanRootResult>& outResults,
                                             ScanProgressFn progressFn = {},
                                             tfm::log::LogEngine* logger = nullptr);

    /// @brief Group primary Video entries with co-located sidecars (NFO, Subtitle, Artwork, Trailer).
    /// @param[in] entries Sorted or unsorted scanned entries.
    /// @return Vector of MediaGroup records.
    [[nodiscard]] static std::vector<MediaGroup> groupMedia(
        const std::vector<ScannedEntry>& entries);

    /// @brief Compute deterministic Added / Modified / Removed deltas between two snapshots.
    /// @param[in] oldEntries Previous snapshot.
    /// @param[in] newEntries Current snapshot.
    /// @return Sorted list of ScanDelta records.
    [[nodiscard]] static std::vector<ScanDelta> diffSnapshots(
        const std::vector<ScannedEntry>& oldEntries,
        const std::vector<ScannedEntry>& newEntries);

    /// @brief Compute snapshot deltas using a configurable FreeFileSync comparison variant.
    /// @param[in] oldEntries Previous snapshot.
    /// @param[in] newEntries Current snapshot.
    /// @param[in] options Comparison variant, mtime tolerance, and optional content-hash context.
    /// @param[in] cancel Cooperative cancellation token for FileContent hashing.
    /// @return Sorted list of ScanDelta records.
    [[nodiscard]] static std::vector<ScanDelta> diffSnapshots(
        const std::vector<ScannedEntry>& oldEntries,
        const std::vector<ScannedEntry>& newEntries,
        const CompareOptions& options,
        const CancelToken& cancel = CancelToken{});
};

} // namespace tfm::file
