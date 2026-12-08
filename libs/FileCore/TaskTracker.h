/// @file TaskTracker.h
/// @brief Thread-safe background job tracker with per-job cancellation and aggregate progress.
#pragma once

#include <cstddef>
#include <cstdint>

#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "CancelToken.h"

namespace tfm::file {

/// @enum TaskState
/// @brief Lifecycle status of a tracked background job.
enum class TaskState : std::uint8_t {
    Queued = 0U,
    Running,
    Completed,
    Cancelled,
    Failed
};

/// @struct TaskInfo
/// @brief Immutable snapshot record for a single tracked background job.
struct TaskInfo final {
    std::uint64_t id{0U};
    std::string name{};
    std::string subtask{};
    std::uint64_t completed{0U};
    std::uint64_t total{0U};
    TaskState state{TaskState::Queued};
};

/// @struct TrackedHandle
/// @brief Pair of monotonic TaskId and cooperative CancelToken returned on job registration.
struct TrackedHandle final {
    std::uint64_t id{0U};
    CancelToken cancel{};
};

/// @class TaskTracker
/// @brief Thread-safe job registry inspired by tinyMediaManager's TmmTaskManager.
class TaskTracker final {
public:
    using ObserverFn = std::function<void()>;

    /// @brief Register an observer invoked (outside lock) on every task state/progress change.
    /// @param[in] observer Notification callback.
    void setObserver(ObserverFn observer);

    /// @brief Register a new Queued job and obtain its unique TaskId and CancelToken.
    /// @param[in] name Human-readable job title.
    /// @param[in] totalUnits Expected total work units (0 for indeterminate).
    /// @return TrackedHandle containing TaskId and CancelToken.
    [[nodiscard]] TrackedHandle createTask(std::string_view name, std::uint64_t totalUnits = 0U);

    /// @brief Transition a task from Queued to Running.
    /// @param[in] id Task identifier.
    void markRunning(std::uint64_t id);

    /// @brief Update progress counters and optional subtask label for a running task.
    /// @param[in] id Task identifier.
    /// @param[in] completed Completed work units.
    /// @param[in] total Total expected work units (0 for indeterminate).
    /// @param[in] subtask Current file/folder label.
    void updateProgress(std::uint64_t id,
                        std::uint64_t completed,
                        std::uint64_t total,
                        std::string_view subtask);

    /// @brief Mark a task finished (Completed, Cancelled, or Failed).
    /// @param[in] id Task identifier.
    /// @param[in] finalState Terminal TaskState.
    void markFinished(std::uint64_t id, TaskState finalState);

    /// @brief Request cooperative cancellation of a single job by ID.
    /// @param[in] id Task identifier.
    /// @return True if task was found and active.
    [[nodiscard]] bool cancelTask(std::uint64_t id);

    /// @brief Request cooperative cancellation of all Queued and Running jobs.
    void cancelAll();

    /// @brief Remove all terminal (Completed/Cancelled/Failed) jobs from the list.
    void pruneFinished();

    /// @brief Capture a thread-safe snapshot of all tracked tasks in creation order.
    /// @return Vector of TaskInfo snapshots.
    [[nodiscard]] std::vector<TaskInfo> snapshot() const;

    /// @brief Count currently Queued + Running jobs.
    /// @return Number of remaining active jobs.
    [[nodiscard]] std::size_t remainingCount() const;

    /// @brief Compute aggregate completion percentage across active jobs.
    /// @return [0, 100] when determinate, or -1 if active jobs are indeterminate.
    [[nodiscard]] int aggregatePercent() const;

private:
    struct Record final {
        TaskInfo info{};
        CancelSource cancelSource{};
    };

    void notifyObserver() const;

    mutable std::mutex mutex_{};
    std::vector<Record> records_{};
    ObserverFn observer_{};
    std::uint64_t nextId_{1U};
};

} // namespace tfm::file
