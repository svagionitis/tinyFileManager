/// @file SyncFilter.h
/// @brief FreeFileSync-inspired zero-heap include/exclude globs, size, and time-span sync filters.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

namespace tfm::sync {

/// @enum GlobCaseMode
/// @brief Case sensitivity mode for sync glob matching.
enum class GlobCaseMode : std::uint8_t {
    Insensitive = 0U, ///< ASCII case-insensitive (portable Windows/Linux default).
    Sensitive         ///< Exact ASCII case match.
};

/// @enum TimeSpanUnit
/// @brief Modification-age window unit relative to SyncConfig::nowEpochMs.
enum class TimeSpanUnit : std::uint8_t {
    None = 0U, ///< No modification-age filter.
    Hours,     ///< Last N hours.
    Days,      ///< Last N days (86,400,000 ms each).
    Weeks,     ///< Last N weeks (7 days each).
    Months,    ///< Last N months (30 days each).
    Years      ///< Last N years (365 days each).
};

/// @enum PairFilterMode
/// @brief Controls how a per-folder-pair filter combines with the global filter.
enum class PairFilterMode : std::uint8_t {
    InheritAndMerge = 0U, ///< Must pass both global filter and pair filter (default).
    OverrideGlobal        ///< Pair filter replaces global filter for this folder pair.
};

/// @struct SyncFilterSet
/// @brief Include/exclude globs, min/max file size, and modification-age filter rules.
struct SyncFilterSet final {
    std::vector<std::string> includePatterns{}; ///< Empty = include all ("*").
    std::vector<std::string> excludePatterns{}; ///< Exclude always overrides include.
    std::uint64_t minSizeBytes{0U};             ///< Minimum file size in bytes (0 = unbounded).
    std::uint64_t maxSizeBytes{0U};             ///< Maximum file size in bytes (0 = unbounded).
    TimeSpanUnit timeSpanUnit{TimeSpanUnit::None};
    std::uint32_t timeSpanValue{0U};            ///< Window count when timeSpanUnit != None.
    std::int64_t minMtimeMs{0};                 ///< Optional explicit epoch lower bound (0 = none).
    std::int64_t maxMtimeMs{0};                 ///< Optional explicit epoch upper bound (0 = none).
    GlobCaseMode caseMode{GlobCaseMode::Insensitive};

    /// @brief Check whether no filter rule is active (pass-all).
    [[nodiscard]] bool isDefault() const noexcept;
};

/// @struct FolderPairFilter
/// @brief Per-folder-pair filter override or refinement.
struct FolderPairFilter final {
    PairFilterMode mode{PairFilterMode::InheritAndMerge};
    SyncFilterSet filter{};
};

/// @class SyncFilter
/// @brief Zero-regex, ReDoS-proof, zero-heap sync path/size/time-span evaluator.
class SyncFilter final {
public:
    static constexpr std::size_t kMaxPatternLen{512U};
    static constexpr std::size_t kMaxMatchSteps{4096U};

    /// @brief Match a relative POSIX path against a single glob pattern (zero-heap, noexcept).
    /// @details Supports `*`, `**`, `?`, leading `/` root-anchor, trailing `/` directory match,
    ///          and bare basename globs (e.g. `*.tmp`, `.git/`, `**/cache/*.log`).
    /// @param[in] pattern Glob pattern string.
    /// @param[in] relPath Normalized relative POSIX path.
    /// @param[in] caseMode ASCII case sensitivity mode.
    /// @return True if relPath matches pattern within kMaxMatchSteps.
    [[nodiscard]] static bool matchGlob(std::string_view pattern,
                                        std::string_view relPath,
                                        GlobCaseMode caseMode = GlobCaseMode::Insensitive) noexcept;

    /// @brief Convert a TimeSpanUnit + count to milliseconds with overflow clamping (zero-heap).
    /// @param[in] unit Time span unit.
    /// @param[in] value Non-negative count.
    /// @return Equivalent duration in milliseconds (clamped to safe int64 max).
    [[nodiscard]] static std::int64_t timeSpanToMs(TimeSpanUnit unit,
                                                   std::uint32_t value) noexcept;

    /// @brief Evaluate a single SyncFilterSet against file attributes (zero-heap, noexcept).
    /// @param[in] relPath Normalized relative POSIX path.
    /// @param[in] sizeBytes File size in bytes.
    /// @param[in] mtimeMs File modification UTC epoch milliseconds.
    /// @param[in] filter Filter set to evaluate.
    /// @param[in] nowEpochMs Deterministic reference UTC epoch milliseconds.
    /// @return True if the file passes all rules in filter.
    [[nodiscard]] static bool acceptsSet(std::string_view relPath,
                                         std::uint64_t sizeBytes,
                                         std::int64_t mtimeMs,
                                         const SyncFilterSet& filter,
                                         std::int64_t nowEpochMs) noexcept;

    /// @brief Evaluate combined global + per-folder-pair filters (zero-heap, noexcept).
    /// @param[in] relPath Normalized relative POSIX path.
    /// @param[in] sizeBytes File size in bytes.
    /// @param[in] mtimeMs File modification UTC epoch milliseconds.
    /// @param[in] globalFilter Global filter set.
    /// @param[in] pairFilter Per-folder-pair filter (InheritAndMerge or OverrideGlobal).
    /// @param[in] nowEpochMs Deterministic reference UTC epoch milliseconds.
    /// @return True if the file should participate in synchronization.
    [[nodiscard]] static bool accepts(std::string_view relPath,
                                      std::uint64_t sizeBytes,
                                      std::int64_t mtimeMs,
                                      const SyncFilterSet& globalFilter,
                                      const FolderPairFilter& pairFilter,
                                      std::int64_t nowEpochMs) noexcept;
};

} // namespace tfm::sync
