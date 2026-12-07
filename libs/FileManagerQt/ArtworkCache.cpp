/// @file ArtworkCache.cpp
/// @brief Implementation of bounded LRU ArtworkCache.
#include "ArtworkCache.h"

#include <cstddef>

#include <string>

namespace tfm::qt {

ArtworkCache::ArtworkCache(std::size_t maxEntries) noexcept
    : maxEntries_{(maxEntries == 0U) ? 1U : maxEntries} {}

void ArtworkCache::put(const std::string& key, const QPixmap& pixmap) {
    const auto it{index_.find(key)};
    if (it != index_.end()) {
        it->second->pixmap = pixmap;
        lru_.splice(lru_.begin(), lru_, it->second);
        return;
    }

    if (lru_.size() >= maxEntries_) {
        const std::string victimKey{lru_.back().key};
        lru_.pop_back();
        index_.erase(victimKey);
    }

    lru_.push_front(Entry{key, pixmap});
    index_[key] = lru_.begin();
}

bool ArtworkCache::get(const std::string& key, QPixmap& outPixmap) {
    const auto it{index_.find(key)};
    if (it == index_.end()) {
        return false;
    }
    lru_.splice(lru_.begin(), lru_, it->second);
    outPixmap = it->second->pixmap;
    return true;
}

void ArtworkCache::clear() noexcept {
    index_.clear();
    lru_.clear();
}

} // namespace tfm::qt
