/// @file SyncFilter.cpp
/// @brief Implementation of zero-regex, ReDoS-proof, zero-heap SyncFilter evaluator.
#include "SyncFilter.h"

#include <cstddef>
#include <cstdint>

#include <limits>
#include <string>
#include <string_view>

#include "AsciiUtils.h"

namespace tfm::sync {

namespace {

bool charEq(char a, char b, GlobCaseMode mode) noexcept {
    if (mode == GlobCaseMode::Sensitive) {
        return a == b;
    }
    return tfm::file::toLowerAscii(a) == tfm::file::toLowerAscii(b);
}

bool matchWildcard(std::string_view pat,
                   std::string_view txt,
                   bool starCrossesSlash,
                   GlobCaseMode mode) noexcept {
    std::size_t p{0U};
    std::size_t t{0U};
    std::size_t starP{std::string_view::npos};
    std::size_t starT{0U};
    std::size_t dblP{std::string_view::npos};
    std::size_t dblT{0U};
    std::size_t steps{0U};

    while (t < txt.size()) {
        if (++steps > SyncFilter::kMaxMatchSteps) {
            return false;
        }
        if (p < pat.size() && pat[p] == '*') {
            bool isDouble{false};
            while ((p + 1U) < pat.size() && pat[p + 1U] == '*') {
                isDouble = true;
                ++p;
            }
            ++p;
            if (isDouble || starCrossesSlash) {
                if (isDouble && p < pat.size() && pat[p] == '/') {
                    ++p;
                }
                dblP = p;
                dblT = t;
                starP = std::string_view::npos;
            } else {
                starP = p;
                starT = t;
            }
            continue;
        }
        if (p < pat.size() && ((pat[p] == '?' && txt[t] != '/') || charEq(pat[p], txt[t], mode))) {
            ++p;
            ++t;
            continue;
        }
        if (starP != std::string_view::npos && txt[starT] != '/') {
            ++starT;
            t = starT;
            p = starP;
            continue;
        }
        if (dblP != std::string_view::npos) {
            ++dblT;
            t = dblT;
            p = dblP;
            starP = std::string_view::npos;
            continue;
        }
        return false;
    }

    while (p < pat.size()) {
        if (pat[p] == '*') {
            ++p;
        } else if (pat[p] == '/' && p > 0U && pat[p - 1U] == '*') {
            ++p;
        } else {
            break;
        }
    }
    return p == pat.size();
}

bool matchDirPrefix(std::string_view dirPat,
                    std::string_view relPath,
                    bool anchored,
                    GlobCaseMode mode) noexcept {
    if (dirPat.empty()) {
        return false;
    }
    auto prefixMatchesAt = [&](std::size_t start) noexcept -> bool {
        if (relPath.size() <= start + dirPat.size()) {
            return false;
        }
        if (relPath[start + dirPat.size()] != '/') {
            return false;
        }
        for (std::size_t i{0U}; i < dirPat.size(); ++i) {
            if (!charEq(dirPat[i], relPath[start + i], mode)) {
                return false;
            }
        }
        return true;
    };

    if (anchored) {
        return prefixMatchesAt(0U);
    }
    if (prefixMatchesAt(0U)) {
        return true;
    }
    std::size_t pos{0U};
    while (pos < relPath.size()) {
        const std::size_t slash{relPath.find('/', pos)};
        if (slash == std::string_view::npos) {
            break;
        }
        if (prefixMatchesAt(slash + 1U)) {
            return true;
        }
        pos = slash + 1U;
    }
    return false;
}

} // namespace

bool SyncFilterSet::isDefault() const noexcept {
    return includePatterns.empty() &&
           excludePatterns.empty() &&
           minSizeBytes == 0U &&
           maxSizeBytes == 0U &&
           timeSpanUnit == TimeSpanUnit::None &&
           minMtimeMs == 0 &&
           maxMtimeMs == 0;
}

bool SyncFilter::matchGlob(std::string_view pattern,
                           std::string_view relPath,
                           GlobCaseMode caseMode) noexcept {
    if (pattern.empty() || relPath.empty() || pattern.size() > kMaxPatternLen) {
        return false;
    }
    if (pattern == "*" || pattern == "**") {
        return true;
    }

    const bool anchored{pattern.front() == '/'};
    if (anchored) {
        pattern.remove_prefix(1U);
    }
    if (pattern.empty()) {
        return false;
    }

    // Directory rule (trailing '/'): matches any file inside that directory.
    if (pattern.back() == '/') {
        pattern.remove_suffix(1U);
        return matchDirPrefix(pattern, relPath, anchored, caseMode);
    }

    const bool hasSlash{pattern.find('/') != std::string_view::npos};
    if (anchored || hasSlash) {
        return matchWildcard(pattern, relPath, false, caseMode);
    }

    // Bare pattern without '/': match against basename (or whole path if top-level).
    const std::size_t lastSlash{relPath.find_last_of('/')};
    const std::string_view base{
        (lastSlash == std::string_view::npos) ? relPath : relPath.substr(lastSlash + 1U)};
    return matchWildcard(pattern, base, true, caseMode);
}

std::int64_t SyncFilter::timeSpanToMs(TimeSpanUnit unit, std::uint32_t value) noexcept {
    if (unit == TimeSpanUnit::None || value == 0U) {
        return 0;
    }
    constexpr std::uint64_t kHourMs{3600ULL * 1000ULL};
    constexpr std::uint64_t kDayMs{24ULL * kHourMs};
    std::uint64_t unitMs{0U};
    switch (unit) {
        case TimeSpanUnit::None:
            return 0;
        case TimeSpanUnit::Hours:
            unitMs = kHourMs;
            break;
        case TimeSpanUnit::Days:
            unitMs = kDayMs;
            break;
        case TimeSpanUnit::Weeks:
            unitMs = 7ULL * kDayMs;
            break;
        case TimeSpanUnit::Months:
            unitMs = 30ULL * kDayMs;
            break;
        case TimeSpanUnit::Years:
            unitMs = 365ULL * kDayMs;
            break;
    }

    const std::uint64_t v{static_cast<std::uint64_t>(value)};
    constexpr std::uint64_t kMaxI64{
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())};
    if (v > (kMaxI64 / unitMs)) {
        return std::numeric_limits<std::int64_t>::max();
    }
    return static_cast<std::int64_t>(v * unitMs);
}

