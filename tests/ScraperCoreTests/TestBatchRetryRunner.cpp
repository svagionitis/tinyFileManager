/// @file TestBatchRetryRunner.cpp
/// @brief Edge-case unit and concurrency tests for BatchRetryRunner.
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "BatchRetryQueue.h"
#include "BatchRetryRunner.h"
#include "CancelToken.h"
#include "MockFileSystem.h"
#include "RateLimiter.h"

namespace {

using namespace tfm::scraper;

TEST(BatchRetryRunnerTest, EmptyQueueDoesNotSaveAndHandlesOutcomes) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/data"), tfm::file::FileError::Ok);
    BatchRetryQueue queue{};
    RetryRunnerConfig cfg{};
    cfg.queuePath = "/data/batch_retry.json";
    cfg.maxAttempts = 2U;

    BatchRetryRunner runner{
        fs,
        queue,
        [](const RetryItem& item, const tfm::file::CancelToken&) -> RetryOutcome {
            if (item.itemKey == "ok") {
                return {RetryDisposition::Succeeded, ScraperError::Ok, 0};
            }
            if (item.itemKey == "perm") {
                return {RetryDisposition::PermanentFail, ScraperError::NotFound, 0};
            }
            if (item.itemKey == "throw") {
                throw std::runtime_error("boom");
            }
            return {RetryDisposition::RetryableFail, ScraperError::RateLimited, 90000};
        },
        cfg};

    tfm::file::CancelSource cs{};
    const RetryTickStats emptyStats{runner.runOnce(1000, cs.token())};
    EXPECT_EQ(emptyStats.attempted, 0U);
    EXPECT_FALSE(emptyStats.saved);
    EXPECT_FALSE(fs.exists("/data/batch_retry.json"));

    ASSERT_TRUE(runner.enqueue("ok", ScraperMediaKind::Movie, "tmdb",
                               ScraperError::NetworkError, 0, 100));
    ASSERT_TRUE(runner.enqueue("perm", ScraperMediaKind::Movie, "tmdb",
                               ScraperError::NetworkError, 0, 100));
    ASSERT_TRUE(runner.enqueue("retry", ScraperMediaKind::Movie, "tmdb",
                               ScraperError::RateLimited, 0, 100));
    ASSERT_TRUE(runner.enqueue("throw", ScraperMediaKind::Movie, "tmdb",
                               ScraperError::NetworkError, 0, 100));

    const RetryTickStats st{runner.runOnce(1000, cs.token())};
    EXPECT_EQ(st.attempted, 4U);
    EXPECT_EQ(st.succeeded, 1U);
    EXPECT_EQ(st.dropped, 1U);
    EXPECT_EQ(st.rescheduled, 2U);
    // "retry" and "throw" both reach attempts == 2 == maxAttempts and are pruned.
    EXPECT_EQ(st.pruned, 2U);
    EXPECT_TRUE(st.saved);
    EXPECT_EQ(runner.queueSize(), 0U);
}

TEST(BatchRetryRunnerTest, RespectsCancelAndRateLimiterCircuitBreaker) {
    tfm::test::MockFileSystem fs{};
    BatchRetryQueue queue{};
    RateLimiter limiter{};
    limiter.notifyRateLimited("blocked", 60000U);

    ASSERT_TRUE(queue.enqueue("b1", ScraperMediaKind::Movie, "blocked",
                              ScraperError::RateLimited, 0, 5));
    ASSERT_TRUE(queue.enqueue("a1", ScraperMediaKind::Movie, "open",
                              ScraperError::NetworkError, 0, 10));
    ASSERT_TRUE(queue.enqueue("a2", ScraperMediaKind::Movie, "open",
                              ScraperError::NetworkError, 0, 15));

    tfm::file::CancelSource cs{};
    RetryRunnerConfig cfg{};
    cfg.autoSave = false;

    std::size_t calls{0U};
    BatchRetryRunner runner{
        fs,
        queue,
        [&](const RetryItem&, const tfm::file::CancelToken&) -> RetryOutcome {
            ++calls;
            cs.cancel();
            return {RetryDisposition::Succeeded, ScraperError::Ok, 0};
        },
        cfg,
        &limiter};

    const RetryTickStats st{runner.runOnce(1000, cs.token())};
    EXPECT_EQ(st.skippedRateLimit, 1U);
    EXPECT_EQ(st.attempted, 1U);
    EXPECT_EQ(st.succeeded, 1U);
    EXPECT_TRUE(st.canceled);
    EXPECT_EQ(calls, 1U);
    // Remaining: "b1" (skipped) and "a2" (not reached due to cancel).
    EXPECT_EQ(runner.queueSize(), 2U);
}

TEST(BatchRetryRunnerTest, BackgroundThreadPreventsDoubleStartAndStopsFast) {
    tfm::test::MockFileSystem fs{};
    BatchRetryQueue queue{};
    std::atomic<std::uint32_t> processed{0U};

    RetryRunnerConfig cfg{};
    cfg.pollIntervalMs = 3600000U; // 1 hour — stop() must wake immediately.
    cfg.autoSave = false;

    BatchRetryRunner runner{
        fs,
        queue,
        [&](const RetryItem&, const tfm::file::CancelToken&) -> RetryOutcome {
            processed.fetch_add(1U);
            return {RetryDisposition::Succeeded, ScraperError::Ok, 0};
        },
        cfg,
        nullptr,
        []() { return std::int64_t{5000}; }};

    ASSERT_TRUE(runner.enqueue("m1", ScraperMediaKind::Movie, "tmdb",
                               ScraperError::NetworkError, 0, 100));
    ASSERT_TRUE(runner.start());
    EXPECT_TRUE(runner.isRunning());
    EXPECT_FALSE(runner.start());

    for (int i{0}; i < 50 && processed.load() == 0U; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    const auto t0{std::chrono::steady_clock::now()};
    runner.stop();
    const auto elapsedMs{
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0)
            .count()};
    EXPECT_FALSE(runner.isRunning());
    EXPECT_EQ(processed.load(), 1U);
    EXPECT_EQ(runner.queueSize(), 0U);
    EXPECT_LT(elapsedMs, 2000);
}

} // namespace
