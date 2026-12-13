/// @file BandwidthLimiter.h
/// @brief Deterministic token-bucket bandwidth pacer (zero-heap computeDelayMs fast path).
#pragma once

#include <cstddef>
#include <cstdint>

namespace tfm::file {

/// @class BandwidthLimiter
/// @brief Pure C++17 token-bucket pacer with injectable clock/sleep seams for offline testing.
class BandwidthLimiter final {
public:
    using ClockMsFn = std::int64_t (*)() noexcept;
    using SleepMsFn = void (*)(std::uint64_t) noexcept;

    /// @brief Construct a BandwidthLimiter with a bytes-per-second ceiling (0 = unlimited).
    /// @param[in] maxBytesPerSec Maximum transfer rate in bytes/second (0 disables throttling).
    explicit BandwidthLimiter(std::uint64_t maxBytesPerSec = 0U) noexcept;

    /// @brief Return configured maximum rate in bytes/second (0 = unlimited).
    [[nodiscard]] std::uint64_t maxBytesPerSec() const noexcept { return maxBytesPerSec_; }

    /// @brief Compute required sleep delay in milliseconds for transferBytes (zero-heap, noexcept).
    /// @param[in] transferBytes Number of bytes about to be (or just) transferred.
    /// @param[in] nowMs Monotonic clock timestamp in milliseconds.
    /// @return Delay in milliseconds to sleep (0 when within budget or unlimited).
    [[nodiscard]] std::uint64_t computeDelayMs(std::size_t transferBytes,
                                               std::int64_t nowMs) noexcept;

    /// @brief Pace transferBytes using injectable clock and sleep functions.
    /// @param[in] transferBytes Number of bytes transferred.
    /// @param[in] clockFn Optional monotonic ms clock (nullptr -> std::chrono::steady_clock).
    /// @param[in] sleepFn Optional sleep callback (nullptr -> std::this_thread::sleep_for).
    void throttle(std::size_t transferBytes,
                  ClockMsFn clockFn = nullptr,
                  SleepMsFn sleepFn = nullptr) noexcept;

private:
    std::uint64_t maxBytesPerSec_{0U};
    std::uint64_t availableBytes_{0U};
    std::int64_t lastRefillMs_{0};
    bool initialized_{false};
};

} // namespace tfm::file
