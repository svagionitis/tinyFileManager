/// @file BoundedApiJobQueue.cpp
/// @brief Implementation of zero-Qt worker-backed BoundedApiJobQueue.
#include "BoundedApiJobQueue.h"

#include <cstddef>
#include <cstdint>

#include <mutex>
#include <string>
#include <string_view>
#include <utility>

#include "HttpApiRouter.h"

namespace tfm::media {

BoundedApiJobQueue::BoundedApiJobQueue(ApiJobQueueConfig cfg, ApiJobHandler handler)
    : cfg_{cfg}
    , handler_{std::move(handler)} {
    if (cfg_.maxPending == 0U) {
        cfg_.maxPending = 1U;
    }
    if (cfg_.maxHistory == 0U) {
        cfg_.maxHistory = 1U;
    }
}

BoundedApiJobQueue::~BoundedApiJobQueue() {
    stop();
}

void BoundedApiJobQueue::start() {
    std::lock_guard<std::mutex> lk{mu_};
    if (running_) {
        return;
    }
    stopRequested_ = false;
    running_ = true;
    worker_ = std::thread(&BoundedApiJobQueue::workerLoop, this);
}

void BoundedApiJobQueue::stop() noexcept {
    {
        std::lock_guard<std::mutex> lk{mu_};
        stopRequested_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
    std::lock_guard<std::mutex> lk{mu_};
    running_ = false;
}

ApiQueueResult BoundedApiJobQueue::enqueue(ApiJobKind kind, std::string_view jsonBody) {
    std::string id{};
    {
        std::lock_guard<std::mutex> lk{mu_};
        if (pending_.size() >= cfg_.maxPending) {
            return {false, {}, "Queue full"};
        }
        id = "job-" + std::to_string(++nextId_);
        pending_.push_back({id, kind, std::string{jsonBody}});
    }
    cv_.notify_one();
    return {true, id, "queued"};
}

namespace {

[[nodiscard]] std::string_view apiJobKindSlug(ApiJobKind kind) noexcept {
    switch (kind) {
        case ApiJobKind::Scan:
            return "scan";
        case ApiJobKind::Scrape:
            return "scrape";
        case ApiJobKind::Rename:
            return "rename";
        case ApiJobKind::Subs:
            return "subs";
        case ApiJobKind::Export:
            return "export";
        case ApiJobKind::PostProcess:
            return "postproc";
    }
    return "unknown";
}

} // namespace

std::string BoundedApiJobQueue::statusJson() const {
    std::lock_guard<std::mutex> lk{mu_};
    return "{\"queued\":" + std::to_string(pending_.size()) +
           ",\"running\":" + std::to_string(running_ ? 1U : 0U) +
           ",\"completed\":" + std::to_string(completedCount_) +
           ",\"failed\":" + std::to_string(failedCount_) +
           ",\"history\":" + std::to_string(history_.size()) + "}";
}

std::string BoundedApiJobQueue::jobStatusJson(std::string_view jobId) const {
    std::lock_guard<std::mutex> lk{mu_};
    for (const QueuedJob& j : pending_) {
        if (j.id == jobId) {
            return std::string{"{\"jobId\":\""} + j.id + "\",\"kind\":\"" +
                   std::string{apiJobKindSlug(j.kind)} + "\",\"state\":\"queued\"}";
        }
    }
    for (const HistoryEntry& h : history_) {
        if (h.id == jobId) {
            return std::string{"{\"jobId\":\""} + h.id + "\",\"kind\":\"" +
                   std::string{apiJobKindSlug(h.kind)} + "\",\"state\":\"" +
                   (h.ok ? "completed" : "failed") + "\"}";
        }
    }
    return {};
}

void BoundedApiJobQueue::workerLoop() {
    for (;;) {
        QueuedJob job{};
        {
            std::unique_lock<std::mutex> lk{mu_};
            cv_.wait(lk, [this]() { return stopRequested_ || !pending_.empty(); });
            if (pending_.empty()) {
                if (stopRequested_) {
                    break;
                }
                continue;
            }
            job = std::move(pending_.front());
            pending_.pop_front();
        }

        bool ok{true};
        if (handler_) {
            try {
                ok = handler_(job.kind, job.payload);
            } catch (...) {
                ok = false;
            }
        }

        {
            std::lock_guard<std::mutex> lk{mu_};
            if (ok) {
                ++completedCount_;
            } else {
                ++failedCount_;
            }
            if (history_.size() >= cfg_.maxHistory) {
                history_.pop_front();
            }
            history_.push_back({std::move(job.id), job.kind, ok});
        }
    }
}

} // namespace tfm::media
