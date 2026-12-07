/// @file ArtworkCache.h
/// @brief Bounded LRU QPixmap cache for media artwork thumbnails.
#pragma once

#include <cstddef>

#include <list>
#include <string>
#include <unordered_map>

#include <QPixmap>
#include <QString>

namespace tfm::qt {

/// @class ArtworkCache
/// @brief Bounded in-memory LRU cache of QPixmap thumbnails preventing unbounded RAM growth.
class ArtworkCache final {
public:
    /// @brief Construct an ArtworkCache with a maximum entry cap.
    /// @param[in] maxEntries Maximum number of cached QPixmap entries (minimum 1).
    explicit ArtworkCache(std::size_t maxEntries = 128U) noexcept;

    /// @brief Insert or update a thumbnail under key, evicting least-recently-used if full.
    /// @param[in] key Cache key (e.g. relative artwork path).
    /// @param[in] pixmap Pixmap to store.
    void put(const std::string& key, const QPixmap& pixmap);

    /// @brief Look up a cached thumbnail and promote it to most-recently-used.
    /// @param[in] key Cache key.
    /// @param[out] outPixmap Populated on cache hit.
    /// @return True on hit; false on miss.
    [[nodiscard]] bool get(const std::string& key, QPixmap& outPixmap);

    /// @brief Return current number of cached entries.
    /// @return Active entry count.
    [[nodiscard]] std::size_t size() const noexcept { return index_.size(); }

    /// @brief Clear all cached entries.
    void clear() noexcept;

private:
    struct Entry final {
        std::string key{};
        QPixmap pixmap{};
    };

    std::size_t maxEntries_{128U};
    std::list<Entry> lru_{};
    std::unordered_map<std::string, std::list<Entry>::iterator> index_{};
};

} // namespace tfm::qt
