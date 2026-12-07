/// @file FileScanner.h
/// @brief Iterative, depth-bounded directory scanner with sidecar grouping and snapshot diffs.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "CancelToken.h"
#include "FileTypes.h"
#include "FileValueObjects.h"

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

/// @class FileScanner
/// @brief Iterative filesystem scanner with bounded depth, non-regex globs, and sidecar grouping.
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
};

} // namespace tfm::file
