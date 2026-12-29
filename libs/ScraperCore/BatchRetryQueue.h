/// @file BatchRetryQueue.h
/// @brief Persistent atomic JSON queue for retrying failed or rate-limited batch scrape items.
#pragma once

#include <cstddef>
#include <cstdint>

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "ScraperTypes.h"

namespace tfm::file {
class IFileSystem;
} // namespace tfm::file

namespace tfm::scraper {

/// @struct RetryItem
/// @brief Persisted retry record for a failed batch scrape item.
struct RetryItem final {
    std::string itemKey{};                               ///< Stable media key (e.g. "movie:/path.mkv").
    ScraperMediaKind mediaKind{ScraperMediaKind::Movie}; ///< Target media kind.
    std::string providerId{};                            ///< Provider slug that failed.
    ScraperError lastError{ScraperError::NetworkError};  ///< Last observed ScraperError.
    std::uint32_t attempts{0U};                          ///< Total failure attempts recorded.
    std::int64_t nextRetryAtMs{0};                       ///< Earliest epoch ms to retry.
    std::int64_t updatedAtMs{0};                         ///< Last update epoch ms.
};

/// @class BatchRetryQueue
/// @brief Bounded, traversal-safe JSON queue with exponential cooldown backoff.
class BatchRetryQueue final {
public:
    static constexpr std::uint32_t kCurrentVersion{1U};
    static constexpr std::size_t kMaxFileBytes{256U * 1024U};
    static constexpr std::size_t kMaxEntries{1024U};
    static constexpr std::uint32_t kDefaultMaxAttempts{5U};
    static constexpr std::int64_t kBaseBackoffMs{30000LL};
    static constexpr std::int64_t kMaxBackoffMs{6LL * 60LL * 60LL * 1000LL};

    /// @brief Load retry items atomically. Leaves existing state intact on error.
    [[nodiscard]] bool load(const tfm::file::IFileSystem& fs, std::string_view filePath);

    /// @brief Save retry items atomically to filePath.
    [[nodiscard]] bool save(tfm::file::IFileSystem& fs, std::string_view filePath) const;

    /// @brief Enqueue or bump attempt count for a failed scrape item.
    /// @param[in] itemKey Unique non-empty media key.
    /// @param[in] kind Target ScraperMediaKind.
    /// @param[in] providerId Provider slug.
    /// @param[in] err Error observed.
    /// @param[in] nowMs Current epoch ms.
    /// @param[in] retryAfterMs Optional server Retry-After override (0 uses exponential backoff).
    /// @return True if recorded; false if key empty or capacity reached for new item.
    bool enqueue(std::string_view itemKey,
                 ScraperMediaKind kind,
                 std::string_view providerId,
                 ScraperError err,
                 std::int64_t nowMs,
                 std::int64_t retryAfterMs = 0);

    /// @brief Return due items (nextRetryAtMs <= nowMs), sorted by earliest nextRetryAtMs.
    [[nodiscard]] std::vector<RetryItem> collectDue(std::int64_t nowMs,
                                                    std::size_t maxItems = 64U) const;

    /// @brief Return all queued items sorted by earliest nextRetryAtMs, then itemKey.
    [[nodiscard]] std::vector<RetryItem> listAll() const;

    /// @brief Remove an item after a successful retry.
    bool markSucceeded(std::string_view itemKey);

    /// @brief Remove items whose attempts >= maxAttempts.
    /// @return Number of items pruned.
    std::size_t pruneExhausted(std::uint32_t maxAttempts = kDefaultMaxAttempts);

    /// @brief Return number of queued retry items.
    [[nodiscard]] std::size_t size() const noexcept { return items_.size(); }

    /// @brief Clear all queued items in memory.
    void clear() noexcept { items_.clear(); }

private:
    std::map<std::string, RetryItem, std::less<>> items_{};
};

} // namespace tfm::scraper
