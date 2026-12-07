/// @file TaskScheduler.cpp
/// @brief Implementation of bounded worker-pool TaskScheduler.
#include "TaskScheduler.h"

#include <cstddef>

#include <mutex>
#include <thread>
#include <utility>

#include "CancelToken.h"

namespace tfm::file {

TaskScheduler::TaskScheduler(std::size_t workerCount, std::size_t maxPending)
    : maxPending_{(maxPending == 0U) ? 1U : maxPending} {
    const std::size_t count{(workerCount == 0U) ? 1U : workerCount};
    workers_.reserve(count);
    for (std::size_t idx{0U}; idx < count; ++idx) {
        workers_.emplace_back(&TaskScheduler::workerLoop, this);
    }
}

TaskScheduler::~TaskScheduler() {
    shutdown();
}

SubmitStatus TaskScheduler::submit(TaskFn task, CancelToken token) {
    if (!task) {
        return SubmitStatus::Accepted;
    }

    {
        std::lock_guard<std::mutex> lock{mutex_};
        if (stopping_) {
            return SubmitStatus::ShuttingDown;
        }
        if (queue_.size() >= maxPending_) {
            return SubmitStatus::QueueFull;
        }
        QueuedTask item{};
        item.fn = std::move(task);
        item.token = std::move(token);
        queue_.push_back(std::move(item));
    }

    cvWork_.notify_one();
    return SubmitStatus::Accepted;
}

void TaskScheduler::waitIdle() {
    std::unique_lock<std::mutex> lock{mutex_};
    cvIdle_.wait(lock, [this]() {
        return queue_.empty() && (activeCount_ == 0U);
    });
}

void TaskScheduler::shutdown() {
    {
        std::lock_guard<std::mutex> lock{mutex_};
        if (stopping_) {
            return;
        }
        stopping_ = true;
    }

    cvWork_.notify_all();
    for (std::thread& worker : workers_) {
        if (worker.joinable()) {
            worker.join();
        }
    }
    workers_.clear();
}

std::size_t TaskScheduler::pendingCount() const {
    std::lock_guard<std::mutex> lock{mutex_};
    return queue_.size();
}

void TaskScheduler::workerLoop() {
    for (;;) {
        QueuedTask item{};
        {
            std::unique_lock<std::mutex> lock{mutex_};
            cvWork_.wait(lock, [this]() {
                return stopping_ || !queue_.empty();
            });
            if (stopping_ && queue_.empty()) {
                return;
            }
            item = std::move(queue_.front());
            queue_.pop_front();
            ++activeCount_;
        }

        if (item.fn && !item.token.isCanceled()) {
            item.fn(item.token);
        }

        {
            std::lock_guard<std::mutex> lock{mutex_};
            --activeCount_;
            if (queue_.empty() && activeCount_ == 0U) {
                cvIdle_.notify_all();
            }
        }
    }
}

} // namespace tfm::file
