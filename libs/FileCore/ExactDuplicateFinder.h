/// @file ExactDuplicateFinder.h
/// @brief Exact byte-by-byte and hash-accelerated file deduplication engine for FileCore.
#pragma once

#include <cstddef>
#include <cstdint>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "CancelToken.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "FileValueObjects.h"

namespace tfm::file {

class IFileSystem;

/// @enum GroupHashPolicy
/// @brief Controls whether SHA-256 digests are computed for confirmed groups in DirectByteByByte mode.
enum class GroupHashPolicy : std::uint8_t {
    Skip = 0U, ///< Pure FreeFileSync-style zero-hash comparison (sha256 left std::nullopt).
    Compute    ///< Compute SHA-256 on one representative per confirmed duplicate group.
};

/// @enum EmptyFilePolicy
/// @brief Handling policy for zero-byte files during deduplication.
enum class EmptyFilePolicy : std::uint8_t {
    SkipEmpty = 0U, ///< Ignore zero-byte files (default).
    GroupEmpty      ///< Group two or more zero-byte files as a verified duplicate group.
};

/// @enum HardlinkPolicy
/// @brief Handling policy for hardlinks sharing the same OS (deviceId, fileId).
enum class HardlinkPolicy : std::uint8_t {
    SkipSameInode = 0U, ///< Collapse hardlinks to the same underlying file (default).
    IncludeSameInode    ///< Treat hardlinks as separate candidate entries.
};

/// @enum DupStage
/// @brief Pipeline phase reported through ExactDupProgress callbacks.
enum class DupStage : std::uint8_t {
    SizeBucketing = 0U, ///< Grouping inputs by size and filtering hardlinks.
    PartialHash,        ///< Hashing bounded head and tail slices.
    FullHash,           ///< Streaming full-file SHA-256 digests.
    ByteVerify,         ///< Streaming byte-by-byte memcmp verification.
    Done                ///< Deduplication finished.
};

/// @struct ExactDupOptions
/// @brief Configuration parameters for ExactDuplicateFinder::find().
struct ExactDupOptions final {
    static constexpr std::size_t kMinPartialSlice{64U};
    static constexpr std::size_t kMaxPartialSlice{1024U * 1024U};
    static constexpr std::size_t kMinStreamChunk{4096U};
    static constexpr std::size_t kMaxStreamChunk{4U * 1024U * 1024U};

    ExactCompareStrategy strategy{ExactCompareStrategy::DirectByteByByte}; ///< Default: byte-by-byte.
    GroupHashPolicy groupHash{GroupHashPolicy::Skip};                      ///< Optional group digest.
    EmptyFilePolicy emptyPolicy{EmptyFilePolicy::SkipEmpty};               ///< Zero-byte handling.
    HardlinkPolicy hardlinkPolicy{HardlinkPolicy::SkipSameInode};          ///< Hardlink handling.
    std::uint64_t minFileBytes{1U};                                        ///< Minimum file size.
    std::size_t partialSliceBytes{4096U};                                  ///< Head/tail slice size.
    std::size_t streamChunkBytes{65536U};                                  ///< Streaming chunk size.
    std::uint32_t parallelOps{1U};                                         ///< Worker thread count.

    /// @brief Clamp partialSliceBytes to [kMinPartialSlice, kMaxPartialSlice].
    /// @param[in] value Requested slice size in bytes.
    /// @return Clamped slice size in bytes.
    [[nodiscard]] static std::size_t clampPartialSlice(std::size_t value) noexcept;

    /// @brief Clamp streamChunkBytes to [kMinStreamChunk, kMaxStreamChunk].
    /// @param[in] value Requested streaming chunk size in bytes.
    /// @return Clamped streaming chunk size in bytes.
    [[nodiscard]] static std::size_t clampStreamChunk(std::size_t value) noexcept;
};

/// @struct ExactDupInput
/// @brief Single candidate file submitted to ExactDuplicateFinder::find().
struct ExactDupInput final {
    std::string rootDir{};          ///< Owning root directory path.
    RelativePath relativePath;      ///< Root-relative normalized file path.
    FileStat stat{};                ///< Cached metadata including size and optional inode identity.
};

/// @struct ExactDupItem
/// @brief Resolved file entry belonging to a confirmed ExactDupGroup.
struct ExactDupItem final {
    std::string rootDir{};          ///< Owning root directory path.
    RelativePath relativePath;      ///< Root-relative normalized file path.
    std::string fullPath{};         ///< Joined filesystem path used for I/O.
    FileStat stat{};                ///< Cached file metadata.
};

/// @struct ExactDupGroup
/// @brief Set of two or more files confirmed to have identical content.
struct ExactDupGroup final {
    FileSize fileSize{};                    ///< Common file size in bytes.
    std::optional<ContentHash> sha256{};    ///< SHA-256 digest when computed.
    bool byteVerified{false};               ///< True when confirmed byte-by-byte via memcmp.
    std::vector<ExactDupItem> items{};      ///< Deterministically sorted duplicate items.