bool SyncFilter::acceptsSet(std::string_view relPath,
                            std::uint64_t sizeBytes,
                            std::int64_t mtimeMs,
                            const SyncFilterSet& filter,
                            std::int64_t nowEpochMs) noexcept {
    if (filter.isDefault()) {
        return true;
    }

    // 1. Include globs: empty means include all; otherwise must match at least one.
    if (!filter.includePatterns.empty()) {
        bool matchedInclude{false};
        for (const std::string& pat : filter.includePatterns) {
            if (matchGlob(pat, relPath, filter.caseMode)) {
                matchedInclude = true;
                break;
            }
        }
        if (!matchedInclude) {
            return false;
        }
    }

    // 2. Exclude globs: exclude always overrides include.
    for (const std::string& pat : filter.excludePatterns) {
        if (matchGlob(pat, relPath, filter.caseMode)) {
            return false;
        }
    }

    // 3. File size bounds.
    if (filter.minSizeBytes > 0U && sizeBytes < filter.minSizeBytes) {
        return false;
    }
    if (filter.maxSizeBytes > 0U && sizeBytes > filter.maxSizeBytes) {
        return false;
    }

    // 4. Explicit mtime bounds.
    if (filter.minMtimeMs > 0 && mtimeMs < filter.minMtimeMs) {
        return false;
    }
    if (filter.maxMtimeMs > 0 && mtimeMs > filter.maxMtimeMs) {
        return false;
    }

    // 5. Relative modification-age window.
    if (filter.timeSpanUnit != TimeSpanUnit::None && filter.timeSpanValue > 0U) {
        const std::int64_t spanMs{timeSpanToMs(filter.timeSpanUnit, filter.timeSpanValue)};
        const std::int64_t cutoff{
            (nowEpochMs > (std::numeric_limits<std::int64_t>::min() + spanMs))
                ? (nowEpochMs - spanMs)
                : std::numeric_limits<std::int64_t>::min()};
        if (mtimeMs < cutoff) {
            return false;
        }
    }

    return true;
}

bool SyncFilter::accepts(std::string_view relPath,
                         std::uint64_t sizeBytes,
                         std::int64_t mtimeMs,
                         const SyncFilterSet& globalFilter,
                         const FolderPairFilter& pairFilter,
                         std::int64_t nowEpochMs) noexcept {
    if (pairFilter.mode == PairFilterMode::OverrideGlobal) {
        return acceptsSet(relPath, sizeBytes, mtimeMs, pairFilter.filter, nowEpochMs);
    }
    return acceptsSet(relPath, sizeBytes, mtimeMs, globalFilter, nowEpochMs) &&
           acceptsSet(relPath, sizeBytes, mtimeMs, pairFilter.filter, nowEpochMs);
}

} // namespace tfm::sync
