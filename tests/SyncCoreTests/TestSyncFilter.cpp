/// @file TestSyncFilter.cpp
/// @brief Zero-heap (CERT ERR55-CPP), ReDoS, glob, size, time-span, and pair-merge tests for SyncFilter.
#include <cstdint>

#include <limits>
#include <string>

#include <gtest/gtest.h>

#include "SyncFilter.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::sync::FolderPairFilter;
using tfm::sync::GlobCaseMode;
using tfm::sync::PairFilterMode;
using tfm::sync::SyncFilter;
using tfm::sync::SyncFilterSet;
using tfm::sync::TimeSpanUnit;

TEST(TestSyncFilter, GlobMatcherIsZeroHeapAndHandlesWildcardsDirsAndRedos) {
    // Adversarial ReDoS pattern built outside ZeroHeapGuard.
    const std::string redosPat{"*a*a*a*a*a*a*a*a*a*a*b"};
    const std::string redosTxt(120U, 'a');

    tfm::test::ZeroHeapGuard guard{};

    // Bare basename wildcards.
    EXPECT_TRUE(SyncFilter::matchGlob("*.tmp", "a/b/cache.TMP"));
    EXPECT_FALSE(SyncFilter::matchGlob("*.tmp", "a/b/cache.TMP", GlobCaseMode::Sensitive));
    EXPECT_TRUE(SyncFilter::matchGlob("file?.txt", "dir/file1.txt"));
    EXPECT_FALSE(SyncFilter::matchGlob("file?.txt", "dir/file12.txt"));

    // Root-anchored vs nested paths.
    EXPECT_TRUE(SyncFilter::matchGlob("/root.txt", "root.txt"));
    EXPECT_FALSE(SyncFilter::matchGlob("/root.txt", "sub/root.txt"));

    // Directory prefix rules (trailing '/').
    EXPECT_TRUE(SyncFilter::matchGlob(".git/", ".git/config"));
    EXPECT_TRUE(SyncFilter::matchGlob(".git/", "repo/.git/HEAD"));
    EXPECT_TRUE(SyncFilter::matchGlob("/cache/", "cache/a.bin"));
    EXPECT_FALSE(SyncFilter::matchGlob("/cache/", "sub/cache/a.bin"));

    // Recursive `**` glob.
    EXPECT_TRUE(SyncFilter::matchGlob("logs/**/*.log", "logs/2026/12/app.log"));
    EXPECT_TRUE(SyncFilter::matchGlob("logs/**/*.log", "logs/app.log"));
    EXPECT_FALSE(SyncFilter::matchGlob("logs/**/*.log", "other/app.log"));

    // ReDoS pattern terminates cleanly within kMaxMatchSteps with 0 allocations.
    EXPECT_FALSE(SyncFilter::matchGlob(redosPat, redosTxt));

    // Overflow-safe large time span clamps cleanly.
    EXPECT_EQ(SyncFilter::timeSpanToMs(TimeSpanUnit::Years, 4000000000U),
              std::numeric_limits<std::int64_t>::max());

    EXPECT_EQ(guard.allocCount(), 0U);
}

TEST(TestSyncFilter, EvaluatesIncludeExcludeSizeTimeSpanAndPairModesZeroHeap) {
    SyncFilterSet global{};
    global.includePatterns = {"*.mkv", "*.mp4", "*.nfo"};
    global.excludePatterns = {"*.tmp", ".git/", "*sample*"};
    global.minSizeBytes = 100U;
    global.maxSizeBytes = 10000U;
    global.timeSpanUnit = TimeSpanUnit::Days;
    global.timeSpanValue = 7U;

    FolderPairFilter inheritPair{};
    inheritPair.mode = PairFilterMode::InheritAndMerge;
    inheritPair.filter.excludePatterns = {"*.nfo"};

    FolderPairFilter overridePair{};
    overridePair.mode = PairFilterMode::OverrideGlobal;
    overridePair.filter.includePatterns = {"*.tmp"};

    constexpr std::int64_t kDayMs{86400LL * 1000LL};
    constexpr std::int64_t kNow{100LL * kDayMs};

    tfm::test::ZeroHeapGuard guard{};

    // Passes global + inheritPair.
    EXPECT_TRUE(SyncFilter::accepts("movies/dune.mkv", 2000U, kNow - (2LL * kDayMs),
                                    global, inheritPair, kNow));
    // Excluded by pair-level exclude (`*.nfo`).
    EXPECT_FALSE(SyncFilter::accepts("movies/dune.nfo", 500U, kNow - kDayMs,
                                     global, inheritPair, kNow));
    // Excluded by global exclude (`*sample*`) even though `*.mkv` matches include.
    EXPECT_FALSE(SyncFilter::accepts("movies/dune.sample.mkv", 2000U, kNow - kDayMs,
                                     global, inheritPair, kNow));
    // Rejected by size bounds (too small / too large).
    EXPECT_FALSE(SyncFilter::accepts("movies/tiny.mkv", 50U, kNow - kDayMs,
                                     global, inheritPair, kNow));
    EXPECT_FALSE(SyncFilter::accepts("movies/huge.mkv", 20000U, kNow - kDayMs,
                                     global, inheritPair, kNow));
    // Rejected by 7-day modification-age window (10 days old).
    EXPECT_FALSE(SyncFilter::accepts("movies/old.mkv", 2000U, kNow - (10LL * kDayMs),
                                     global, inheritPair, kNow));

    // OverrideGlobal ignores global excludes and size/age limits.
    EXPECT_TRUE(SyncFilter::accepts("scratch/a.tmp", 10U, 0,
                                    global, overridePair, kNow));
    EXPECT_FALSE(SyncFilter::accepts("movies/dune.mkv", 2000U, kNow,
                                     global, overridePair, kNow));

    // Inverted size bounds (min > max) deterministically reject all entries.
    SyncFilterSet inverted{};
    inverted.minSizeBytes = 500U;
    inverted.maxSizeBytes = 100U;
    EXPECT_FALSE(SyncFilter::acceptsSet("a.mkv", 300U, kNow, inverted, kNow));

    EXPECT_EQ(guard.allocCount(), 0U);
}

} // namespace
