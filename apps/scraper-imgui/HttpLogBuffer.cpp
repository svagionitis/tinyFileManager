/// @file HttpLogBuffer.cpp
/// @brief Implementation of redacted HTTP log formatting and bounded thread-safe buffer.
#include "HttpLogBuffer.h"

#include <cstddef>
#include <cstdint>

#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tfm::scraperui {

namespace {

constexpr std::size_t kMaxFieldLen{128U};

// Replace ASCII control characters so untrusted host/error text cannot inject log lines.
void appendClean(std::string& dst, std::string_view src, std::string_view fallback) {
    const std::string_view effective{src.empty() ? fallback : src};
    const std::size_t limit{(effective.size() < kMaxFieldLen) ? effective.size() : kMaxFieldLen};
    for (std::size_t i{0U}; i < limit; ++i) {
        const unsigned char ch{static_cast<unsigned char>(effective[i])};
        if ((ch < 0x20U) || (ch == 0x7FU)) {
            dst.push_back('?');
        } else {
            dst.push_back(static_cast<char>(ch));
        }
    }
    if (effective.size() > kMaxFieldLen) {
        dst.append("...");
    }
}

void appendScaled(std::string& out, std::size_t bytes, std::size_t unit, std::string_view suffix) {
    const std::size_t whole{bytes / unit};
    const std::size_t tenths{((bytes % unit) * 10U) / unit};
    out.append(std::to_string(whole));
    out.push_back('.');
    out.push_back(static_cast<char>('0' + tenths));
    out.push_back(' ');
    out.append(suffix);
}

} // namespace

std::string formatHttpLog(const tfm::scraper::HttpLogEvent& ev) {
    std::string out{};
    out.reserve(96U);
    appendClean(out, ev.method, "HTTP");
    out.push_back(' ');
    appendClean(out, ev.host, "unknown");
    out.append(" -> ");
    out.append(std::to_string(static_cast<std::uint32_t>(ev.statusCode)));
    out.append(" (");
    if (ev.statusCode == 0U) {
        appendClean(out, ev.error, "error");
        out.append(", ");
        out.append(std::to_string(ev.elapsedMs));
        out.append(" ms)");
        return out;
    }
    out.append(std::to_string(ev.elapsedMs));
    out.append(" ms, ");
    out.append(std::to_string(ev.bodyBytes));
    out.append(" B)");
    return out;
}

std::string formatByteSize(std::size_t bytes) {
    constexpr std::size_t kKiB{1024U};
    constexpr std::size_t kMiB{1024U * 1024U};
    if (bytes < kKiB) {
        return std::to_string(bytes) + " B";
    }
    std::string out{};
    out.reserve(24U);
    if (bytes < kMiB) {
        appendScaled(out, bytes, kKiB, "KiB");
        return out;
    }
    appendScaled(out, bytes, kMiB, "MiB");
    return out;
}

HttpLogBuffer::HttpLogBuffer(std::size_t capacity) noexcept
    : capacity_{(capacity == 0U) ? 1U : capacity} {}

void HttpLogBuffer::push(std::string line) {
    std::lock_guard<std::mutex> lock{mutex_};
    if (lines_.size() >= capacity_) {
        lines_.pop_front();
    }
    lines_.push_back(std::move(line));
}

void HttpLogBuffer::pushEvent(const tfm::scraper::HttpLogEvent& ev) {
    push(formatHttpLog(ev));
}

void HttpLogBuffer::drain(std::vector<std::string>& out) {
    out.clear();
    std::deque<std::string> local{};
    {
        std::lock_guard<std::mutex> lock{mutex_};
        local.swap(lines_);
    }
    out.reserve(local.size());
    for (std::string& line : local) {
        out.push_back(std::move(line));
    }
}

void HttpLogBuffer::clear() {
    std::lock_guard<std::mutex> lock{mutex_};
    lines_.clear();
}

std::size_t HttpLogBuffer::size() const {
    std::lock_guard<std::mutex> lock{mutex_};
    return lines_.size();
}

std::size_t HttpLogBuffer::capacity() const noexcept {
    return capacity_;
}

} // namespace tfm::scraperui
