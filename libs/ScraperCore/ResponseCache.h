/// @file ResponseCache.h
/// @brief Bounded-capacity LRU/TTL response cache for scraper HTTP payloads.
#pragma once

#include <cstddef>
#include <cstdint>

#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

#include "IResponseCacheStore.h"

namespace tfm::scraper {

/// @enum CacheLookup
/// @brief Tri-state result for ResponseCache::lookup().
enum class CacheLookup : std::uint8_t {
    Miss = 0U,   ///< Absent or expired.
    Hit,         ///< Positive cached body returned.
    NegativeHit  ///< Cached negative entry (e.g. HTTP 404).
};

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

    /// @brief Look up a key distinguishing positive hits, negative hits, and misses.
    [[nodiscard]] CacheLookup lookup(std::string_view key, std::string& outBody);

    /// @brief Look up a non-expired cached body by key.
    /// @param[in] key Sanitized cache key (must not contain raw API keys).
    /// @param[out] outBody Populated on cache hit.
    /// @return True on valid hit; false on miss or TTL expiry.
    [[nodiscard]] bool get(std::string_view key, std::string& outBody);

    /// @brief Insert or refresh an entry in the cache (evicts LRU entry if at capacity).
    /// @param[in] key Sanitized cache key.
    /// @param[in] body Response body to cache.
    void put(std::string key, std::string body);

    /// @brief Insert or refresh a negative cache entry (e.g. HTTP 404) with short TTL.
    /// @param[in] key Sanitized cache key.
    /// @param[in] negTtlMs Time-to-live in milliseconds (clamped >= 0).
    void putNegative(std::string key, std::int64_t negTtlMs = 60000);

    /// @brief Remove all entries from the cache.
    void clear();

    /// @brief Return current number of stored L1 entries.
    [[nodiscard]] std::size_t size() const;

    /// @brief Attach an optional L2 persistence store (switches default clock to UTC wall time).
    /// @param[in] store Shared persistence store, or nullptr to detach.
    void attachStore(std::shared_ptr<IResponseCacheStore> store);

private:
    struct Entry final {
        std::string key{};
        std::string body{};
        std::int64_t expiresAtMs{0};
        bool negative{false};
    };

    using EntryList = std::list<Entry>;

    void insertLocked(std::string key, std::string body, std::int64_t expiresAtMs, bool negative);

    std::size_t maxEntries_{256U};
    std::int64_t ttlMs_{300000};
    ClockFn clockFn_{};
    bool hasCustomClock_{false};
    mutable std::mutex mutex_{};
    EntryList lru_{};
    std::map<std::string, EntryList::iterator, std::less<>> index_{};
    std::shared_ptr<IResponseCacheStore> store_{};
};

} // namespace tfm::scraper
