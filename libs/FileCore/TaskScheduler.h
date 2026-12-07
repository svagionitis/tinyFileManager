/// @file TaskScheduler.h
/// @brief Bounded worker-pool task scheduler with cooperative cancellation and RAII shutdown.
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

namespace tfm::file {

/// @enum SubmitStatus
/// @brief Result of attempting to enqueue a task into TaskScheduler.
enum class SubmitStatus : std::uint8_t {
    Accepted = 0U,  ///< Task queued for execution.
    QueueFull,      ///< Bounded pending queue is at capacity.
    ShuttingDown    ///< Scheduler is shutting down and rejects new tasks.
};

/// @struct TaskProgress
/// @brief Progress snapshot reported by long-running background tasks.
struct TaskProgress final {
    std::uint64_t completed{0U}; ///< Completed work units.
    std::uint64_t total{0U};     ///< Total expected work units (0 if indeterminate).
    std::string stage{};         ///< Human-readable current phase label.
};

/// @class TaskScheduler
/// @brief Bounded FIFO worker thread pool with deterministic RAII join shutdown.
class TaskScheduler final {
public:
    using TaskFn = std::function<void(const CancelToken&)>;

    /// @brief Construct and start worker threads.
    /// @param[in] workerCount Number of worker threads (clamped to >= 1).
    /// @param[in] maxPending Maximum queued tasks before QueueFull backpressure (clamped to >= 1).
    explicit TaskScheduler(std::size_t workerCount = 2U, std::size_t maxPending = 256U);

    /// @brief Signal shutdown and join all worker threads.
    ~TaskScheduler();

    TaskScheduler(const TaskScheduler&) = delete;
    TaskScheduler& operator=(const TaskScheduler&) = delete;
    TaskScheduler(TaskScheduler&&) = delete;
    TaskScheduler& operator=(TaskScheduler&&) = delete;

    /// @brief Submit a task for background execution.
    /// @param[in] task Callable invoked on a worker thread with the supplied CancelToken.
    /// @param[in] token Cooperative cancellation token passed to task.
    /// @return SubmitStatus::Accepted, QueueFull, or ShuttingDown.
    [[nodiscard]] SubmitStatus submit(TaskFn task, CancelToken token = CancelToken{});

    /// @brief Block until all queued and active tasks finish.
    void waitIdle();

    /// @brief Stop accepting new tasks, drain queued work, and join all worker threads.
    void shutdown();

    /// @brief Return the current number of pending queued tasks.
    /// @return Pending queue size.
    [[nodiscard]] std::size_t pendingCount() const;

private:
    struct QueuedTask final {
        TaskFn fn{};
        CancelToken token{};
    };

    void workerLoop();

    std::size_t maxPending_{256U};
    mutable std::mutex mutex_{};
    std::condition_variable cvWork_{};
    std::condition_variable cvIdle_{};
    std::deque<QueuedTask> queue_{};
    std::vector<std::thread> workers_{};
    std::size_t activeCount_{0U};
    bool stopping_{false};
};

} // namespace tfm::file
