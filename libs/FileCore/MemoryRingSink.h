/// @file MemoryRingSink.h
/// @brief Fixed-capacity circular in-memory log sink with filtered snapshot queries.
#pragma once

#include <cstddef>
#include <cstdint>

#include <atomic>
#include <mutex>
#include <vector>

#include "ILogSink.h"
#include "LogTypes.h"

namespace tfm::log {

/// @class MemoryRingSink
/// @brief Thread-safe circular RAM sink retaining the most recent N LogRecords.
/// @details Overwrites the oldest slot on wrap-around so memory usage stays strictly
///          bounded while enabling live UI inspection and on-demand LogExporter snapshots.
class MemoryRingSink final : public ILogSink {
public:
    static constexpr std::size_t kMinCapacity{16U};
    static constexpr std::size_t kMaxCapacity{65536U};
    static constexpr std::size_t kDefaultCapacity{4096U};

    /// @brief Construct a circular RAM sink with clamped capacity in [16, 65536].
    /// @param[in] capacity Maximum number of recent records retained in memory.
    /// @param[in] minLevel Minimum severity stored in memory.
    explicit MemoryRingSink(std::size_t capacity = kDefaultCapacity,
                            LogLevel minLevel = LogLevel::Trace);

    /// @copydoc ILogSink::minLevel
    [[nodiscard]] LogLevel minLevel() const noexcept override;

    /// @copydoc ILogSink::writeBatch
    void writeBatch(const LogRecord* records,
                    std::size_t count,
                    FlushUrgency urgency,
                    const IDeviceActivityQuery* activity) override;

    /// @copydoc ILogSink::flush
    void flush(const IDeviceActivityQuery* activity) override;

    /// @copydoc ILogSink::overwrittenCount
    [[nodiscard]] std::uint64_t overwrittenCount() const noexcept override;

    /// @brief Copy retained records matching filter in chronological order (oldest -> newest).
    /// @param[in] filter Predicate selecting records to include.
    /// @return Chronologically ordered matching records.
    [[nodiscard]] std::vector<LogRecord> snapshot(const LogFilter& filter = LogFilter{}) const;

    /// @brief Return the current number of retained records (<= capacity()).
    /// @return Retained record count.
    [[nodiscard]] std::size_t size() const noexcept;

    /// @brief Return the fixed maximum slot capacity.
    /// @return Slot capacity.
    [[nodiscard]] std::size_t capacity() const noexcept;

    /// @brief Clear all retained records from the circular buffer.
    void clear();

private:
    std::size_t capacity_{kDefaultCapacity};
    LogLevel minLevel_{LogLevel::Trace};
    mutable std::mutex mutex_{};
    std::vector<LogRecord> ring_{};
    std::size_t head_{0U};
    std::size_t count_{0U};
    std::atomic<std::uint64_t> overwritten_{0U};
};

} // namespace tfm::log
