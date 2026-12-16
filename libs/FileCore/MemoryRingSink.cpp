/// @file MemoryRingSink.cpp
/// @brief Implementation of fixed-capacity circular MemoryRingSink.
#include "MemoryRingSink.h"

#include <cstddef>
#include <cstdint>

#include <atomic>
#include <mutex>
#include <vector>

namespace tfm::log {

namespace {

std::size_t clampCap(std::size_t requested) noexcept {
    if (requested < MemoryRingSink::kMinCapacity) {
        return MemoryRingSink::kMinCapacity;
    }
    if (requested > MemoryRingSink::kMaxCapacity) {
        return MemoryRingSink::kMaxCapacity;
    }
    return requested;
}

} // namespace

MemoryRingSink::MemoryRingSink(std::size_t capacity, LogLevel minLevel)
    : capacity_{clampCap(capacity)},
      minLevel_{minLevel},
      ring_(capacity_) {}

LogLevel MemoryRingSink::minLevel() const noexcept {
    return minLevel_;
}

void MemoryRingSink::writeBatch(const LogRecord* records,
                                std::size_t count,
                                FlushUrgency urgency,
                                const IDeviceActivityQuery* activity) {
    (void)urgency;
    (void)activity;
    if (records == nullptr || count == 0U) {
        return;
    }

    std::uint64_t localOverwritten{0U};
    {
        std::lock_guard<std::mutex> lock{mutex_};
        for (std::size_t i{0U}; i < count; ++i) {
            const LogRecord& rec{records[i]};
            if (static_cast<std::uint8_t>(rec.level) < static_cast<std::uint8_t>(minLevel_)) {
                continue;
            }
            if (count_ < capacity_) {
                const std::size_t writeIdx{(head_ + count_) % capacity_};
                ring_[writeIdx] = rec;
                ++count_;
            } else {
                ring_[head_] = rec;
                head_ = (head_ + 1U) % capacity_;
                ++localOverwritten;
            }
        }
    }

    if (localOverwritten > 0U) {
        overwritten_.fetch_add(localOverwritten, std::memory_order_relaxed);
    }
}

void MemoryRingSink::flush(const IDeviceActivityQuery* activity) {
    (void)activity;
}

std::uint64_t MemoryRingSink::overwrittenCount() const noexcept {
    return overwritten_.load(std::memory_order_relaxed);
}

std::vector<LogRecord> MemoryRingSink::snapshot(const LogFilter& filter) const {
    std::vector<LogRecord> out{};
    std::lock_guard<std::mutex> lock{mutex_};
    out.reserve(count_);
    for (std::size_t i{0U}; i < count_; ++i) {
        const LogRecord& rec{ring_[(head_ + i) % capacity_]};
        if (filter.matches(rec)) {
            out.push_back(rec);
        }
    }
    return out;
}

std::size_t MemoryRingSink::size() const noexcept {
    std::lock_guard<std::mutex> lock{mutex_};
    return count_;
}

std::size_t MemoryRingSink::capacity() const noexcept {
    return capacity_;
}

void MemoryRingSink::clear() {
    std::lock_guard<std::mutex> lock{mutex_};
    head_ = 0U;
    count_ = 0U;
}

} // namespace tfm::log
