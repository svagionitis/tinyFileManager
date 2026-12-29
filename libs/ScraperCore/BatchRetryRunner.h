/// @file BatchRetryRunner.h
/// @brief Cooperative, rate-limit-aware retry scheduler for BatchRetryQueue (zero Qt).
#pragma once

#include <cstddef>
#include <cstdint>

#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

#include "BatchRetryQueue.h"
#include "CancelToken.h"
#include "ScraperTypes.h"

namespace tfm::file {
class IFileSystem;
} // namespace tfm::file

namespace tfm::scraper {

class RateLimiter;

/// @enum RetryDisposition
/// @brief Outcome classification returned by a caller-supplied retry handler.
enum class RetryDisposition : std::uint8_t {
    Succeeded = 0U, ///< Remove item from queue.
    RetryableFail,  ///< Keep item in queue with bumped attempt count and backoff.
    PermanentFail,  ///< Remove item immediately (unrecoverable error).
    Canceled        ///< Abort current tick without bumping attempt count.
};

/// @struct RetryOutcome
/// @brief Detailed result returned by a RetryHandlerFn invocation.
struct RetryOutcome final {
    RetryDisposition disposition{RetryDisposition::RetryableFail};
    ScraperError error{ScraperError::NetworkError};
    std::int64_t retryAfterMs{0}; ///< Optional server Retry-After override (0 = exponential backoff).
};

/// @struct RetryTickStats
/// @brief Summary metrics produced by one BatchRetryRunner::runOnce() pass.
struct RetryTickStats final {
    std::size_t attempted{0U};
    std::size_t succeeded{0U};
    std::size_t rescheduled{0U};
    std::size_t dropped{0U};
    std::size_t skippedRateLimit{0U};
    std::size_t pruned{0U};
    bool canceled{false};
    bool saved{false};
};

/// @struct RetryRunnerConfig
/// @brief Polling interval, batch size, and persistence options for BatchRetryRunner.
struct RetryRunnerConfig final {
    std::string queuePath{};
    std::uint32_t pollIntervalMs{30000U}; ///< Clamped to [100, 3600000] ms.
    std::size_t maxBatchPerTick{16U};     ///< Clamped to [1, 64].
    std::uint32_t maxAttempts{BatchRetryQueue::kDefaultMaxAttempts};
    bool autoSave{true};
};

/// @brief Callback invoked outside the internal mutex to retry one due item.
using RetryHandlerFn = std::function<RetryOutcome(const RetryItem& item,
                                                  const tfm::file::CancelToken& cancel)>;

/// @brief Optional clock returning UTC epoch milliseconds.
using RetryClockMsFn = std::function<std::int64_t()>;

/// @class BatchRetryRunner
/// @brief Thread-safe retry engine draining BatchRetryQueue with optional RAII background thread.
class BatchRetryRunner final {
public:
    /// @brief Construct a BatchRetryRunner bound to a filesystem seam and handler.
    BatchRetryRunner(tfm::file::IFileSystem& fs,
                     BatchRetryQueue& queue,
                     RetryHandlerFn handler,
                     RetryRunnerConfig config = {},
                     RateLimiter* limiter = nullptr,
                     RetryClockMsFn clockFn = {});

    /// @brief Destructor stopping and joining the background thread via RAII.
    ~BatchRetryRunner();

    BatchRetryRunner(const BatchRetryRunner&) = delete;
    BatchRetryRunner& operator=(const BatchRetryRunner&) = delete;

    /// @brief Execute one deterministic retry pass for items due at nowMs.
    [[nodiscard]] RetryTickStats runOnce(std::int64_t nowMs,
                                         const tfm::file::CancelToken& cancel);

    /// @brief Enqueue a failed item safely under the runner's mutex.
    bool enqueue(std::string_view itemKey,
                 ScraperMediaKind kind,
                 std::string_view providerId,
                 ScraperError err,
                 std::int64_t nowMs,
                 std::int64_t retryAfterMs = 0);

    /// @brief Start the background polling thread (returns false if already running).
    [[nodiscard]] bool start();

    /// @brief Stop and join the background polling thread immediately.
    void stop() noexcept;

    /// @brief Report whether the background polling thread is active.
    [[nodiscard]] bool isRunning() const noexcept;

    /// @brief Return current queued item count (thread-safe).
    [[nodiscard]] std::size_t queueSize() const;

private:
    void workerLoop();

    tfm::file::IFileSystem& fs_;
    BatchRetryQueue& queue_;
    RetryHandlerFn handler_{};
    RetryRunnerConfig config_{};
    RateLimiter* limiter_{nullptr};
    RetryClockMsFn clockFn_{};

    mutable std::mutex mutex_{};
    std::condition_variable cv_{};
    bool running_{false};
    bool stopRequested_{false};
    tfm::file::CancelSource cancelSource_{};
    std::thread worker_{};
};

} // namespace tfm::scraper
