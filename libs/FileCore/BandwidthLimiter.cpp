/// @file BandwidthLimiter.cpp
/// @brief Implementation of deterministic token-bucket BandwidthLimiter.
#include "BandwidthLimiter.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <thread>

namespace tfm::file {

namespace {

std::int64_t steadyClockMs() noexcept {
    const auto now{std::chrono::steady_clock::now().time_since_epoch()};
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

void defaultSleepMs(std::uint64_t ms) noexcept {
    if (ms == 0U) {
        return;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds{ms});
}

} // namespace

BandwidthLimiter::BandwidthLimiter(std::uint64_t maxBytesPerSec) noexcept
    : maxBytesPerSec_{maxBytesPerSec}, availableBytes_{maxBytesPerSec} {}

std::uint64_t BandwidthLimiter::computeDelayMs(std::size_t transferBytes,
                                               std::int64_t nowMs) noexcept {
    if (maxBytesPerSec_ == 0U || transferBytes == 0U) {
        return 0U;
    }
    if (!initialized_) {
        lastRefillMs_ = nowMs;
        availableBytes_ = maxBytesPerSec_;
        initialized_ = true;
    } else if (nowMs > lastRefillMs_) {
        const std::uint64_t elapsedMs{static_cast<std::uint64_t>(nowMs - lastRefillMs_)};
        constexpr std::uint64_t kMaxU64{std::numeric_limits<std::uint64_t>::max()};
        const std::uint64_t refill{
            (elapsedMs > (kMaxU64 / maxBytesPerSec_))
                ? maxBytesPerSec_
                : ((elapsedMs * maxBytesPerSec_) / 1000ULL)};
        if (refill > 0U) {
            const std::uint64_t sum{
                (availableBytes_ > (maxBytesPerSec_ - refill))
                    ? maxBytesPerSec_
                    : (availableBytes_ + refill)};
            availableBytes_ = sum;
            lastRefillMs_ = nowMs;
        }
    }

    const std::uint64_t need{static_cast<std::uint64_t>(transferBytes)};
    if (availableBytes_ >= need) {
        availableBytes_ -= need;
        return 0U;
    }

    const std::uint64_t deficit{need - availableBytes_};
    availableBytes_ = 0U;
    lastRefillMs_ = nowMs;

    constexpr std::uint64_t kMaxU64{std::numeric_limits<std::uint64_t>::max()};
    if (deficit > (kMaxU64 / 1000ULL)) {
        return 60000U;
    }
    const std::uint64_t delayMs{((deficit * 1000ULL) + maxBytesPerSec_ - 1ULL) / maxBytesPerSec_};
    return (delayMs == 0U) ? 1U : delayMs;
}

void BandwidthLimiter::throttle(std::size_t transferBytes,
                                ClockMsFn clockFn,
                                SleepMsFn sleepFn) noexcept {
    if (maxBytesPerSec_ == 0U || transferBytes == 0U) {
        return;
    }
    const ClockMsFn clk{(clockFn != nullptr) ? clockFn : &steadyClockMs};
    const SleepMsFn slp{(sleepFn != nullptr) ? sleepFn : &defaultSleepMs};
    const std::uint64_t delay{computeDelayMs(transferBytes, clk())};
    if (delay > 0U) {
        slp(delay);
        lastRefillMs_ = clk();
    }
}

} // namespace tfm::file
