/// @file ResponseCache.h
/// @brief Bounded-capacity LRU/TTL response cache for scraper HTTP payloads.
#pragma once

#include <cstddef>
#include <cstdint>

#include <functional>
#include <list>
#include <map>
#include <mutex>
#include <string>
#include <string_view>

namespace tfm::scraper {

/// @class ResponseCache
/// @brief Thread-safe bounded LRU cache with TTL expiration and injectable clock.
class ResponseCache final {
public:
    using ClockFn = std::function<std::int64_t()>;

    /// @brief Construct a ResponseCache with capacity, TTL, and optional clock.
    /// @param[in] maxEntries Maximum cached entries before LRU eviction (clamped >= 1).
    /// @param[in] ttlMs Entry time-to-live in milliseconds.
    /// @param[in] clockFn Optional monotonic millisecond clock for deterministic tests.
    explicit ResponseCache(std::size_t maxEntries = 256U,
                           std::int64_t ttlMs = 300000,
                           ClockFn clockFn = {});

    /// @brief Look up a non-expired cached body by key.
    /// @param[in] key Sanitized cache key (must not contain raw API keys).
    /// @param[out] outBody Populated on cache hit.
    /// @return True on valid hit; false on miss or TTL expiry.
    [[nodiscard]] bool get(std::string_view key, std::string& outBody);

    /// @brief Insert or refresh an entry in the cache (evicts LRU entry if at capacity).
    /// @param[in] key Sanitized cache key.
    /// @param[in] body Response body to cache.
    void put(std::string key, std::string body);

    /// @brief Remove all entries from the cache.
    void clear();

    /// @brief Return current number of stored entries.
    [[nodiscard]] std::size_t size() const;

private:
    struct Entry final {
        std::string key{};
        std::string body{};
        std::int64_t expiresAtMs{0};
    };

    using EntryList = std::list<Entry>;

    std::size_t maxEntries_{256U};
    std::int64_t ttlMs_{300000};
    ClockFn clockFn_{};
    mutable std::mutex mutex_{};
    EntryList lru_{};
    std::map<std::string, EntryList::iterator, std::less<>> index_{};
};

} // namespace tfm::scraper
