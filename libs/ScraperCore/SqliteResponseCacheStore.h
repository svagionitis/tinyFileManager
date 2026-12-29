/// @file SqliteResponseCacheStore.h
/// @brief SQLite WAL-backed persistent L2 store for ResponseCache (zero Qt).
#pragma once

#include <cstddef>
#include <cstdint>

#include <memory>
#include <mutex>
#include <string>
#include <string_view>

#include "IResponseCacheStore.h"

struct sqlite3;

namespace tfm::scraper {

/// @class SqliteResponseCacheStore
/// @brief Bounded, thread-safe SQLite WAL cache store with LRU/TTL eviction.
class SqliteResponseCacheStore final : public IResponseCacheStore {
public:
    static constexpr std::size_t kMaxKeyBytes{1024U};
    static constexpr std::size_t kDefaultMaxEntries{4096U};
    static constexpr std::size_t kDefaultMaxEntryBytes{2U * 1024U * 1024U};
    static constexpr std::size_t kDefaultMaxTotalBytes{64U * 1024U * 1024U};

    /// @struct Config
    /// @brief Storage path and resource bounds for SqliteResponseCacheStore.
    struct Config final {
        std::string dbPath{};
        std::size_t maxEntries{kDefaultMaxEntries};
        std::size_t maxEntryBytes{kDefaultMaxEntryBytes};
        std::size_t maxTotalBytes{kDefaultMaxTotalBytes};
        bool enforcePrivateMode{true};
    };

    /// @brief Construct a store with the provided configuration (call open() to initialize).
    explicit SqliteResponseCacheStore(Config config);

    /// @brief Destructor closing the SQLite connection via RAII.
    ~SqliteResponseCacheStore() override;

    SqliteResponseCacheStore(const SqliteResponseCacheStore&) = delete;
    SqliteResponseCacheStore& operator=(const SqliteResponseCacheStore&) = delete;

    /// @brief Open and initialize the SQLite database (fails soft returning false on error).
    [[nodiscard]] bool open();

    /// @brief Close the database handle explicitly.
    void close() noexcept;

    /// @brief Report whether the SQLite database is currently open and usable.
    [[nodiscard]] bool isOpen() const noexcept;

    /// @brief Return current number of rows in http_cache (0 if closed).
    [[nodiscard]] std::size_t entryCount() const;

    /// @brief Return total payload byte count currently stored in http_cache.
    [[nodiscard]] std::size_t totalBytes() const;

    /// @brief Load an unexpired entry by key and refresh its last_access_ms.
    [[nodiscard]] bool load(std::string_view key,
                            std::int64_t nowMs,
                            CacheRecord& out) override;

    /// @brief Persist or replace an entry, enforcing key/body/count/byte bounds.
    [[nodiscard]] bool save(std::string_view key,
                            std::string_view body,
                            std::int64_t expiresAtMs,
                            bool negative,
                            std::int64_t nowMs) override;

    /// @brief Delete a single entry by key.
    void remove(std::string_view key) override;

    /// @brief Delete all entries from http_cache.
    void clear() override;

    /// @brief Delete entries with expires_at_ms <= nowMs.
    std::size_t pruneExpired(std::int64_t nowMs) override;

private:
    struct DbDeleter final {
        void operator()(sqlite3* db) const noexcept;
    };

    [[nodiscard]] bool initSchemaLocked();
    void evictIfNeededLocked(std::int64_t nowMs);
    [[nodiscard]] std::size_t pruneExpiredLocked(std::int64_t nowMs);
    [[nodiscard]] std::size_t entryCountLocked() const;
    [[nodiscard]] std::size_t totalBytesLocked() const;

    Config config_{};
    mutable std::mutex mutex_{};
    std::unique_ptr<sqlite3, DbDeleter> db_{};
};

} // namespace tfm::scraper
