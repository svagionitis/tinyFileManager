/// @file LogRingBuffer.cpp
/// @brief Implementation of lock-free bounded MPSC LogRingBuffer.
#include "LogRingBuffer.h"

#include <cstddef>
#include <cstdint>

#include <atomic>

namespace tfm::log {

std::size_t LogRingBuffer::clampPowerOfTwo(std::size_t requested) noexcept {
    if (requested <= kMinCapacity) {
        return kMinCapacity;
    }
    if (requested >= kMaxCapacity) {
        return kMaxCapacity;
    }
    std::size_t pow2{kMinCapacity};
    while (pow2 < requested && pow2 < kMaxCapacity) {
        pow2 <<= 1U;
    }
    return pow2;
}

LogRingBuffer::LogRingBuffer(std::size_t requestedCapacity)
    : capacity_{clampPowerOfTwo(requestedCapacity)},
      mask_{capacity_ - 1U},
      slots_(capacity_) {
    for (std::size_t i{0U}; i < capacity_; ++i) {
        slots_[i].sequence.store(static_cast<std::uint64_t>(i), std::memory_order_relaxed);
    }
}

bool LogRingBuffer::tryPush(const LogRecord& record, OverflowPolicy policy) noexcept {
    if (policy == OverflowPolicy::PreserveCritical &&
        static_cast<std::uint8_t>(record.level) < static_cast<std::uint8_t>(LogLevel::Warn)) {
        const std::size_t used{approxSize()};
        if ((used * 4U) >= (capacity_ * 3U)) {
            return false;
        }
    }

    std::uint64_t pos{enqueuePos_.load(std::memory_order_relaxed)};
    for (;;) {
        Slot& slot{slots_[static_cast<std::size_t>(pos & static_cast<std::uint64_t>(mask_))]};
        const std::uint64_t seq{slot.sequence.load(std::memory_order_acquire)};
        const std::int64_t diff{static_cast<std::int64_t>(seq) - static_cast<std::int64_t>(pos)};

        if (diff == 0) {
            if (enqueuePos_.compare_exchange_weak(pos, pos + 1U, std::memory_order_relaxed)) {
                slot.record = record;
                slot.sequence.store(pos + 1U, std::memory_order_release);
                return true;
            }
            continue;
        }

        if (diff < 0) {
            // Ring buffer is full; drop without blocking producers.
            return false;
        }

        pos = enqueuePos_.load(std::memory_order_relaxed);
    }
}

bool LogRingBuffer::tryPop(LogRecord& outRecord) noexcept {
    const std::uint64_t pos{dequeuePos_.load(std::memory_order_relaxed)};
    Slot& slot{slots_[static_cast<std::size_t>(pos & static_cast<std::uint64_t>(mask_))]};
    const std::uint64_t seq{slot.sequence.load(std::memory_order_acquire)};
    const std::int64_t diff{
        static_cast<std::int64_t>(seq) - static_cast<std::int64_t>(pos + 1U)};

    if (diff != 0) {
        return false;
    }

    outRecord = slot.record;
    slot.sequence.store(pos + static_cast<std::uint64_t>(capacity_), std::memory_order_release);
    dequeuePos_.store(pos + 1U, std::memory_order_relaxed);
    return true;
}

std::size_t LogRingBuffer::capacity() const noexcept {
    return capacity_;
}

std::size_t LogRingBuffer::approxSize() const noexcept {
    const std::uint64_t enq{enqueuePos_.load(std::memory_order_relaxed)};
    const std::uint64_t deq{dequeuePos_.load(std::memory_order_relaxed)};
    if (enq <= deq) {
        return 0U;
    }
    const std::uint64_t delta{enq - deq};
    const std::uint64_t cap{static_cast<std::uint64_t>(capacity_)};
    return static_cast<std::size_t>((delta < cap) ? delta : cap);
}

} // namespace tfm::log
