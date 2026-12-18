/// @file FolderWatchService.cpp
/// @brief Implementation of RAII background FolderWatchService.
#include "FolderWatchService.h"

#include <cstdint>

#include <chrono>
#include <mutex>
#include <string_view>
#include <utility>
#include <vector>

#include "IFileWatcher.h"
#include "WatchDebouncer.h"

namespace tfm::file {

FolderWatchService::FolderWatchService(IFileWatcher& watcher,
                                       DebounceConfig debounceConfig,
                                       ClockFn clockFn)
    : watcher_{watcher}
    , clockFn_{std::move(clockFn)}
    , debouncer_{std::move(debounceConfig)} {}

FolderWatchService::~FolderWatchService() {
    stop();
}

void FolderWatchService::start(OnBatchFn onBatch) {
    if (running_.load()) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock{mutex_};
        onBatch_ = std::move(onBatch);
    }
    stopRequested_.store(false);
    running_.store(true);
    worker_ = std::thread{&FolderWatchService::runLoop, this};
}

void FolderWatchService::stop() {
    if (!running_.exchange(false)) {
        if (worker_.joinable()) {
            worker_.join();
        }
        return;
    }
    stopRequested_.store(true);
    watcher_.wakeUp();
    if (worker_.joinable()) {
        worker_.join();
    }
}

void FolderWatchService::setDebounceConfig(DebounceConfig cfg) {
    std::lock_guard<std::mutex> lock{mutex_};
    debouncer_.configure(std::move(cfg));
    watcher_.wakeUp();
}

WatchError FolderWatchService::addRoot(std::string_view rootPath, std::uint64_t& outWatchId) {
    return watcher_.addWatch(rootPath, outWatchId);
}

WatchError FolderWatchService::removeRoot(std::uint64_t watchId) {
    {
        std::lock_guard<std::mutex> lock{mutex_};
        debouncer_.dropWatch(watchId);
    }
    return watcher_.removeWatch(watchId);
}

void FolderWatchService::clearRoots() {
    {
        std::lock_guard<std::mutex> lock{mutex_};
        debouncer_.clear();
    }
    watcher_.clearWatches();
}

std::int64_t FolderWatchService::nowMs() const {
    if (clockFn_) {
        return clockFn_();
    }
    const auto now{std::chrono::steady_clock::now().time_since_epoch()};
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

void FolderWatchService::runLoop() {
    std::vector<WatchEvent> events{};
    while (!stopRequested_.load()) {
        std::uint32_t pollMs{250U};
        {
            std::lock_guard<std::mutex> lock{mutex_};
            pollMs = debouncer_.nextTimeoutMs(nowMs(), 250U);
        }

        events.clear();
        if (watcher_.pollEvents(pollMs, events)) {
            const std::int64_t t{nowMs()};
            std::lock_guard<std::mutex> lock{mutex_};
            for (const WatchEvent& ev : events) {
                debouncer_.ingest(ev, t);
            }
        }

        std::vector<DebouncedBatch> ready{};
        OnBatchFn cb{};
        {
            std::lock_guard<std::mutex> lock{mutex_};
            ready = debouncer_.flushReady(nowMs());
            cb = onBatch_;
        }
        if (cb) {
            for (const DebouncedBatch& batch : ready) {
                if (stopRequested_.load()) {
                    break;
                }
                cb(batch);
            }
        }
    }
}

} // namespace tfm::file
