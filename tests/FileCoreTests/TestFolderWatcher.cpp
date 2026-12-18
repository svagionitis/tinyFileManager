/// @file TestFolderWatcher.cpp
/// @brief Deterministic debounce, zero-heap ignore, RAII service, and native OS watcher tests.
#include <cstdint>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "FolderWatchService.h"
#include "IFileWatcher.h"
#include "OsFileWatcher.h"
#include "WatchDebouncer.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::file::DebounceConfig;
using tfm::file::DebouncedBatch;
using tfm::file::FolderWatchService;
using tfm::file::IFileWatcher;
using tfm::file::OsFileWatcher;
using tfm::file::WatchConfig;
using tfm::file::WatchDebouncer;
using tfm::file::WatchError;
using tfm::file::WatchEvent;
using tfm::file::WatchEventKind;

class MockFileWatcher final : public IFileWatcher {
public:
    WatchError addWatch(std::string_view rootPath, std::uint64_t& outWatchId) override {
        std::lock_guard<std::mutex> lock{mu_};
        outWatchId = nextId_++;
        roots_.push_back(std::string{rootPath});
        return WatchError::Ok;
    }

    WatchError removeWatch(std::uint64_t watchId) override {
        (void)watchId;
        return WatchError::Ok;
    }

    void clearWatches() override {
        std::lock_guard<std::mutex> lock{mu_};
        roots_.clear();
    }

    void pushEvent(WatchEvent ev) {
        {
            std::lock_guard<std::mutex> lock{mu_};
            queue_.push_back(std::move(ev));
        }
        cv_.notify_one();
    }

    bool pollEvents(std::uint32_t timeoutMs, std::vector<WatchEvent>& outEvents) override {
        std::unique_lock<std::mutex> lock{mu_};
        cv_.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                     [this]() { return woken_ || !queue_.empty(); });
        woken_ = false;
        if (queue_.empty()) {
            return false;
        }
        while (!queue_.empty()) {
            outEvents.push_back(std::move(queue_.front()));
            queue_.pop_front();
        }
        return true;
    }

    void wakeUp() noexcept override {
        {
            std::lock_guard<std::mutex> lock{mu_};
            woken_ = true;
        }
        cv_.notify_all();
    }

private:
    std::mutex mu_{};
    std::condition_variable cv_{};
    std::uint64_t nextId_{1U};
    std::vector<std::string> roots_{};
    std::deque<WatchEvent> queue_{};
    bool woken_{false};
};

TEST(TestFolderWatcher, DebouncerCoalescesBurstsRespectsMaxWaitAndZeroHeapIgnores) {
    DebounceConfig cfg{};
    cfg.idleWindowMs = 500;
    cfg.maxWaitMs = 1500;
    cfg.maxPathsPerBatch = 3U;
    WatchDebouncer deb{cfg};

    // Zero-heap ignore filter + nextTimeoutMs verification.
    {
        tfm::test::ZeroHeapGuard guard{};
        EXPECT_TRUE(deb.isIgnoredPath(".tfm.lock"));
        EXPECT_TRUE(deb.isIgnoredPath("Movies/Dune.mkv.TFM-PART"));
        EXPECT_TRUE(deb.isIgnoredPath("download.crdownload"));
        EXPECT_TRUE(deb.isIgnoredPath("../escape.mkv"));
        EXPECT_FALSE(deb.isIgnoredPath("Movies/Dune (2021).mkv"));
        EXPECT_EQ(deb.nextTimeoutMs(1000, 250U), 250U);
        EXPECT_EQ(guard.allocCount(), 0U);
    }

    // Ignored transient file does not enqueue a pending root.
    deb.ingest(WatchEvent{1U, "/lib", ".tfm.lock", WatchEventKind::Created, 1000}, 1000);
    EXPECT_EQ(deb.pendingRootCount(), 0U);

    // Burst of events coalesced into a single batch after idleWindowMs.
    deb.ingest(WatchEvent{1U, "/lib", "a.mkv", WatchEventKind::Created, 1000}, 1000);
    deb.ingest(WatchEvent{1U, "/lib", "a.mkv", WatchEventKind::Modified, 1200}, 1200);
    deb.ingest(WatchEvent{1U, "/lib", "b.mkv", WatchEventKind::Created, 1400}, 1400);
    EXPECT_TRUE(deb.flushReady(1800).empty());
    EXPECT_EQ(deb.nextTimeoutMs(1800, 500U), 100U);

    const std::vector<DebouncedBatch> ready{deb.flushReady(1900)};
    ASSERT_EQ(ready.size(), 1U);
    EXPECT_EQ(ready[0].watchId, 1U);
    EXPECT_EQ(ready[0].rootPath, "/lib");
    EXPECT_EQ(ready[0].changedRelPaths.size(), 2U);
    EXPECT_FALSE(ready[0].overflowed);

    // Continuous writes flush when maxWaitMs ceiling is reached, and path cap marks overflowed.
    deb.ingest(WatchEvent{2U, "/tv", "e1.mkv", WatchEventKind::Modified, 2000}, 2000);
    deb.ingest(WatchEvent{2U, "/tv", "e2.mkv", WatchEventKind::Modified, 2400}, 2400);
    deb.ingest(WatchEvent{2U, "/tv", "e3.mkv", WatchEventKind::Modified, 2800}, 2800);
    deb.ingest(WatchEvent{2U, "/tv", "e4.mkv", WatchEventKind::Modified, 3200}, 3200);
    EXPECT_TRUE(deb.flushReady(3400).empty());
    const std::vector<DebouncedBatch> capped{deb.flushReady(3500)};
    ASSERT_EQ(capped.size(), 1U);
    EXPECT_EQ(capped[0].changedRelPaths.size(), 3U);
    EXPECT_TRUE(capped[0].overflowed);
}

