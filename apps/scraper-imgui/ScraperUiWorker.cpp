/// @file ScraperUiWorker.cpp
/// @brief Implementation of ScraperUiWorker single-thread async task queue.
#include "ScraperUiWorker.h"

#include <cstdint>

#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace tfm::scraperui {

ScraperUiWorker::ScraperUiWorker() {
    worker_ = std::thread([this]() { runLoop(); });
}

ScraperUiWorker::~ScraperUiWorker() {
    stop();
}

std::uint64_t ScraperUiWorker::submit(UiTaskFn task) {
    if (!task) {
        return 0U;
    }
    std::uint64_t assignedId{0U};
    {
        std::lock_guard<std::mutex> lock{mutex_};
        if (stopRequested_ || (pending_.size() >= kMaxPendingTasks)) {
            return 0U;
        }
        assignedId = nextTaskId_++;
        pending_.push_back(PendingItem{assignedId, std::move(task)});
    }
    cv_.notify_one();
    return assignedId;
}

void ScraperUiWorker::cancelAll() noexcept {
    std::lock_guard<std::mutex> lock{mutex_};
    activeCancel_.cancel();
    for (const PendingItem& item : pending_) {
        WorkerTaskResult res{};
        res.taskId = item.taskId;
        res.canceled = true;
        res.summary = "Canceled";
        completed_.push_back(std::move(res));
    }
    pending_.clear();
}

void ScraperUiWorker::drainResults(std::vector<WorkerTaskResult>& outResults) {
    outResults.clear();
    std::lock_guard<std::mutex> lock{mutex_};
    outResults.swap(completed_);
}

void ScraperUiWorker::stop() noexcept {
    {
        std::lock_guard<std::mutex> lock{mutex_};
        if (stopRequested_) {
            return;
        }
        stopRequested_ = true;
        activeCancel_.cancel();
        pending_.clear();
    }
    cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

std::size_t ScraperUiWorker::pendingCount() const {
    std::lock_guard<std::mutex> lock{mutex_};
    return pending_.size();
}

void ScraperUiWorker::runLoop() {
    for (;;) {
        PendingItem item{};
        tfm::file::CancelToken token{};
        {
            std::unique_lock<std::mutex> lock{mutex_};
            cv_.wait(lock, [this]() { return stopRequested_ || !pending_.empty(); });
            if (stopRequested_) {
                break;
            }
            item = std::move(pending_.front());
            pending_.pop_front();
            activeCancel_ = tfm::file::CancelSource{};
            token = activeCancel_.token();
        }

        WorkerTaskResult res{};
        res.taskId = item.taskId;
        try {
            res = item.fn(item.taskId, token);
            res.taskId = item.taskId;
        } catch (...) {
            res.ok = false;
            res.canceled = token.isCanceled();
            res.summary = "Task exception";
        }

        std::lock_guard<std::mutex> lock{mutex_};
        completed_.push_back(std::move(res));
    }
}

} // namespace tfm::scraperui
