/// @file TempFileCleaner.h
/// @brief Safe sweeper for orphaned `.tfm-tmp-<pid>-<seq>` files left behind by power cuts.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string_view>

#include "IFileSystem.h"

namespace tfm::file {

/// @struct SweepReport
/// @brief Summary of orphaned temp files removed by TempFileCleaner::sweep().
struct SweepReport final {
    std::size_t removedFiles{0U};
    std::size_t skippedActive{0U};
    std::uint64_t reclaimedBytes{0U};
};

/// @struct SweepOptions
/// @brief Configuration for bounded recursive and multi-pattern orphan cleanup.
struct SweepOptions final {
    std::int64_t minAgeMs{3600000};
    std::uint64_t livePid{0U};
    bool recursive{false};
    std::size_t maxDepth{32U};
    bool includePartFiles{false};
    bool includeCaseTmp{false};
};

/// @class TempFileCleaner
/// @brief Zero-regex orphan sweeper for stale `.tfm-tmp-<pid>-<seq>` and staging artifacts.
class TempFileCleaner final {
public:
    static constexpr std::int64_t kDefaultMinAgeMs{3600000}; ///< 1 hour.
    static constexpr std::size_t kMaxDirsVisited{4096U};

    /// @brief Check whether a bare filename matches `.tfm-tmp-<pid>-<seq>` (zero-heap, noexcept).
    /// @param[in] name Bare filename (no directory separators).
    /// @param[out] outPid Parsed creator PID on true.
    /// @return True if name matches the exact temp-file format.
    [[nodiscard]] static bool isTempFileName(std::string_view name,
                                             std::uint64_t& outPid) noexcept;

    /// @brief Check whether a bare filename matches stale staging artifacts (zero-heap, noexcept).
    /// @param[in] name Bare filename (no directory separators).
    /// @param[in] includePart Match `<stem>.tfm-part` and `<stem>.tfm-part.meta`.
    /// @param[in] includeCaseTmp Match `<stem>.tfm-case-tmp`.
    /// @return True if name matches an enabled artifact suffix with a non-empty stem.
    [[nodiscard]] static bool isArtifactFileName(std::string_view name,
                                                 bool includePart,
                                                 bool includeCaseTmp) noexcept;

    /// @brief Remove orphaned temp files in dirPath older than minAgeMs (skipping livePid).
    /// @param[in,out] fs Filesystem seam.
    /// @param[in] dirPath Target directory to scan non-recursively.
    /// @param[in] nowEpochMs Current UTC epoch milliseconds.
    /// @param[in] minAgeMs Minimum age in milliseconds before a temp file is eligible for removal.
    /// @param[in] livePid PID to protect from deletion (0 = current process PID).
    /// @return Populated SweepReport.
    [[nodiscard]] static SweepReport sweep(IFileSystem& fs,
                                           std::string_view dirPath,
                                           std::int64_t nowEpochMs,
                                           std::int64_t minAgeMs = kDefaultMinAgeMs,
                                           std::uint64_t livePid = 0U);

    /// @brief Remove orphaned temp and optional staging artifact files with bounded traversal.
    /// @param[in,out] fs Filesystem seam.
    /// @param[in] dirPath Root directory to sweep.
    /// @param[in] nowEpochMs Current UTC epoch milliseconds.
    /// @param[in] opts Sweep options (age gate, live PID, recursion depth, extra patterns).
    /// @return Populated SweepReport.
    [[nodiscard]] static SweepReport sweepWithOptions(IFileSystem& fs,
                                                      std::string_view dirPath,
                                                      std::int64_t nowEpochMs,
                                                      const SweepOptions& opts);
};

} // namespace tfm::file