TEST(TestFolderWatcher, ServiceRoutesMockEventsAndShutsDownCleanly) {
    MockFileWatcher mock{};
    DebounceConfig cfg{};
    cfg.idleWindowMs = 60;
    cfg.maxWaitMs = 200;

    FolderWatchService svc{mock, cfg};
    std::uint64_t wid{0U};
    ASSERT_EQ(svc.addRoot("/watched", wid), WatchError::Ok);

    std::mutex mu{};
    std::condition_variable cv{};
    std::vector<DebouncedBatch> received{};

    svc.start([&](const DebouncedBatch& b) {
        {
            std::lock_guard<std::mutex> lock{mu};
            received.push_back(b);
        }
        cv.notify_one();
    });
    EXPECT_TRUE(svc.isRunning());

    mock.pushEvent(WatchEvent{wid, "/watched", "Movie.mkv", WatchEventKind::Created, 0});
    {
        std::unique_lock<std::mutex> lock{mu};
        ASSERT_TRUE(cv.wait_for(lock, std::chrono::milliseconds(2000),
                                [&]() { return !received.empty(); }));
    }
    EXPECT_EQ(received[0].rootPath, "/watched");
    ASSERT_EQ(received[0].changedRelPaths.size(), 1U);
    EXPECT_EQ(received[0].changedRelPaths[0], "Movie.mkv");

    svc.stop();
    EXPECT_FALSE(svc.isRunning());
}

TEST(TestFolderWatcher, OsFileWatcherDetectsRealTempFileChangesAndValidatesErrors) {
    namespace stdfs = std::filesystem;
    const stdfs::path tmpRoot{stdfs::temp_directory_path() / "tfm_os_watcher_test_dir"};
    std::error_code ec{};
    stdfs::remove_all(tmpRoot, ec);
    ASSERT_TRUE(stdfs::create_directories(tmpRoot, ec));

    WatchConfig wCfg{};
    wCfg.recursive = true;
    wCfg.maxWatches = 1U;
    OsFileWatcher watcher{wCfg};

    std::uint64_t badId{0U};
    EXPECT_EQ(watcher.addWatch("/nonexistent/tfm_no_such_watch_dir", badId),
              WatchError::InvalidPath);
    EXPECT_EQ(watcher.removeWatch(999U), WatchError::NotWatching);

    const std::string rootStr{tmpRoot.u8string()};
    std::uint64_t wid{0U};
    ASSERT_EQ(watcher.addWatch(rootStr, wid), WatchError::Ok);
    EXPECT_NE(wid, 0U);
    EXPECT_EQ(watcher.addWatch(rootStr, badId), WatchError::LimitReached);

    // Write a real file inside the watched directory and verify OS notification arrives.
    {
        std::ofstream ofs{tmpRoot / "arrival.mkv", std::ios::binary};
        ofs << "TESTDATA";
    }

    std::vector<WatchEvent> events{};
    bool gotEvent{false};
    for (int attempt{0}; attempt < 10 && !gotEvent; ++attempt) {
        if (watcher.pollEvents(150U, events) && !events.empty()) {
            gotEvent = true;
        }
    }
    EXPECT_TRUE(gotEvent);
    if (!events.empty()) {
        EXPECT_EQ(events[0].watchId, wid);
        EXPECT_FALSE(events[0].relativePath.empty());
    }

    EXPECT_EQ(watcher.removeWatch(wid), WatchError::Ok);
    stdfs::remove_all(tmpRoot, ec);
}

} // namespace