    /// @brief Compute reclaimable duplicate bytes: fileSize * (items.size() - 1).
    /// @return Total wasted bytes in this group (0 if fewer than 2 items).
    [[nodiscard]] std::uint64_t wastedBytes() const noexcept;
};

/// @struct ExactDupSkip
/// @brief Non-fatal per-file I/O error isolated during deduplication.
struct ExactDupSkip final {
    std::string fullPath{};                 ///< Path that failed to read.
    FileError error{FileError::IoError};    ///< Failure reason.
};

/// @struct ExactDupProgress
/// @brief Progress snapshot emitted during ExactDuplicateFinder::find().
struct ExactDupProgress final {
    DupStage stage{DupStage::SizeBucketing}; ///< Current pipeline stage.
    std::uint64_t completed{0U};             ///< Completed items in current stage.
    std::uint64_t total{0U};                 ///< Total items in current stage.
    std::uint64_t bytesRead{0U};             ///< Cumulative bytes read across stages.
};

/// @brief Callback invoked with deduplication progress snapshots.
using ExactDupProgressFn = std::function<void(const ExactDupProgress&)>;

/// @struct ExactDupReport
/// @brief Complete deterministic output of ExactDuplicateFinder::find().
struct ExactDupReport final {
    std::vector<ExactDupGroup> groups{};    ///< Confirmed duplicate groups (wastedBytes desc).
    std::vector<ExactDupSkip> skipped{};    ///< Per-file read errors isolated during processing.
    std::uint64_t filesScanned{0U};         ///< Non-directory candidate files inspected.
    std::uint64_t filesHashedPartial{0U};   ///< Files hashed in Stage 2 (partial head+tail).
    std::uint64_t filesHashedFull{0U};      ///< Files hashed in Stage 3 / optional group digest.
    std::uint64_t filesByteVerified{0U};    ///< Files compared byte-by-byte via compareBytes().
    std::uint64_t hardlinksSkipped{0U};     ///< Hardlink entries collapsed by inode identity.
    std::uint64_t totalWastedBytes{0U};     ///< Sum of wastedBytes() across all groups.
};

/// @class ExactDuplicateFinder
/// @brief Zero-Qt exact file deduplicator supporting FreeFileSync-style direct byte compare
///        and hash-accelerated N-way bucketing.
class ExactDuplicateFinder final {
public:
    /// @brief Convert FileScanner::scanMulti() results into ExactDupInput candidates.
    /// @param[in] results Per-root scan results from FileScanner::scanMulti().
    /// @return Flat list of ExactDupInput records.
    [[nodiscard]] static std::vector<ExactDupInput> fromScanResults(
        const std::vector<ScanRootResult>& results);

    /// @brief Stream-compare two files byte-by-byte with early exit on the first differing byte.
    /// @param[in] fs Filesystem seam.
    /// @param[in] pathA First file path.
    /// @param[in] pathB Second file path.
    /// @param[in] chunkBytes Streaming chunk size (clamped to [4 KiB, 4 MiB]).
    /// @param[in] cancel Cooperative cancellation token.
    /// @param[out] outEqual Set to true iff both files have identical size and identical bytes.
    /// @return FileError::Ok on completion, or an error code on read failure or cancellation.
    [[nodiscard]] static FileError compareBytes(const IFileSystem& fs,
                                                std::string_view pathA,
                                                std::string_view pathB,
                                                std::size_t chunkBytes,
                                                const CancelToken& cancel,
                                                bool& outEqual);

    /// @brief Partition same-size candidates into byte-identical equivalence classes.
    /// @details Uses streaming compareBytes() against each class representative so even
    ///          theoretical hash collisions split cleanly into exact byte-equal classes.
    /// @param[in] fs Filesystem seam.
    /// @param[in] candidates Same-size candidate items to partition.
    /// @param[in] chunkBytes Streaming chunk size (clamped to [4 KiB, 4 MiB]).
    /// @param[in] cancel Cooperative cancellation token.
    /// @param[out] outClasses Populated with byte-identical classes (size >= 1 each).
    /// @param[out] outSkipped Appended with any candidate that failed to read.
    /// @return FileError::Ok on completion, or FileError::IoError if canceled.
    [[nodiscard]] static FileError partitionByBytes(const IFileSystem& fs,
                                                    const std::vector<ExactDupItem>& candidates,
                                                    std::size_t chunkBytes,
                                                    const CancelToken& cancel,
                                                    std::vector<std::vector<ExactDupItem>>& outClasses,
                                                    std::vector<ExactDupSkip>& outSkipped);

    /// @brief Find exact duplicate file groups using the configured comparison strategy.
    /// @param[in] fs Filesystem seam.
    /// @param[in] inputs Candidate file entries.
    /// @param[in] options Strategy, empty/hardlink policies, chunk sizes, and concurrency.
    /// @param[in] cancel Cooperative cancellation token.
    /// @param[out] outReport Cleared and populated with deterministic groups and metrics.
    /// @param[in] progressFn Optional progress callback.
    /// @return FileError::Ok on completion, or FileError::IoError if canceled.
    [[nodiscard]] static FileError find(const IFileSystem& fs,
                                        const std::vector<ExactDupInput>& inputs,
                                        const ExactDupOptions& options,
                                        const CancelToken& cancel,
                                        ExactDupReport& outReport,
                                        ExactDupProgressFn progressFn = {});
};

} // namespace tfm::file
