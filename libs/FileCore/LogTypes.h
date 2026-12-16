/// @file LogTypes.h
/// @brief Core value types, enums, storage policies, and filters for the logging framework.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>

#include "FileTypes.h"

namespace tfm::log {

/// @enum LogLevel
/// @brief Severity levels ordered from most verbose to silent.
enum class LogLevel : std::uint8_t {
    Trace = 0U, ///< Fine-grained diagnostic tracing.
    Debug,      ///< Developer debugging events.
    Info,       ///< Normal operational milestones.
    Warn,       ///< Recoverable anomalies or degraded conditions.
    Error,      ///< Operation failures requiring attention.
    Fatal,      ///< Unrecoverable errors.
    Off         ///< Suppresses all log emission when set as threshold.
};

/// @enum LogCategory
/// @brief Subsystem classification tags for filtering and routing.
enum class LogCategory : std::uint8_t {
    General = 0U, ///< General application events.
    Scanner,      ///< Parallel filesystem scanning events.
    Storage,      ///< Physical disk and I/O policy events.
    Media,        ///< Media catalog, NFO, and probing events.
    Scraper,      ///< Metadata and artwork scraper events.
    Sync,         ///< Synchronization engine events.
    Renamer,      ///< Batch rename engine events.
    Ui            ///< Presentation and user-interaction events.
};

/// @enum OverflowPolicy
/// @brief Backpressure policy when the bounded MPSC ring buffer is full.
enum class OverflowPolicy : std::uint8_t {
    DropNewest = 0U,  ///< Drop incoming records without blocking producers.
    PreserveCritical  ///< Drop < Warn above 75% occupancy to protect Error/Fatal.
};

/// @enum LogExportFormat
/// @brief Output serialization format for LogExporter.
enum class LogExportFormat : std::uint8_t {
    PlainText = 0U, ///< Human-readable timestamped log lines.
    JsonLines,      ///< RFC 8259 JSON object per line (.jsonl).
    Csv             ///< RFC 4180 CSV with OWASP formula-injection guard.
};

/// @enum FlushUrgency
/// @brief Explicit flush priority passed to ILogSink::writeBatch().
enum class FlushUrgency : std::uint8_t {
    Normal = 0U, ///< Standard batched write respecting storage pacing.
    Immediate    ///< Bypass storage deferral (Error/Fatal or explicit flush).
};

/// @struct LogRecord
/// @brief Fixed-size, stack-allocatable log event with zero heap allocations.
/// @details Designed for CERT ERR55-CPP noexcept producer hot paths.
struct LogRecord final {
    static constexpr std::size_t kMaxDeviceTag{32U};
    static constexpr std::size_t kMaxMessage{256U};

    std::int64_t timestampMs{0};                                   ///< UTC epoch milliseconds.
    std::uint64_t sequenceId{0U};                                  ///< Monotonic engine sequence.
    std::uint32_t threadId{0U};                                    ///< Compact producer thread ID.
    LogLevel level{LogLevel::Info};                                ///< Record severity.
    LogCategory category{LogCategory::General};                    ///< Subsystem category.
    tfm::file::StorageKind storageKind{tfm::file::StorageKind::Unknown}; ///< Storage medium tag.
    std::uint8_t truncated{0U};                                    ///< 1 if tag or message truncated.
    char deviceTag[kMaxDeviceTag]{};                               ///< NUL-terminated device ID tag.
    char message[kMaxMessage]{};                                   ///< NUL-terminated UTF-8 message.

    /// @brief Copy a device tag into the fixed stack buffer (zero heap allocation).
    /// @param[in] tag Canonical device identifier view.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    void setDeviceTag(std::string_view tag) noexcept;

    /// @brief Copy a message into the fixed stack buffer (zero heap allocation).
    /// @param[in] text Message text view.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    void setMessage(std::string_view text) noexcept;

    /// @brief Return a non-owning view of the NUL-terminated device tag.
    /// @return ASCII/UTF-8 view of deviceTag.
    [[nodiscard]] std::string_view deviceTagView() const noexcept;

    /// @brief Return a non-owning view of the NUL-terminated message.
    /// @return UTF-8 view of message.
    [[nodiscard]] std::string_view messageView() const noexcept;
};

/// @struct StorageLogPolicy
/// @brief Storage-medium-aware batching and flush cadence parameters.
struct StorageLogPolicy final {
    std::size_t batchBytes{32U * 1024U};       ///< Flush once buffered bytes reach threshold.
    std::size_t activeScanBytes{64U * 1024U};  ///< Elevated threshold during same-device scan.
    std::uint32_t flushIntervalMs{500U};       ///< Periodic background flush interval (ms).
    std::uint32_t activeScanFlushMs{1500U};    ///< Deferred flush interval during same-device scan.

    /// @brief Derive the recommended write policy for a detected storage medium.
    /// @param[in] kind Destination storage kind.
    /// @return Tuned StorageLogPolicy for kind.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static StorageLogPolicy forStorage(tfm::file::StorageKind kind) noexcept;

