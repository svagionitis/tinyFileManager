/// @file ResponseCache.cpp
/// @brief Implementation of bounded LRU/TTL ResponseCache.
#include "ResponseCache.h"

#include <cstddef>
#include <cstdint>

#include <chrono>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

namespace tfm::scraper {

namespace {

std::int64_t defaultCacheClockMs() {
    const auto now{std::chrono::steady_clock::now().time_since_epoch()};
    return static_cast<std::int64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

} // namespace

ResponseCache::ResponseCache(std::size_t maxEntries, std::int64_t ttlMs, ClockFn clockFn)
    : maxEntries_{(maxEntries == 0U) ? 1U : maxEntries}
    , ttlMs_{(ttlMs < 0) ? 0 : ttlMs}
    , clockFn_{clockFn ? std::move(clockFn) : ClockFn{defaultCacheClockMs}} {}

CacheLookup ResponseCache::lookup(std::string_view key, std::string& outBody) {
    outBody.clear();
    std::lock_guard<std::mutex> lock{mutex_};
    const auto it{index_.find(key)};
    if (it == index_.end()) {
        return CacheLookup::Miss;
    }

    const std::int64_t now{clockFn_()};
    if (now >= it->second->expiresAtMs) {
        lru_.erase(it->second);
        index_.erase(it);
        return CacheLookup::Miss;
    }

    // Promote hit to front of LRU list.
    lru_.splice(lru_.begin(), lru_, it->second);
    if (it->second->negative) {
        return CacheLookup::NegativeHit;
    }
    outBody = it->second->body;
    return CacheLookup::Hit;
}

bool ResponseCache::get(std::string_view key, std::string& outBody) {
    return lookup(key, outBody) == CacheLookup::Hit;
}

void ResponseCache::put(std::string key, std::string body) {
    std::lock_guard<std::mutex> lock{mutex_};
    const std::int64_t expiresAt{clockFn_() + ttlMs_};

    const auto existing{index_.find(key)};
    if (existing != index_.end()) {
        existing->second->body = std::move(body);
        existing->second->expiresAtMs = expiresAt;
        existing->second->negative = false;
        lru_.splice(lru_.begin(), lru_, existing->second);
        return;
    }

    if (lru_.size() >= maxEntries_) {
        const std::string oldestKey{lru_.back().key};
        lru_.pop_back();
        index_.erase(oldestKey);
    }

    Entry entry{};
    entry.key = key;
    entry.body = std::move(body);
    entry.expiresAtMs = expiresAt;
    entry.negative = false;
    lru_.push_front(std::move(entry));
    index_[std::move(key)] = lru_.begin();
}

void ResponseCache::putNegative(std::string key, std::int64_t negTtlMs) {
    std::lock_guard<std::mutex> lock{mutex_};
    const std::int64_t clampedTtl{(negTtlMs < 0) ? 0 : negTtlMs};
    const std::int64_t expiresAt{clockFn_() + clampedTtl};

    const auto existing{index_.find(key)};
    if (existing != index_.end()) {
        existing->second->body.clear();
        existing->second->expiresAtMs = expiresAt;
        existing->second->negative = true;
        lru_.splice(lru_.begin(), lru_, existing->second);
        return;
    }

    if (lru_.size() >= maxEntries_) {
        const std::string oldestKey{lru_.back().key};
        lru_.pop_back();
        index_.erase(oldestKey);
    }

    Entry entry{};
    entry.key = key;
    entry.expiresAtMs = expiresAt;
    entry.negative = true;
    lru_.push_front(std::move(entry));
    index_[std::move(key)] = lru_.begin();
}

void ResponseCache::clear() {
    std::lock_guard<std::mutex> lock{mutex_};
    lru_.clear();
    index_.clear();
}

std::size_t ResponseCache::size() const {
    std::lock_guard<std::mutex> lock{mutex_};
    return lru_.size();
}

} // namespace tfm::scraper
