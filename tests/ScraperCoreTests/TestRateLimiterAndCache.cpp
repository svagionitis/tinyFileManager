/// @file TestRateLimiterAndCache.cpp
/// @brief Deterministic virtual-clock tests for RateLimiter and bounded LRU/TTL ResponseCache.

#include <cstdint>

#include <string>

#include <gtest/gtest.h>

#include "RateLimiter.h"
#include "ResponseCache.h"

namespace {

TEST(RateLimiterTests, EnforcesBurstRefillAnd429Cooldown) {
    std::int64_t fakeNow{1000};
    tfm::scraper::RateLimiter limiter{[&fakeNow]() { return fakeNow; }};
    limiter.configure("tmdb", {2U, 1U});

    EXPECT_TRUE(limiter.tryAcquire("tmdb"));
    EXPECT_TRUE(limiter.tryAcquire("tmdb"));
    EXPECT_FALSE(limiter.tryAcquire("tmdb"));

    // Advance 1000ms -> 1 token refilled.
    fakeNow += 1000;
    EXPECT_TRUE(limiter.tryAcquire("tmdb"));
    EXPECT_FALSE(limiter.tryAcquire("tmdb"));

    // HTTP 429 cooldown blocks until expiry.
    limiter.notifyRateLimited("tmdb", 5000U);
    fakeNow += 4999;
    EXPECT_FALSE(limiter.tryAcquire("tmdb"));
    fakeNow += 1001;
    EXPECT_TRUE(limiter.tryAcquire("tmdb"));
}

TEST(ResponseCacheTests, EnforcesTtlExpiryAndLruEviction) {
    std::int64_t fakeNow{1000};
    tfm::scraper::ResponseCache cache{2U, 5000, [&fakeNow]() { return fakeNow; }};

    cache.put("k1", "v1");
    cache.put("k2", "v2");

    std::string out{};
    ASSERT_TRUE(cache.get("k1", out));
    EXPECT_EQ(out, "v1");

    // k2 is now LRU; inserting k3 must evict k2 while preserving k1.
    cache.put("k3", "v3");
    EXPECT_EQ(cache.size(), 2U);
    EXPECT_FALSE(cache.get("k2", out));
    EXPECT_TRUE(cache.get("k1", out));
    EXPECT_TRUE(cache.get("k3", out));

    // Advance past TTL -> k1 expires.
    fakeNow += 6000;
    EXPECT_FALSE(cache.get("k1", out));
}

} // namespace
