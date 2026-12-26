/// @file BoundedApiJobQueue.h
/// @brief Zero-Qt worker-backed FIFO IApiJobSink with bounded pending queue and history ring.
#pragma once

#include <cstddef>
#include <cstdint>

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

#include "HttpApiRouter.h"

namespace tfm::media {

/// @brief Callback executed on the worker thread for each dequeued API job.
/// @return True when job completed successfully; false on failure.
using ApiJobHandler = std::function<bool(ApiJobKind kind, std::string_view payload)>;

/// @struct ApiJobQueueConfig
/// @brief Capacity bounds for BoundedApiJobQueue.
struct ApiJobQueueConfig final {
    std::size_t maxPending{64U};  ///< Reject with 429 when pending queue reaches this cap.
    std::size_t maxHistory{128U}; ///< Ring cap for completed/failed job history entries.
};

/// @class BoundedApiJobQueue
/// @brief Thread-safe FIFO IApiJobSink drained by a single RAII background worker thread.
class BoundedApiJobQueue final : public IApiJobSink {
public:
    /// @brief Construct a stopped BoundedApiJobQueue with optional execution handler.
    explicit BoundedApiJobQueue(ApiJobQueueConfig cfg = {}, ApiJobHandler handler = {});

    /// @brief Stop the worker thread and join cleanly.
    ~BoundedApiJobQueue() override;

    BoundedApiJobQueue(const BoundedApiJobQueue&) = delete;
    BoundedApiJobQueue& operator=(const BoundedApiJobQueue&) = delete;
    BoundedApiJobQueue(BoundedApiJobQueue&&) = delete;
    BoundedApiJobQueue& operator=(BoundedApiJobQueue&&) = delete;

    /// @brief Start the background FIFO consumer thread (idempotent).
    void start();

    /// @brief Signal shutdown, wake the worker thread, and join (idempotent).
    void stop() noexcept;

    /// @copydoc IApiJobSink::enqueue
    [[nodiscard]] ApiQueueResult enqueue(ApiJobKind kind,
                                         std::string_view jsonBody) override;

    /// @copydoc IApiJobSink::statusJson
    [[nodiscard]] std::string statusJson() const override;

    /// @copydoc IApiJobSink::jobStatusJson
    [[nodiscard]] std::string jobStatusJson(std::string_view jobId) const override;

private:
    struct QueuedJob final {
        std::string id{};
        ApiJobKind kind{ApiJobKind::Scan};
        std::string payload{};
    };

    struct HistoryEntry final {
        std::string id{};
        ApiJobKind kind{ApiJobKind::Scan};
        bool ok{false};
    };

    void workerLoop();

    ApiJobQueueConfig cfg_{};
    ApiJobHandler handler_{};
    mutable std::mutex mu_{};
    std::condition_variable cv_{};
    std::deque<QueuedJob> pending_{};
    std::deque<HistoryEntry> history_{};
    std::uint64_t nextId_{0U};
    std::uint64_t completedCount_{0U};
    std::uint64_t failedCount_{0U};
    bool running_{false};
    bool stopRequested_{false};
    std::thread worker_{};
};

} // namespace tfm::media
