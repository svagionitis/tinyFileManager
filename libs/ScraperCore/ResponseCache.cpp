/// @file ResponseCache.cpp
/// @brief Implementation of bounded LRU/TTL ResponseCache with optional L2 persistence.
#include "ResponseCache.h"

#include <cstddef>
#include <cstdint>

#include <chrono>
#include <memory>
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

std::int64_t wallCacheClockMs() {
    const auto now{std::chrono::system_clock::now().time_since_epoch()};
    return static_cast<std::int64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

} // namespace

ResponseCache::ResponseCache(std::size_t maxEntries, std::int64_t ttlMs, ClockFn clockFn)
    : maxEntries_{(maxEntries == 0U) ? 1U : maxEntries}
    , ttlMs_{(ttlMs < 0) ? 0 : ttlMs}
    , hasCustomClock_{static_cast<bool>(clockFn)} {
    clockFn_ = hasCustomClock_ ? std::move(clockFn) : ClockFn{defaultCacheClockMs};
}

void ResponseCache::attachStore(std::shared_ptr<IResponseCacheStore> store) {
    std::lock_guard<std::mutex> lock{mutex_};
    store_ = std::move(store);
    if (!hasCustomClock_) {
        clockFn_ = store_ ? ClockFn{wallCacheClockMs} : ClockFn{defaultCacheClockMs};
    }
}

void ResponseCache::insertLocked(std::string key,
                                 std::string body,
                                 std::int64_t expiresAtMs,
                                 bool negative) {
    const auto existing{index_.find(key)};
    if (existing != index_.end()) {
        existing->second->body = std::move(body);
        existing->second->expiresAtMs = expiresAtMs;
        existing->second->negative = negative;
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
    entry.expiresAtMs = expiresAtMs;
    entry.negative = negative;
    lru_.push_front(std::move(entry));
    index_[std::move(key)] = lru_.begin();
}

CacheLookup ResponseCache::lookup(std::string_view key, std::string& outBody) {
    outBody.clear();
    std::lock_guard<std::mutex> lock{mutex_};
    const std::int64_t now{clockFn_()};
    const auto it{index_.find(key)};
    if (it != index_.end()) {
        if (now < it->second->expiresAtMs) {
            lru_.splice(lru_.begin(), lru_, it->second);
            if (it->second->negative) {
                return CacheLookup::NegativeHit;
            }
            outBody = it->second->body;
            return CacheLookup::Hit;
        }
        lru_.erase(it->second);
        index_.erase(it);
    }

    if (!store_) {
        return CacheLookup::Miss;
    }
    CacheRecord rec{};
    if (!store_->load(key, now, rec)) {
        return CacheLookup::Miss;
    }
    if (rec.negative) {
        insertLocked(std::string{key}, {}, rec.expiresAtMs, true);
        return CacheLookup::NegativeHit;
    }
    outBody = rec.body;
    insertLocked(std::string{key}, std::move(rec.body), rec.expiresAtMs, false);
    return CacheLookup::Hit;
}

bool ResponseCache::get(std::string_view key, std::string& outBody) {
    return lookup(key, outBody) == CacheLookup::Hit;
}

void ResponseCache::put(std::string key, std::string body) {
    std::lock_guard<std::mutex> lock{mutex_};
    const std::int64_t now{clockFn_()};
    const std::int64_t expiresAt{now + ttlMs_};
    if (store_) {
        // Fail soft: L2 write errors must never break scraping.
        (void)store_->save(key, body, expiresAt, false, now);
    }
    insertLocked(std::move(key), std::move(body), expiresAt, false);
}

void ResponseCache::putNegative(std::string key, std::int64_t negTtlMs) {
    std::lock_guard<std::mutex> lock{mutex_};
    const std::int64_t clampedTtl{(negTtlMs < 0) ? 0 : negTtlMs};
    const std::int64_t now{clockFn_()};
    const std::int64_t expiresAt{now + clampedTtl};
    if (store_) {
        (void)store_->save(key, {}, expiresAt, true, now);
    }
    insertLocked(std::move(key), {}, expiresAt, true);
}

void ResponseCache::clear() {
    std::lock_guard<std::mutex> lock{mutex_};
    lru_.clear();
    index_.clear();
    if (store_) {
        store_->clear();
    }
}

std::size_t ResponseCache::size() const {
    std::lock_guard<std::mutex> lock{mutex_};
    return lru_.size();
}

} // namespace tfm::scraper
