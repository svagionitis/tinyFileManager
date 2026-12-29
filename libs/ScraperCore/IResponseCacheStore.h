/// @file IResponseCacheStore.h
/// @brief Abstract persistence seam for L2 backing storage behind ResponseCache.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>

namespace tfm::scraper {

/// @struct CacheRecord
/// @brief Persisted HTTP response payload and expiration metadata.
struct CacheRecord final {
    std::string body{};         ///< Raw cached payload (may contain embedded NULs).
    std::int64_t expiresAtMs{0}; ///< UTC epoch milliseconds when entry expires.
    bool negative{false};       ///< True for cached negative misses (e.g. HTTP 404).
};

/// @class IResponseCacheStore
/// @brief Pure virtual interface decoupling ResponseCache from SQLite/disk storage.
class IResponseCacheStore {
public:
    /// @brief Virtual destructor for polymorphic ownership.
    virtual ~IResponseCacheStore() = default;

    /// @brief Load an unexpired entry by key and update its LRU access time.
    /// @param[in] key Sanitized cache key.
    /// @param[in] nowMs Current UTC epoch milliseconds.
    /// @param[out] out Populated record when returning true.
    /// @return True on valid unexpired hit; false on miss, expiry, or error.
    [[nodiscard]] virtual bool load(std::string_view key,
                                    std::int64_t nowMs,
                                    CacheRecord& out) = 0;

    /// @brief Persist or replace an entry (implementations enforce size/count caps).
    /// @param[in] key Sanitized cache key.
    /// @param[in] body Raw payload bytes (empty for negative entries).
    /// @param[in] expiresAtMs UTC epoch milliseconds when entry expires.
    /// @param[in] negative True for negative miss entries.
    /// @param[in] nowMs Current UTC epoch milliseconds.
    /// @return True if persisted; false if rejected or storage failed.
    [[nodiscard]] virtual bool save(std::string_view key,
                                    std::string_view body,
                                    std::int64_t expiresAtMs,
                                    bool negative,
                                    std::int64_t nowMs) = 0;

    /// @brief Delete a single entry by key if present.
    virtual void remove(std::string_view key) = 0;

    /// @brief Delete all persisted entries.
    virtual void clear() = 0;

    /// @brief Remove entries whose expiresAtMs <= nowMs.
    /// @return Number of expired rows deleted.
    virtual std::size_t pruneExpired(std::int64_t nowMs) = 0;
};

} // namespace tfm::scraper
