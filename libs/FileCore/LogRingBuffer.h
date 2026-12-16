/// @file LogRingBuffer.h
/// @brief Lock-free bounded MPSC ring buffer with zero-heap noexcept producer push.
#pragma once

#include <cstddef>
#include <cstdint>

#include <atomic>
#include <vector>

#include "LogTypes.h"

namespace tfm::log {

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // Intentional cache-line alignment padding via alignas(64).
#endif

/// @class LogRingBuffer
/// @brief Bounded power-of-two Multi-Producer Single-Consumer ring buffer for LogRecord.
/// @details Uses per-slot atomic sequence counters (Vyukov bounded queue) so producer
///          threads perform zero heap allocations and zero mutex locks on tryPush().
class LogRingBuffer final {
public:
    static constexpr std::size_t kMinCapacity{64U};
    static constexpr std::size_t kMaxCapacity{65536U};
    static constexpr std::size_t kDefaultCapacity{4096U};

    /// @brief Construct a bounded ring buffer rounded up to a power of two within [64, 65536].
    /// @param[in] requestedCapacity Desired slot count.
    explicit LogRingBuffer(std::size_t requestedCapacity = kDefaultCapacity);

    LogRingBuffer(const LogRingBuffer&) = delete;
    LogRingBuffer& operator=(const LogRingBuffer&) = delete;
    LogRingBuffer(LogRingBuffer&&) = delete;
    LogRingBuffer& operator=(LogRingBuffer&&) = delete;

    /// @brief Attempt to enqueue a LogRecord without blocking or allocating.
    /// @param[in] record Record to copy into the ring slot.
    /// @param[in] policy Overflow/backpressure policy to apply under load.
    /// @return True if enqueued; false if dropped due to capacity or policy.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] bool tryPush(const LogRecord& record, OverflowPolicy policy) noexcept;

    /// @brief Pop the oldest queued record (single consumer only).
    /// @param[out] outRecord Populated when returning true.
    /// @return True if a record was popped; false if empty.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] bool tryPop(LogRecord& outRecord) noexcept;

    /// @brief Return the fixed slot capacity of the ring buffer.
    /// @return Power-of-two slot capacity.
    [[nodiscard]] std::size_t capacity() const noexcept;

    /// @brief Return approximate number of queued records waiting for consumption.
    /// @return Approximate occupancy count.
    [[nodiscard]] std::size_t approxSize() const noexcept;

private:
    struct alignas(64) Slot final {
        std::atomic<std::uint64_t> sequence{0U};
        LogRecord record{};
    };

    [[nodiscard]] static std::size_t clampPowerOfTwo(std::size_t requested) noexcept;

    std::size_t capacity_{kDefaultCapacity};
    std::size_t mask_{kDefaultCapacity - 1U};
    std::vector<Slot> slots_{};
    alignas(64) std::atomic<std::uint64_t> enqueuePos_{0U};
    alignas(64) std::atomic<std::uint64_t> dequeuePos_{0U};
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

} // namespace tfm::log
