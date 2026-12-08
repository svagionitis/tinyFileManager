/// @file TestTaskTracker.cpp
/// @brief Unit tests for FileCore::TaskTracker lifecycle, progress, and cancellation.
#include <atomic>
#include <vector>

#include <gtest/gtest.h>

#include "TaskTracker.h"

namespace {

using tfm::file::TaskInfo;
using tfm::file::TaskState;
using tfm::file::TaskTracker;
using tfm::file::TrackedHandle;

TEST(TestTaskTracker, TracksLifecycleAggregateProgressAndPerJobCancellation) {
    TaskTracker tracker{};
    std::atomic<int> notifications{0};
    tracker.setObserver([&notifications]() {
        ++notifications;
    });

    const TrackedHandle h1{tracker.createTask("Scan /movies", 10U)};
    const TrackedHandle h2{tracker.createTask("Scan /tv", 10U)};
    EXPECT_EQ(tracker.remainingCount(), 2U);
    EXPECT_EQ(tracker.aggregatePercent(), 0);

    tracker.markRunning(h1.id);
    tracker.updateProgress(h1.id, 5U, 10U, "/movies/Matrix");
    EXPECT_EQ(tracker.aggregatePercent(), 25); // 5 / 20

    // Cancel queued job #2 individually; job #1 stays unaffected.
    EXPECT_TRUE(tracker.cancelTask(h2.id));
    EXPECT_TRUE(h2.cancel.isCanceled());
    EXPECT_FALSE(h1.cancel.isCanceled());
    EXPECT_EQ(tracker.remainingCount(), 1U);
    EXPECT_EQ(tracker.aggregatePercent(), 50); // 5 / 10

    tracker.markFinished(h1.id, TaskState::Completed);
    EXPECT_EQ(tracker.remainingCount(), 0U);
    EXPECT_EQ(tracker.aggregatePercent(), 100);
    EXPECT_GT(notifications.load(), 0);

    tracker.pruneFinished();
    EXPECT_TRUE(tracker.snapshot().empty());
}

} // namespace
