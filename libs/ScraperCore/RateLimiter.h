/// @file RateLimiter.h
/// @brief Per-provider token-bucket rate limiter with HTTP 429 cooldown and injectable clock.
#pragma once

#include <cstdint>

#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <string_view>

namespace tfm::scraper {

/// @struct RateLimitConfig
/// @brief Token-bucket pacing parameters for a scraper provider.
struct RateLimitConfig final {
    std::uint32_t maxBurst{10U};         ///< Maximum accumulated tokens.
    std::uint32_t refillPerSec{4U};      ///< Token replenishment rate per second.
};

/// @class RateLimiter
/// @brief Thread-safe per-provider token bucket with deterministic clock injection for tests.
class RateLimiter final {
public:
    using ClockFn = std::function<std::int64_t()>;

    /// @brief Construct a RateLimiter using an optional monotonic millisecond clock.
    /// @param[in] clockFn Returns current monotonic time in ms (defaults to steady_clock).
    explicit RateLimiter(ClockFn clockFn = {});

    /// @brief Configure rate-limit parameters for a provider slug.
    /// @param[in] providerId Scraper slug.
    /// @param[in] cfg Burst and refill rate.
    void configure(std::string_view providerId, const RateLimitConfig& cfg);

    /// @brief Attempt to consume one request token for providerId without sleeping.
    /// @param[in] providerId Scraper slug.
    /// @return True if request is permitted; false if rate-limited or in 429 cooldown.
    [[nodiscard]] bool tryAcquire(std::string_view providerId);

    /// @brief Trigger a cooldown period after receiving an HTTP 429 response.
    /// @param[in] providerId Scraper slug.
    /// @param[in] retryAfterMs Cooldown duration in milliseconds.
    void notifyRateLimited(std::string_view providerId, std::uint32_t retryAfterMs);

    /// @brief Reset consecutive transport/5xx failure count after a healthy response.
    /// @param[in] providerId Scraper slug.
    void notifySuccess(std::string_view providerId);

    /// @brief Record a transport/5xx failure and trip cooldown after failureThreshold hits.
    /// @param[in] providerId Scraper slug.
    /// @param[in] failureThreshold Consecutive failures required to open the circuit (>= 1).
    /// @param[in] cooldownMs Circuit-open cooldown duration in milliseconds.
    void notifyFailure(std::string_view providerId,
                       std::uint32_t failureThreshold = 5U,
                       std::uint32_t cooldownMs = 30000U);

private:
    struct Bucket final {
        RateLimitConfig cfg{};
        double tokens{10.0};
        std::int64_t lastRefillMs{0};
        std::int64_t blockedUntilMs{0};
        std::uint32_t consecutiveFailures{0U};
    };

    [[nodiscard]] std::int64_t nowMs() const;

    ClockFn clockFn_{};
    mutable std::mutex mutex_{};
    std::map<std::string, Bucket, std::less<>> buckets_{};
};

} // namespace tfm::scraper