    /// @brief Decide whether buffered bytes should flush to disk right now.
    /// @param[in] bufferedBytes Current pending byte count.
    /// @param[in] elapsedMs Milliseconds elapsed since last flush.
    /// @param[in] sameDeviceScanActive True when a scan is active on the log device.
    /// @param[in] urgency Normal pacing or Immediate bypass.
    /// @return True when a disk flush should execute.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] bool shouldFlush(std::size_t bufferedBytes,
                                   std::uint32_t elapsedMs,
                                   bool sameDeviceScanActive,
                                   FlushUrgency urgency) const noexcept;
};

/// @struct LogFilter
/// @brief Predicate used to filter circular RAM snapshots and log exports.
struct LogFilter final {
    LogLevel minLevel{LogLevel::Trace};            ///< Minimum severity to include.
    std::uint32_t categoryMask{0xFFFFFFFFU};       ///< Bitmask of allowed LogCategory values.
    std::uint8_t storageKindMask{0xFFU};           ///< Bitmask of allowed StorageKind values.
    std::string devicePrefix{};                    ///< Optional deviceTag prefix filter.
    std::int64_t fromTimestampMs{0};               ///< Inclusive lower timestamp bound (0 = none).
    std::int64_t toTimestampMs{0};                 ///< Inclusive upper timestamp bound (0 = none).

    /// @brief Test whether a LogRecord satisfies every filter condition.
    /// @param[in] rec Record to evaluate.
    /// @return True if rec matches all active filter constraints.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] bool matches(const LogRecord& rec) const noexcept;
};

/// @struct LogStats
/// @brief Snapshot of operational counters for a LogEngine instance.
struct LogStats final {
    std::uint64_t accepted{0U};    ///< Total records enqueued into the ring buffer.
    std::uint64_t dropped{0U};     ///< Total records dropped due to overflow policy.
    std::uint64_t overwritten{0U}; ///< Total records overwritten in MemoryRingSink.
    std::uint64_t flushed{0U};     ///< Total records dispatched to sinks.
    std::uint64_t ioErrors{0U};    ///< Total sink I/O errors encountered.
    std::uint64_t rotations{0U};   ///< Total file rotations performed.
};

/// @brief Compute the bitmask bit for a LogCategory enumerator.
/// @param[in] category Category enumerator.
/// @return Single-bit mask in uint32_t.
[[nodiscard]] constexpr std::uint32_t categoryBit(LogCategory category) noexcept {
    return static_cast<std::uint32_t>(1U) << static_cast<std::uint32_t>(category);
}

/// @brief Compute the bitmask bit for a StorageKind enumerator.
/// @param[in] kind StorageKind enumerator.
/// @return Single-bit mask in uint8_t.
[[nodiscard]] constexpr std::uint8_t storageKindBit(tfm::file::StorageKind kind) noexcept {
    return static_cast<std::uint8_t>(
        static_cast<std::uint32_t>(1U) << static_cast<std::uint32_t>(kind));
}

/// @brief Convert LogLevel to a static uppercase ASCII label.
/// @param[in] level Severity enumerator.
/// @return Non-owning ASCII label.
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] std::string_view logLevelName(LogLevel level) noexcept;

/// @brief Parse an ASCII log level token case-insensitively.
/// @param[in] text Input token (e.g. "info", "WARN", "error").
/// @param[out] outLevel Populated on success.
/// @return True if text matched a known LogLevel.
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] bool parseLogLevel(std::string_view text, LogLevel& outLevel) noexcept;

/// @brief Convert LogCategory to a static ASCII label.
/// @param[in] category Subsystem category enumerator.
/// @return Non-owning ASCII label.
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] std::string_view logCategoryName(LogCategory category) noexcept;

/// @brief Parse an ASCII category token case-insensitively.
/// @param[in] text Input token.
/// @param[out] outCategory Populated on success.
/// @return True if text matched a known LogCategory.
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] bool parseLogCategory(std::string_view text, LogCategory& outCategory) noexcept;

/// @brief Convert OverflowPolicy to a static ASCII slug.
/// @param[in] policy Policy enumerator.
/// @return Non-owning ASCII slug.
[[nodiscard]] std::string_view overflowPolicyName(OverflowPolicy policy) noexcept;

/// @brief Parse an ASCII overflow policy slug case-insensitively.
/// @param[in] text Input token ("drop_newest" or "preserve_critical").
/// @param[out] outPolicy Populated on success.
/// @return True if text matched a known OverflowPolicy.
[[nodiscard]] bool parseOverflowPolicy(std::string_view text,
                                       OverflowPolicy& outPolicy) noexcept;

/// @brief Format a UTC epoch millisecond timestamp as ISO-8601 into a stack buffer.
/// @param[in] timestampMs UTC epoch milliseconds (clamped at 0 if negative).
/// @param[out] outBuf Destination buffer (must hold at least 25 bytes).
/// @param[in] bufSize Size of outBuf in bytes.
/// @return Number of characters written excluding NUL terminator.
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] std::size_t formatUtcIso8601(std::int64_t timestampMs,
                                           char* outBuf,
                                           std::size_t bufSize) noexcept;

} // namespace tfm::log
