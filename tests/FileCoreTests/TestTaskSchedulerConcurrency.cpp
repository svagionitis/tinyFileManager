/// @file TestTaskSchedulerConcurrency.cpp
/// @brief Concurrency, backpressure, cancellation, and shutdown tests for TaskScheduler.

#include <cstdint>

#include <atomic>
#include <chrono>
#include <thread>

#include <gtest/gtest.h>

#include "CancelToken.h"
#include "TaskScheduler.h"

namespace {

TEST(TaskSchedulerTests, ExecutesAllQueuedTasksConcurrently) {
    tfm::file::TaskScheduler scheduler{4U, 128U};
    std::atomic<std::uint32_t> executed{0U};

    constexpr std::uint32_t kTotal{64U};
    for (std::uint32_t idx{0U}; idx < kTotal; ++idx) {
        const auto status{scheduler.submit([&executed](const tfm::file::CancelToken&) {
            executed.fetch_add(1U, std::memory_order_relaxed);
        })};
        ASSERT_EQ(status, tfm::file::SubmitStatus::Accepted);
    }

    scheduler.waitIdle();
    EXPECT_EQ(executed.load(std::memory_order_relaxed), kTotal);
}

TEST(TaskSchedulerTests, SkipsPreCanceledTasksAndRejectsAfterShutdown) {
    tfm::file::TaskScheduler scheduler{2U, 16U};
    tfm::file::CancelSource cancelSrc{};
    cancelSrc.cancel();

    std::atomic<std::uint32_t> ran{0U};
    const auto st1{scheduler.submit(
        [&ran](const tfm::file::CancelToken&) {
            ran.fetch_add(1U, std::memory_order_relaxed);
        },
        cancelSrc.token())};
    EXPECT_EQ(st1, tfm::file::SubmitStatus::Accepted);

    scheduler.waitIdle();
    EXPECT_EQ(ran.load(std::memory_order_relaxed), 0U);

    scheduler.shutdown();
    const auto st2{scheduler.submit([](const tfm::file::CancelToken&) {})};
    EXPECT_EQ(st2, tfm::file::SubmitStatus::ShuttingDown);
}

TEST(TaskSchedulerTests, EnforcesBoundedQueueBackpressure) {
    tfm::file::TaskScheduler scheduler{1U, 1U};
    std::atomic<bool> releaseWorker{false};
    std::atomic<bool> workerEntered{false};

    // Occupy the single worker thread so subsequent tasks queue up.
    ASSERT_EQ(scheduler.submit([&](const tfm::file::CancelToken&) {
        workerEntered.store(true, std::memory_order_release);
        while (!releaseWorker.load(std::memory_order_acquire)) {
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
    }), tfm::file::SubmitStatus::Accepted);

    while (!workerEntered.load(std::memory_order_acquire)) {
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }

    // Queue capacity is 1: first queued task accepted, second must return QueueFull.
    EXPECT_EQ(scheduler.submit([](const tfm::file::CancelToken&) {}),
              tfm::file::SubmitStatus::Accepted);
    EXPECT_EQ(scheduler.submit([](const tfm::file::CancelToken&) {}),
              tfm::file::SubmitStatus::QueueFull);

    releaseWorker.store(true, std::memory_order_release);
    scheduler.waitIdle();
}

} // namespace
