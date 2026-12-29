/// @file BatchRetryRunner.cpp
/// @brief Implementation of cooperative BatchRetryRunner scheduler.
#include "BatchRetryRunner.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <chrono>
#include <mutex>
#include <string_view>
#include <utility>
#include <vector>

#include "RateLimiter.h"

namespace tfm::scraper {

namespace {

std::int64_t defaultWallClockMs() {
    const auto now{std::chrono::system_clock::now().time_since_epoch()};
    return static_cast<std::int64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

[[nodiscard]] std::uint32_t clampPollMs(std::uint32_t ms) noexcept {
    constexpr std::uint32_t kMinMs{100U};
    constexpr std::uint32_t kMaxMs{3600000U};
    if (ms < kMinMs) {
        return kMinMs;
    }
    if (ms > kMaxMs) {
        return kMaxMs;
    }
    return ms;
}

[[nodiscard]] std::size_t clampBatchSize(std::size_t n) noexcept {
    constexpr std::size_t kMinBatch{1U};
    constexpr std::size_t kMaxBatch{64U};
    return std::clamp(n, kMinBatch, kMaxBatch);
}

} // namespace

BatchRetryRunner::BatchRetryRunner(tfm::file::IFileSystem& fs,
                                   BatchRetryQueue& queue,
                                   RetryHandlerFn handler,
                                   RetryRunnerConfig config,
                                   RateLimiter* limiter,
                                   RetryClockMsFn clockFn)
    : fs_{fs}
    , queue_{queue}
    , handler_{std::move(handler)}
    , config_{std::move(config)}
    , limiter_{limiter}
    , clockFn_{clockFn ? std::move(clockFn) : RetryClockMsFn{defaultWallClockMs}} {
    config_.pollIntervalMs = clampPollMs(config_.pollIntervalMs);
    config_.maxBatchPerTick = clampBatchSize(config_.maxBatchPerTick);
}

BatchRetryRunner::~BatchRetryRunner() {
    stop();
}

bool BatchRetryRunner::enqueue(std::string_view itemKey,
                               ScraperMediaKind kind,
                               std::string_view providerId,
                               ScraperError err,
                               std::int64_t nowMs,
                               std::int64_t retryAfterMs) {
    std::lock_guard<std::mutex> lock{mutex_};
    return queue_.enqueue(itemKey, kind, providerId, err, nowMs, retryAfterMs);
}

RetryTickStats BatchRetryRunner::runOnce(std::int64_t nowMs,
                                         const tfm::file::CancelToken& cancel) {
    RetryTickStats stats{};
    if (!handler_) {
        return stats;
    }

    std::vector<RetryItem> due{};
    {
        std::lock_guard<std::mutex> lock{mutex_};
        due = queue_.collectDue(nowMs, config_.maxBatchPerTick);
    }
    if (due.empty()) {
        return stats;
    }

    bool dirty{false};
    for (const RetryItem& item : due) {
        if (cancel.isCanceled()) {
            stats.canceled = true;
            break;
        }
        if ((limiter_ != nullptr) && !item.providerId.empty() &&
            !limiter_->tryAcquire(item.providerId)) {
            ++stats.skippedRateLimit;
            continue;
        }

        ++stats.attempted;
        RetryOutcome outcome{};
        try {
            outcome = handler_(item, cancel);
        } catch (...) {
            outcome.disposition = RetryDisposition::RetryableFail;
            outcome.error = ScraperError::NetworkError;
            outcome.retryAfterMs = 0;
        }

        if (outcome.disposition == RetryDisposition::Canceled) {
            stats.canceled = true;
            break;
        }

        std::lock_guard<std::mutex> lock{mutex_};
        if (outcome.disposition == RetryDisposition::Succeeded) {
            if (queue_.markSucceeded(item.itemKey)) {
                ++stats.succeeded;
                dirty = true;
            }
        } else if (outcome.disposition == RetryDisposition::PermanentFail) {
            if (queue_.markSucceeded(item.itemKey)) {
                ++stats.dropped;
                dirty = true;
            }
        } else {
            if (queue_.enqueue(item.itemKey,
                               item.mediaKind,
                               item.providerId,
                               outcome.error,
                               nowMs,
                               outcome.retryAfterMs)) {
                ++stats.rescheduled;
                dirty = true;
            }
        }
    }

    std::lock_guard<std::mutex> lock{mutex_};
    const std::size_t pruned{queue_.pruneExhausted(config_.maxAttempts)};
    stats.pruned = pruned;
    if (pruned > 0U) {
        dirty = true;
    }
    if (dirty && config_.autoSave && !config_.queuePath.empty()) {
        stats.saved = queue_.save(fs_, config_.queuePath);
    }
    return stats;
}

bool BatchRetryRunner::start() {
    std::lock_guard<std::mutex> lock{mutex_};
    if (running_) {
        return false;
    }
    stopRequested_ = false;
    cancelSource_ = tfm::file::CancelSource{};
    running_ = true;
    worker_ = std::thread([this]() { workerLoop(); });
    return true;
}

void BatchRetryRunner::stop() noexcept {
    {
        std::lock_guard<std::mutex> lock{mutex_};
        if (!running_) {
            return;
        }
        stopRequested_ = true;
        cancelSource_.cancel();
    }
    cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
    std::lock_guard<std::mutex> lock{mutex_};
    running_ = false;
}

bool BatchRetryRunner::isRunning() const noexcept {
    std::lock_guard<std::mutex> lock{mutex_};
    return running_;
}

std::size_t BatchRetryRunner::queueSize() const {
    std::lock_guard<std::mutex> lock{mutex_};
    return queue_.size();
}

void BatchRetryRunner::workerLoop() {
    for (;;) {
        const std::int64_t nowMs{clockFn_()};
        tfm::file::CancelToken token{};
        {
            std::lock_guard<std::mutex> lock{mutex_};
            if (stopRequested_) {
                break;
            }
            token = cancelSource_.token();
        }
        (void)runOnce(nowMs, token);

        std::unique_lock<std::mutex> lock{mutex_};
        (void)cv_.wait_for(lock,
                           std::chrono::milliseconds{config_.pollIntervalMs},
                           [this]() { return stopRequested_; });
        if (stopRequested_) {
            break;
        }
    }
}

} // namespace tfm::scraper
