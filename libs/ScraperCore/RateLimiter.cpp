/// @file RateLimiter.cpp
/// @brief Implementation of per-provider token-bucket RateLimiter.
#include "RateLimiter.h"

#include <cstdint>

#include <algorithm>
#include <chrono>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

namespace tfm::scraper {

namespace {

std::int64_t defaultClockMs() {
    const auto now{std::chrono::steady_clock::now().time_since_epoch()};
    return static_cast<std::int64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

} // namespace

RateLimiter::RateLimiter(ClockFn clockFn)
    : clockFn_{clockFn ? std::move(clockFn) : ClockFn{defaultClockMs}} {}

std::int64_t RateLimiter::nowMs() const {
    return clockFn_();
}

void RateLimiter::configure(std::string_view providerId, const RateLimitConfig& cfg) {
    std::lock_guard<std::mutex> lock{mutex_};
    Bucket b{};
    b.cfg.maxBurst = (cfg.maxBurst == 0U) ? 1U : cfg.maxBurst;
    b.cfg.refillPerSec = (cfg.refillPerSec == 0U) ? 1U : cfg.refillPerSec;
    b.tokens = static_cast<double>(b.cfg.maxBurst);
    b.lastRefillMs = nowMs();
    buckets_[std::string{providerId}] = b;
}

bool RateLimiter::tryAcquire(std::string_view providerId) {
    std::lock_guard<std::mutex> lock{mutex_};
    const std::int64_t now{nowMs()};

    auto it{buckets_.find(providerId)};
    if (it == buckets_.end()) {
        Bucket b{};
        b.tokens = static_cast<double>(b.cfg.maxBurst);
        b.lastRefillMs = now;
        it = buckets_.emplace(std::string{providerId}, b).first;
    }

    Bucket& bucket{it->second};
    if (now < bucket.blockedUntilMs) {
        return false;
    }

    if (now > bucket.lastRefillMs) {
        const double elapsedSec{static_cast<double>(now - bucket.lastRefillMs) / 1000.0};
        const double added{elapsedSec * static_cast<double>(bucket.cfg.refillPerSec)};
        bucket.tokens = std::min(static_cast<double>(bucket.cfg.maxBurst), bucket.tokens + added);
        bucket.lastRefillMs = now;
    }

    if (bucket.tokens < 1.0) {
        return false;
    }

    bucket.tokens -= 1.0;
    return true;
}

void RateLimiter::notifyRateLimited(std::string_view providerId, std::uint32_t retryAfterMs) {
    std::lock_guard<std::mutex> lock{mutex_};
    const std::int64_t now{nowMs()};
    auto it{buckets_.find(providerId)};
    if (it == buckets_.end()) {
        Bucket b{};
        b.lastRefillMs = now;
        it = buckets_.emplace(std::string{providerId}, b).first;
    }
    it->second.tokens = 0.0;
    it->second.blockedUntilMs = now + static_cast<std::int64_t>(retryAfterMs);
    it->second.consecutiveFailures = 0U;
}

void RateLimiter::notifySuccess(std::string_view providerId) {
    std::lock_guard<std::mutex> lock{mutex_};
    const auto it{buckets_.find(providerId)};
    if (it != buckets_.end()) {
        it->second.consecutiveFailures = 0U;
    }
}

void RateLimiter::notifyFailure(std::string_view providerId,
                                std::uint32_t failureThreshold,
                                std::uint32_t cooldownMs) {
    std::lock_guard<std::mutex> lock{mutex_};
    const std::int64_t now{nowMs()};
    auto it{buckets_.find(providerId)};
    if (it == buckets_.end()) {
        Bucket b{};
        b.lastRefillMs = now;
        it = buckets_.emplace(std::string{providerId}, b).first;
    }
    const std::uint32_t threshold{(failureThreshold == 0U) ? 1U : failureThreshold};
    Bucket& bucket{it->second};
    if (bucket.consecutiveFailures < threshold) {
        ++bucket.consecutiveFailures;
    }
    if (bucket.consecutiveFailures >= threshold) {
        const std::int64_t until{now + static_cast<std::int64_t>(cooldownMs)};
        bucket.blockedUntilMs = std::max(bucket.blockedUntilMs, until);
        bucket.consecutiveFailures = 0U;
    }
}

} // namespace tfm::scraper
