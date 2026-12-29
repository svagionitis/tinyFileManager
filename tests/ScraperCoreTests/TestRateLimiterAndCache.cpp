/// @file TestRateLimiterAndCache.cpp
/// @brief Deterministic virtual-clock tests for RateLimiter and bounded LRU/TTL ResponseCache.

#include <cstdint>

#include <string>

#include <gtest/gtest.h>

#include "IHttpClient.h"
#include "RateLimiter.h"
#include "ResponseCache.h"
#include "ScraperTypes.h"
#include "ScraperUtils.h"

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

TEST(RateLimiterTests, CircuitBreakerTripsOnConsecutiveFailuresAndRecovers) {
    std::int64_t fakeNow{1000};
    tfm::scraper::RateLimiter limiter{[&fakeNow]() { return fakeNow; }};
    limiter.configure("imdb", {10U, 10U});

    // 2 failures below threshold (3) do not trip the circuit; success resets count.
    limiter.notifyFailure("imdb", 3U, 5000U);
    limiter.notifyFailure("imdb", 3U, 5000U);
    EXPECT_TRUE(limiter.tryAcquire("imdb"));
    limiter.notifySuccess("imdb");
    limiter.notifyFailure("imdb", 3U, 5000U);
    limiter.notifyFailure("imdb", 3U, 5000U);
    EXPECT_TRUE(limiter.tryAcquire("imdb"));

    // 3rd consecutive failure trips cooldown for 5000ms.
    limiter.notifyFailure("imdb", 3U, 5000U);
    EXPECT_FALSE(limiter.tryAcquire("imdb"));
    fakeNow += 4999;
    EXPECT_FALSE(limiter.tryAcquire("imdb"));
    fakeNow += 1;
    EXPECT_TRUE(limiter.tryAcquire("imdb"));

    // Threshold 0 is safely clamped to 1.
    limiter.notifyFailure("zero", 0U, 2000U);
    EXPECT_FALSE(limiter.tryAcquire("zero"));
}

TEST(ResponseCacheTests, NegativeCacheEntriesShareLruAndExpireProperly) {
    std::int64_t fakeNow{0};
    tfm::scraper::ResponseCache cache{2U, 10000, [&fakeNow]() { return fakeNow; }};

    cache.putNegative("missing:1", 2000);
    std::string out{"stale"};
    EXPECT_EQ(cache.lookup("missing:1", out), tfm::scraper::CacheLookup::NegativeHit);
    EXPECT_TRUE(out.empty());
    EXPECT_FALSE(cache.get("missing:1", out));

    // Expire negative entry after 2000ms.
    fakeNow += 2000;
    EXPECT_EQ(cache.lookup("missing:1", out), tfm::scraper::CacheLookup::Miss);

    // Overwrite negative entry with positive value.
    cache.putNegative("k1", 5000);
    cache.put("k1", "ok-body");
    EXPECT_EQ(cache.lookup("k1", out), tfm::scraper::CacheLookup::Hit);
    EXPECT_EQ(out, "ok-body");
}

TEST(ScraperUtilsTests, ParseRetryAfterMsClampsAndRejectsInvalidValues) {
    EXPECT_EQ(tfm::scraper::parseRetryAfterMs("0"), 1000U);
    EXPECT_EQ(tfm::scraper::parseRetryAfterMs("  45  "), 45000U);
    EXPECT_EQ(tfm::scraper::parseRetryAfterMs("300"), 300000U);
    EXPECT_EQ(tfm::scraper::parseRetryAfterMs("9999999999999999"), 300000U);
    // Heap-length trimmed inputs (> 15B SSO threshold) guard against dangling string_view.
    EXPECT_EQ(tfm::scraper::parseRetryAfterMs("   9999999999999999   "), 300000U);
    EXPECT_EQ(tfm::scraper::parseRetryAfterMs("   000000000000000045   "), 45000U);
    EXPECT_EQ(tfm::scraper::parseRetryAfterMs("   000000000000000012x   ", 7000U), 7000U);
    EXPECT_EQ(tfm::scraper::parseRetryAfterMs("", 7000U), 7000U);
    EXPECT_EQ(tfm::scraper::parseRetryAfterMs("-5", 7000U), 7000U);
    EXPECT_EQ(tfm::scraper::parseRetryAfterMs("12s", 7000U), 7000U);
    EXPECT_EQ(tfm::scraper::parseRetryAfterMs("Wed, 21 Oct 2015 07:28:00 GMT", 7000U), 7000U);
}

TEST(ScraperUtilsTests, FetchCachedGetCaches404AndTripsCircuitOn5xx) {
    class ScriptedHttp final : public tfm::scraper::IHttpClient {
    public:
        std::uint16_t status{200U};
        std::uint32_t retryAfterSec{0U};
        std::string body{};
        int calls{0};

        bool get(const tfm::scraper::HttpRequest&, tfm::scraper::HttpResponse& out) override {
            ++calls;
            out.statusCode = status;
            out.retryAfterSec = retryAfterSec;
            out.body = body;
            return true;
        }
    };

    std::int64_t fakeNow{0};
    tfm::scraper::RateLimiter limiter{[&fakeNow]() { return fakeNow; }};
    tfm::scraper::ResponseCache cache{16U, 10000, [&fakeNow]() { return fakeNow; }};
    ScriptedHttp http{};
    tfm::scraper::HttpRequest req{};
    req.url = "https://example.invalid/item";
    std::string out{};

    // First 404 hits HTTP once; second call is served as NegativeHit without HTTP.
    http.status = 404U;
    EXPECT_EQ(tfm::scraper::fetchCachedGet(http, "prov", req, "item:404", &limiter, &cache, out),
              tfm::scraper::ScraperError::NotFound);
    EXPECT_EQ(http.calls, 1);
    EXPECT_EQ(tfm::scraper::fetchCachedGet(http, "prov", req, "item:404", &limiter, &cache, out),
              tfm::scraper::ScraperError::NotFound);
    EXPECT_EQ(http.calls, 1);

    // 5 consecutive 503 responses trip the circuit breaker (next call returns RateLimited).
    http.status = 503U;
    for (int i{0}; i < 5; ++i) {
        EXPECT_EQ(tfm::scraper::fetchCachedGet(http, "flaky", req, "", &limiter, &cache, out),
                  tfm::scraper::ScraperError::NetworkError);
    }
    const int callsBeforeTrip{http.calls};
    EXPECT_EQ(tfm::scraper::fetchCachedGet(http, "flaky", req, "", &limiter, &cache, out),
              tfm::scraper::ScraperError::RateLimited);
    EXPECT_EQ(http.calls, callsBeforeTrip);
}

} // namespace
