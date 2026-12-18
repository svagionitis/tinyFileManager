/// @file FolderWatchService.h
/// @brief RAII background folder-watching service combining IFileWatcher and WatchDebouncer.
#pragma once

#include <cstdint>

#include <atomic>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

#include "IFileWatcher.h"
#include "WatchDebouncer.h"

namespace tfm::file {

/// @class FolderWatchService
/// @brief Runs an IFileWatcher + WatchDebouncer loop on a dedicated RAII worker thread.
class FolderWatchService final {
public:
    using OnBatchFn = std::function<void(const DebouncedBatch&)>;
    using ClockFn = std::function<std::int64_t()>;

    /// @brief Construct a FolderWatchService bound to an injectable IFileWatcher seam.
    /// @param[in,out] watcher Non-owning reference to IFileWatcher (OsFileWatcher or MockFileWatcher).
    /// @param[in] debounceConfig Burst-coalescing and ignore-suffix configuration.
    /// @param[in] clockFn Optional monotonic millisecond clock (defaults to steady_clock).
    explicit FolderWatchService(IFileWatcher& watcher,
                                DebounceConfig debounceConfig = {},
                                ClockFn clockFn = {});

    /// @brief Stop worker thread, invoke watcher.wakeUp(), and join cleanly.
    ~FolderWatchService();

    FolderWatchService(const FolderWatchService&) = delete;
    FolderWatchService& operator=(const FolderWatchService&) = delete;
    FolderWatchService(FolderWatchService&&) = delete;
    FolderWatchService& operator=(FolderWatchService&&) = delete;

    /// @brief Start the background watching thread (idempotent if already running).
    /// @param[in] onBatch Callback invoked on the watcher thread for each ready DebouncedBatch.
    void start(OnBatchFn onBatch);

    /// @brief Stop the background watching thread and join cleanly.
    void stop();

    /// @brief Update debounce configuration dynamically.
    void setDebounceConfig(DebounceConfig cfg);

    /// @brief Add a watched directory root.
    /// @param[in] rootPath Directory path to watch.
    /// @param[out] outWatchId Assigned watch ID on WatchError::Ok.
    /// @return WatchError::Ok or failure code.
    [[nodiscard]] WatchError addRoot(std::string_view rootPath, std::uint64_t& outWatchId);

    /// @brief Remove a watched directory root by watchId.
    [[nodiscard]] WatchError removeRoot(std::uint64_t watchId);

    /// @brief Remove all watched roots.
    void clearRoots();

    /// @brief Check whether the background watcher thread is active.
    [[nodiscard]] bool isRunning() const noexcept { return running_.load(); }

private:
    void runLoop();
    [[nodiscard]] std::int64_t nowMs() const;

    IFileWatcher& watcher_;
    ClockFn clockFn_{};
    mutable std::mutex mutex_{};
    WatchDebouncer debouncer_{};
    OnBatchFn onBatch_{};
    std::atomic<bool> running_{false};
    std::atomic<bool> stopRequested_{false};
    std::thread worker_{};
};

} // namespace tfm::file
