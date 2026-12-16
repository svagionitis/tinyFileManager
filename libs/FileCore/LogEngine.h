/// @file LogEngine.h
/// @brief Asynchronous multithreaded log dispatcher with scan-activity tracking and RAII shutdown.
#pragma once

#include <cstddef>
#include <cstdint>

#include <atomic>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "FileTypes.h"
#include "ILogSink.h"
#include "LogRingBuffer.h"
#include "LogTypes.h"

namespace tfm::log {

/// @struct LogEngineConfig
/// @brief Configuration parameters for LogEngine construction.
struct LogEngineConfig final {
    std::size_t ringCapacity{LogRingBuffer::kDefaultCapacity}; ///< MPSC ring buffer slot count.
    LogLevel minLevel{LogLevel::Info};                         ///< Global minimum severity.
    OverflowPolicy overflowPolicy{OverflowPolicy::PreserveCritical}; ///< Backpressure mode.
    std::uint32_t pollIntervalMs{50U};                         ///< Flusher wake cadence (ms).
    bool redactSecrets{true};                                  ///< Scrub secrets before sinks.
};

/// @class LogEngine
/// @brief Bounded async log engine with zero-heap noexcept producers and storage-aware sinks.
class LogEngine final : public IDeviceActivityQuery {
public:
    /// @brief Construct and start the background flusher thread.
    /// @param[in] config Engine capacity, level, overflow, and pacing settings.
    explicit LogEngine(const LogEngineConfig& config = LogEngineConfig{});

    /// @brief Drain pending records, flush all sinks, and join the flusher thread.
    ~LogEngine() override;

    LogEngine(const LogEngine&) = delete;
    LogEngine& operator=(const LogEngine&) = delete;
    LogEngine(LogEngine&&) = delete;
    LogEngine& operator=(LogEngine&&) = delete;

    /// @brief Attach an output sink (thread-safe).
    /// @param[in] sink Shared pointer to sink (ignored if nullptr).
    void addSink(std::shared_ptr<ILogSink> sink);

    /// @brief Remove all attached sinks (thread-safe).
    void clearSinks();

    /// @brief Update the global minimum log severity atomically.
    /// @param[in] level New threshold level.
    void setMinLevel(LogLevel level) noexcept;

    /// @brief Query the current global minimum log severity.
    /// @return Active threshold level.
    [[nodiscard]] LogLevel minLevel() const noexcept;

    /// @brief Enqueue a log event without heap allocation or blocking on disk I/O.
    /// @param[in] level Event severity.
    /// @param[in] category Subsystem category.
    /// @param[in] message UTF-8 message view (truncated if > 255 bytes).
    /// @param[in] storageKind Associated storage medium kind.
    /// @param[in] deviceTag Associated canonical device root tag.
    /// @return True if enqueued; false if filtered out, shutting down, or dropped on overflow.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] bool log(LogLevel level,
                           LogCategory category,
                           std::string_view message,
                           tfm::file::StorageKind storageKind = tfm::file::StorageKind::Unknown,
                           std::string_view deviceTag = {}) noexcept;

    /// @brief Enqueue a log event tagged with a resolved DeviceRootInfo.
    /// @param[in] level Event severity.
    /// @param[in] category Subsystem category.
    /// @param[in] device Resolved physical device or network share root.
    /// @param[in] message UTF-8 message view.
    /// @return True if enqueued; false otherwise.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] bool logDevice(LogLevel level,
                                 LogCategory category,
                                 const tfm::file::DeviceRootInfo& device,
                                 std::string_view message) noexcept;

    /// @brief Block until all currently queued records are drained and every sink is flushed.
    void flush();

    /// @brief Stop accepting new records, drain remaining events, flush sinks, and join worker.
    void shutdown();

    /// @brief Return a snapshot of operational counters across the engine and attached sinks.
    /// @return Populated LogStats struct.
    [[nodiscard]] LogStats stats() const;

    /// @brief Mark a scan as active on deviceId (ref-counted for nested/parallel scans).
    /// @param[in] deviceId Canonical device identifier.
    void beginDeviceScan(std::string_view deviceId);

    /// @brief Release one active scan reference on deviceId and notify flusher when idle.
    /// @param[in] deviceId Canonical device identifier.
    void endDeviceScan(std::string_view deviceId);

    /// @copydoc IDeviceActivityQuery::isDeviceScanning
    [[nodiscard]] bool isDeviceScanning(std::string_view deviceId) const noexcept override;

private:
    void flusherLoop();
    void drainBatch(std::vector<LogRecord>& batch, bool forceImmediate);

    LogEngineConfig config_{};
    LogRingBuffer ring_;
    std::atomic<std::uint8_t> minLevel_{static_cast<std::uint8_t>(LogLevel::Info)};
    std::atomic<bool> stopping_{false};
    std::atomic<std::uint64_t> nextSeq_{1U};
    std::atomic<std::uint64_t> accepted_{0U};
    std::atomic<std::uint64_t> dropped_{0U};
    std::atomic<std::uint64_t> flushed_{0U};

    mutable std::mutex sinkMutex_{};
    std::vector<std::shared_ptr<ILogSink>> sinks_{};

    mutable std::mutex scanMutex_{};
    std::map<std::string, std::uint32_t, std::less<>> activeScans_{};

    mutable std::mutex wakeMutex_{};
    std::condition_variable wakeCv_{};
    std::condition_variable flushDoneCv_{};
    std::uint64_t flushRequestGen_{0U};
    std::uint64_t flushCompletedGen_{0U};
    bool shutdownRequested_{false};

    std::thread flusher_{};
};

/// @class ScanActivityGuard
/// @brief RAII scope notifying LogEngine when a physical device scan begins and ends.
class ScanActivityGuard final {
public:
    /// @brief Register an active scan on deviceId if engine is non-null.
    /// @param[in] engine Optional LogEngine pointer (nullptr is a no-op).
    /// @param[in] deviceId Canonical device root identifier.
    ScanActivityGuard(LogEngine* engine, std::string_view deviceId);

    /// @brief Release the active scan registration.
    ~ScanActivityGuard();

    ScanActivityGuard(const ScanActivityGuard&) = delete;
    ScanActivityGuard& operator=(const ScanActivityGuard&) = delete;

    /// @brief Move constructor transferring active scan ownership.
    /// @param[in,out] other Source guard to move from.
    ScanActivityGuard(ScanActivityGuard&& other) noexcept;

    /// @brief Move assignment transferring active scan ownership.
    /// @param[in,out] other Source guard to move from.
    /// @return Reference to this guard.
    ScanActivityGuard& operator=(ScanActivityGuard&& other) noexcept;

private:
    LogEngine* engine_{nullptr};
    std::string deviceId_{};
};

} // namespace tfm::log
