/// @file ScraperUiWorker.h
/// @brief Single bounded RAII background worker thread for ScraperUiCore (zero Qt/ImGui).
#pragma once

#include <cstddef>
#include <cstdint>

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "CancelToken.h"
#include "ScraperUiTypes.h"

namespace tfm::scraperui {

/// @brief Task callable executed on the background worker thread.
using UiTaskFn = std::function<WorkerTaskResult(std::uint64_t taskId,
                                                const tfm::file::CancelToken& cancel)>;

/// @class ScraperUiWorker
/// @brief Non-blocking single-thread task runner with cooperative cancel and result drain.
class ScraperUiWorker final {
public:
    static constexpr std::size_t kMaxPendingTasks{64U};

    /// @brief Construct and launch the worker thread.
    ScraperUiWorker();

    /// @brief Destructor cancelling active tasks and joining the thread via RAII.
    ~ScraperUiWorker();

    ScraperUiWorker(const ScraperUiWorker&) = delete;
    ScraperUiWorker& operator=(const ScraperUiWorker&) = delete;

    /// @brief Enqueue a task (returns 0 if stopped or queue is full).
    [[nodiscard]] std::uint64_t submit(UiTaskFn task);

    /// @brief Cooperatively cancel currently running and queued tasks.
    void cancelAll() noexcept;

    /// @brief Drain completed results into outResults (called once per UI frame).
    void drainResults(std::vector<WorkerTaskResult>& outResults);

    /// @brief Stop and join the worker thread immediately.
    void stop() noexcept;

    /// @brief Return number of queued tasks waiting to start.
    [[nodiscard]] std::size_t pendingCount() const;

private:
    struct PendingItem final {
        std::uint64_t taskId{0U};
        UiTaskFn fn{};
    };

    void runLoop();

    mutable std::mutex mutex_{};
    std::condition_variable cv_{};
    bool stopRequested_{false};
    std::uint64_t nextTaskId_{1U};
    tfm::file::CancelSource activeCancel_{};
    std::deque<PendingItem> pending_{};
    std::vector<WorkerTaskResult> completed_{};
    std::thread worker_{};
};

} // namespace tfm::scraperui
