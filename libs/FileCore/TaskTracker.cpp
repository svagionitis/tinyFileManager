/// @file TaskTracker.cpp
/// @brief Implementation of thread-safe FileCore::TaskTracker.
#include "TaskTracker.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tfm::file {

namespace {

[[nodiscard]] bool isActiveState(TaskState st) noexcept {
    return (st == TaskState::Queued) || (st == TaskState::Running);
}

} // namespace

void TaskTracker::setObserver(ObserverFn observer) {
    std::lock_guard<std::mutex> lock{mutex_};
    observer_ = std::move(observer);
}

void TaskTracker::notifyObserver() const {
    ObserverFn cb{};
    {
        std::lock_guard<std::mutex> lock{mutex_};
        cb = observer_;
    }
    if (cb) {
        cb();
    }
}

TrackedHandle TaskTracker::createTask(std::string_view name, std::uint64_t totalUnits) {
    TrackedHandle handle{};
    {
        std::lock_guard<std::mutex> lock{mutex_};
        handle.id = nextId_;
        ++nextId_;

        Record rec{};
        rec.info.id = handle.id;
        rec.info.name = std::string{name};
        rec.info.total = totalUnits;
        rec.info.state = TaskState::Queued;
        handle.cancel = rec.cancelSource.token();
        records_.push_back(std::move(rec));
    }
    notifyObserver();
    return handle;
}

void TaskTracker::markRunning(std::uint64_t id) {
    bool changed{false};
    {
        std::lock_guard<std::mutex> lock{mutex_};
        for (Record& rec : records_) {
            if ((rec.info.id == id) && (rec.info.state == TaskState::Queued)) {
                rec.info.state = TaskState::Running;
                changed = true;
                break;
            }
        }
    }
    if (changed) {
        notifyObserver();
    }
}

void TaskTracker::updateProgress(std::uint64_t id,
                                 std::uint64_t completed,
                                 std::uint64_t total,
                                 std::string_view subtask) {
    bool changed{false};
    {
        std::lock_guard<std::mutex> lock{mutex_};
        for (Record& rec : records_) {
            if (rec.info.id == id) {
                rec.info.completed = completed;
                rec.info.total = total;
                rec.info.subtask = std::string{subtask};
                if (rec.info.state == TaskState::Queued) {
                    rec.info.state = TaskState::Running;
                }
                changed = true;
                break;
            }
        }
    }
    if (changed) {
        notifyObserver();
    }
}

void TaskTracker::markFinished(std::uint64_t id, TaskState finalState) {
    bool changed{false};
    {
        std::lock_guard<std::mutex> lock{mutex_};
        for (Record& rec : records_) {
            if (rec.info.id == id) {
                rec.info.state = finalState;
                if ((finalState == TaskState::Completed) && (rec.info.total > 0U)) {
                    rec.info.completed = rec.info.total;
                }
                changed = true;
                break;
            }
        }
    }
    if (changed) {
        notifyObserver();
    }
}

bool TaskTracker::cancelTask(std::uint64_t id) {
    bool cancelled{false};
    {
        std::lock_guard<std::mutex> lock{mutex_};
        for (Record& rec : records_) {
            if ((rec.info.id == id) && isActiveState(rec.info.state)) {
                rec.cancelSource.cancel();
                if (rec.info.state == TaskState::Queued) {
                    rec.info.state = TaskState::Cancelled;
                }
                cancelled = true;
                break;
            }
        }
    }
    if (cancelled) {
        notifyObserver();
    }
    return cancelled;
}

void TaskTracker::cancelAll() {
    bool any{false};
    {
        std::lock_guard<std::mutex> lock{mutex_};
        for (Record& rec : records_) {
            if (isActiveState(rec.info.state)) {
                rec.cancelSource.cancel();
                if (rec.info.state == TaskState::Queued) {
                    rec.info.state = TaskState::Cancelled;
                }
                any = true;
            }
        }
    }
    if (any) {
        notifyObserver();
    }
}

void TaskTracker::pruneFinished() {
    bool removed{false};
    {
        std::lock_guard<std::mutex> lock{mutex_};
        const auto oldSize{records_.size()};
        records_.erase(
            std::remove_if(records_.begin(), records_.end(), [](const Record& r) {
                return !isActiveState(r.info.state);
            }),
            records_.end());
        removed = (records_.size() != oldSize);
    }
    if (removed) {
        notifyObserver();
    }
}

std::vector<TaskInfo> TaskTracker::snapshot() const {
    std::lock_guard<std::mutex> lock{mutex_};
    std::vector<TaskInfo> out{};
    out.reserve(records_.size());
    for (const Record& rec : records_) {
        out.push_back(rec.info);
    }
    return out;
}

std::size_t TaskTracker::remainingCount() const {
    std::lock_guard<std::mutex> lock{mutex_};
    std::size_t count{0U};
    for (const Record& rec : records_) {
        if (isActiveState(rec.info.state)) {
            ++count;
        }
    }
    return count;
}

int TaskTracker::aggregatePercent() const {
    std::lock_guard<std::mutex> lock{mutex_};
    std::uint64_t sumDone{0U};
    std::uint64_t sumTotal{0U};
    std::size_t active{0U};
    for (const Record& rec : records_) {
        if (!isActiveState(rec.info.state)) {
            continue;
        }
        ++active;
        if (rec.info.total > 0U) {
            sumDone += std::min<std::uint64_t>(rec.info.completed, rec.info.total);
            sumTotal += rec.info.total;
        }
    }
    if (active == 0U) {
        return 100;
    }
    if (sumTotal == 0U) {
        return -1;
    }
    return static_cast<int>((sumDone * 100ULL) / sumTotal);
}

} // namespace tfm::file
