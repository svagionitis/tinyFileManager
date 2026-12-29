/// @file HttpLogBuffer.h
/// @brief Thread-safe bounded ring buffer and redacted formatters for HTTP logs (zero Qt/ImGui).
#pragma once

#include <cstddef>
#include <cstdint>

#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "HttpClientConfig.h"
#include "ScraperUiTypes.h"

namespace tfm::scraperui {

/// @brief Format a redacted HTTP diagnostic event into a single ASCII-safe log line.
/// @param[in] ev Redacted event emitted by IHttpClient (method, host, status, latency, bytes).
/// @return Human-readable single-line log string (never contains paths, queries, or secrets).
[[nodiscard]] std::string formatHttpLog(const tfm::scraper::HttpLogEvent& ev);

/// @brief Format a byte count into a locale-independent human-readable size string.
/// @param[in] bytes Byte count to format.
/// @return String using integer/fixed-point units ("B", "KiB", or "MiB").
[[nodiscard]] std::string formatByteSize(std::size_t bytes);

/// @class HttpLogBuffer
/// @brief Thread-safe bounded FIFO buffer drained once per frame on the UI thread.
class HttpLogBuffer final {
public:
    /// @brief Construct a log buffer with maximum retained line count (clamped >= 1).
    explicit HttpLogBuffer(std::size_t capacity = kMaxUiLogLines) noexcept;

    /// @brief Push a pre-formatted line, dropping the oldest line when at capacity.
    void push(std::string line);

    /// @brief Format and push a redacted HttpLogEvent.
    void pushEvent(const tfm::scraper::HttpLogEvent& ev);

    /// @brief Move all pending lines into out and clear the internal queue.
    void drain(std::vector<std::string>& out);

    /// @brief Remove all queued lines.
    void clear();

    /// @brief Return current number of queued lines.
    [[nodiscard]] std::size_t size() const;

    /// @brief Return configured maximum retained line count.
    [[nodiscard]] std::size_t capacity() const noexcept;

private:
    std::size_t capacity_{kMaxUiLogLines};
    mutable std::mutex mutex_{};
    std::deque<std::string> lines_{};
};

} // namespace tfm::scraperui
