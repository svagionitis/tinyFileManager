/// @file TestPersistentResponseCache.cpp
/// @brief Edge-case unit and concurrency tests for SqliteResponseCacheStore and ResponseCache L2.
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "IResponseCacheStore.h"
#include "ResponseCache.h"
#include "SqliteResponseCacheStore.h"

namespace {

using namespace tfm::scraper;

class TempDirGuard final {
public:
    explicit TempDirGuard(std::string_view tag) {
        const auto now{std::chrono::steady_clock::now().time_since_epoch().count()};
        path_ = std::filesystem::temp_directory_path() /
                ("tfm_http_cache_test_" + std::string{tag} + "_" + std::to_string(now));
        std::filesystem::create_directories(path_);
    }

    ~TempDirGuard() {
        std::error_code ec{};
        std::filesystem::remove_all(path_, ec);
    }

    [[nodiscard]] std::string file(std::string_view name) const {
        return (path_ / name).string();
    }

private:
    std::filesystem::path path_{};
};

class FailingStore final : public IResponseCacheStore {
public:
    bool load(std::string_view /*key*/, std::int64_t /*nowMs*/, CacheRecord& /*out*/) override {
        return false;
    }
    bool save(std::string_view /*key*/,
              std::string_view /*body*/,
              std::int64_t /*expiresAtMs*/,
              bool /*negative*/,
              std::int64_t /*nowMs*/) override {
        ++saveCalls;
        return false;
    }
    void remove(std::string_view /*key*/) override {}
    void clear() override { ++clearCalls; }
    std::size_t pruneExpired(std::int64_t /*nowMs*/) override { return 0U; }

    std::size_t saveCalls{0U};
    std::size_t clearCalls{0U};
};

TEST(PersistentResponseCacheTest, RoundTripsAcrossReopenAndNegativeHits) {
    TempDirGuard tmp{"roundtrip"};
    const std::string dbPath{tmp.file("http_cache.sqlite")};
    std::int64_t nowMs{1000000};
    auto clockFn{[&]() { return nowMs; }};

    {
        SqliteResponseCacheStore::Config cfg{};
        cfg.dbPath = dbPath;
        auto store{std::make_shared<SqliteResponseCacheStore>(cfg)};
        ASSERT_TRUE(store->open());
        ResponseCache cache{4U, 60000, clockFn};
        cache.attachStore(store);
        cache.put("tmdb:/movie/603", "{\"title\":\"The Matrix\"}");
        cache.putNegative("tmdb:/movie/999999", 5000);
        EXPECT_EQ(store->entryCount(), 2U);
    }

    // Reopen with empty L1 cache.
    {
        SqliteResponseCacheStore::Config cfg{};
        cfg.dbPath = dbPath;
        auto store{std::make_shared<SqliteResponseCacheStore>(cfg)};
        ASSERT_TRUE(store->open());
        ResponseCache cache{4U, 60000, clockFn};
        cache.attachStore(store);

        std::string body{};
        EXPECT_EQ(cache.lookup("tmdb:/movie/603", body), CacheLookup::Hit);
        EXPECT_EQ(body, "{\"title\":\"The Matrix\"}");
        EXPECT_EQ(cache.size(), 1U);

        // Negative hit valid before expiry.
        nowMs = 1004999;
        EXPECT_EQ(cache.lookup("tmdb:/movie/999999", body), CacheLookup::NegativeHit);

        // Advance past negative TTL; new cache sees Miss.
        ResponseCache freshCache{4U, 60000, clockFn};
        freshCache.attachStore(store);
        nowMs = 1005000;
        EXPECT_EQ(freshCache.lookup("tmdb:/movie/999999", body), CacheLookup::Miss);
        EXPECT_EQ(freshCache.lookup("tmdb:/movie/603", body), CacheLookup::Hit);
    }
}

TEST(PersistentResponseCacheTest, EnforcesEntryCountLruAndByteCaps) {
    TempDirGuard tmp{"eviction"};
    const std::string dbPath{tmp.file("http_cache.sqlite")};
    SqliteResponseCacheStore::Config cfg{};
    cfg.dbPath = dbPath;
    cfg.maxEntries = 2U;
    cfg.maxEntryBytes = 32U;
    cfg.maxTotalBytes = 40U;

    SqliteResponseCacheStore store{cfg};
    ASSERT_TRUE(store.open());

    // Oversized single entry rejected from L2.
    EXPECT_FALSE(store.save("big", std::string(33U, 'Z'), 9000, false, 100));

    // Insert two entries, touch first so second becomes LRU.
    ASSERT_TRUE(store.save("k1", "1234567890", 9000, false, 100));
    ASSERT_TRUE(store.save("k2", "abcdefghij", 9000, false, 101));
    CacheRecord rec{};
    ASSERT_TRUE(store.load("k1", 200, rec));
    EXPECT_EQ(rec.body, "1234567890");

    // Inserting k3 evicts k2 (LRU) while keeping k1.
    ASSERT_TRUE(store.save("k3", "ABCDEFGHIJ", 9000, false, 201));
    EXPECT_EQ(store.entryCount(), 2U);
    EXPECT_TRUE(store.load("k1", 202, rec));
    EXPECT_FALSE(store.load("k2", 202, rec));
    EXPECT_TRUE(store.load("k3", 202, rec));

    // Byte cap evicts oldest entry (k1) when k4 pushes total > 40 bytes.
    ASSERT_TRUE(store.save("k4", std::string(28U, 'Q'), 9000, false, 300));
    EXPECT_LE(store.totalBytes(), cfg.maxTotalBytes);
    EXPECT_TRUE(store.load("k4", 301, rec));
    EXPECT_FALSE(store.load("k1", 301, rec));
}

TEST(PersistentResponseCacheTest, PrunesExpiredBeforeEvictingLive) {
    TempDirGuard tmp{"prune"};
    SqliteResponseCacheStore::Config cfg{};
    cfg.dbPath = tmp.file("http_cache.sqlite");
    cfg.maxEntries = 2U;

    SqliteResponseCacheStore store{cfg};
    ASSERT_TRUE(store.open());

    ASSERT_TRUE(store.save("expired", "old", 500, false, 100));
    ASSERT_TRUE(store.save("live1", "one", 9000, false, 200));
    // Trigger eviction at t=600: "expired" must be pruned, keeping "live1" and "live2".
    ASSERT_TRUE(store.save("live2", "two", 9000, false, 600));

    CacheRecord rec{};
    EXPECT_FALSE(store.load("expired", 601, rec));
    EXPECT_TRUE(store.load("live1", 601, rec));
    EXPECT_TRUE(store.load("live2", 601, rec));

    EXPECT_EQ(store.pruneExpired(9000), 2U);
    EXPECT_EQ(store.entryCount(), 0U);
}

TEST(PersistentResponseCacheTest, HandlesSqlInjectionBinaryNullAndBadKeys) {
    TempDirGuard tmp{"safety"};
    SqliteResponseCacheStore::Config cfg{};
    cfg.dbPath = tmp.file("http_cache.sqlite");
    SqliteResponseCacheStore store{cfg};
    ASSERT_TRUE(store.open());

    const std::string evilKey{"'; DROP TABLE http_cache; --"};
    const std::string binaryBody{"AB\0CD\0EF", 8U};
    ASSERT_TRUE(store.save(evilKey, binaryBody, 99999, false, 100));

    CacheRecord rec{};
    ASSERT_TRUE(store.load(evilKey, 200, rec));
    EXPECT_EQ(rec.body.size(), 8U);
    EXPECT_EQ(rec.body, binaryBody);

    // Invalid keys rejected.
    EXPECT_FALSE(store.save("", "x", 99999, false, 100));
    EXPECT_FALSE(store.save(std::string(SqliteResponseCacheStore::kMaxKeyBytes + 1U, 'a'),
                            "x", 99999, false, 100));
    EXPECT_FALSE(store.save(std::string_view{"a\0b", 3U}, "x", 99999, false, 100));

    // Remove and clear work cleanly.
    store.remove(evilKey);
    EXPECT_EQ(store.entryCount(), 0U);
    ASSERT_TRUE(store.save("a", "1", 99999, false, 100));
    store.clear();
    EXPECT_EQ(store.entryCount(), 0U);
}

TEST(PersistentResponseCacheTest, RejectsTraversalAndFailsSoftOnCorruptDb) {
    // Path traversal, empty, and NUL rejected.
    SqliteResponseCacheStore::Config bad1{};
    bad1.dbPath = "../escape.sqlite";
    EXPECT_FALSE(SqliteResponseCacheStore{bad1}.open());

    SqliteResponseCacheStore::Config bad2{};
    bad2.dbPath = "";
    EXPECT_FALSE(SqliteResponseCacheStore{bad2}.open());

    SqliteResponseCacheStore::Config bad3{};
    bad3.dbPath = std::string{"ok\0bad.sqlite", 13U};
    EXPECT_FALSE(SqliteResponseCacheStore{bad3}.open());

    // Corrupt file fails soft without throwing.
    TempDirGuard tmp{"corrupt"};
    const std::string corruptPath{tmp.file("corrupt.sqlite")};
    {
        std::ofstream ofs{corruptPath, std::ios::binary};
        ofs << "NOT_A_VALID_SQLITE_HEADER_BYTES_1234567890";
    }
    SqliteResponseCacheStore::Config bad4{};
    bad4.dbPath = corruptPath;
    SqliteResponseCacheStore corruptStore{bad4};
    EXPECT_FALSE(corruptStore.open());
    EXPECT_FALSE(corruptStore.isOpen());
    EXPECT_EQ(corruptStore.entryCount(), 0U);
}

TEST(PersistentResponseCacheTest, L1RemainsHealthyWhenStoreFails) {
    auto failing{std::make_shared<FailingStore>()};
    std::int64_t nowMs{1000};
    ResponseCache cache{4U, 5000, [&]() { return nowMs; }};
    cache.attachStore(failing);

    cache.put("k", "val");
    EXPECT_EQ(failing->saveCalls, 1U);

    std::string body{};
    EXPECT_EQ(cache.lookup("k", body), CacheLookup::Hit);
    EXPECT_EQ(body, "val");

    cache.clear();
    EXPECT_EQ(failing->clearCalls, 1U);
    EXPECT_EQ(cache.size(), 0U);
}

TEST(PersistentResponseCacheTest, UsesWallClockWhenStoreAttachedWithoutCustomClock) {
    TempDirGuard tmp{"wallclock"};
    auto store{std::make_shared<SqliteResponseCacheStore>(
        SqliteResponseCacheStore::Config{tmp.file("http_cache.sqlite")})};
    ASSERT_TRUE(store->open());

    ResponseCache cache{4U, 60000};
    cache.attachStore(store);
    cache.put("wall", "ok");

    const std::int64_t nowWallMs{std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::system_clock::now().time_since_epoch())
                                     .count()};
    CacheRecord rec{};
    ASSERT_TRUE(store->load("wall", nowWallMs, rec));
    EXPECT_EQ(rec.body, "ok");
    EXPECT_GT(rec.expiresAtMs, nowWallMs);
}

TEST(PersistentResponseCacheTest, HandlesConcurrentReadsWritesAndPrunes) {
    TempDirGuard tmp{"mt"};
    auto store{std::make_shared<SqliteResponseCacheStore>(
        SqliteResponseCacheStore::Config{tmp.file("http_cache.sqlite")})};
    ASSERT_TRUE(store->open());

    std::atomic<bool> ok{true};
    std::vector<std::thread> threads{};
    for (int t{0}; t < 8; ++t) {
        threads.emplace_back([&, t]() {
            for (int i{0}; i < 25; ++i) {
                const std::string key{"t" + std::to_string(t) + "_i" + std::to_string(i)};
                const std::int64_t now{1000 + i};
                if (!store->save(key, "payload", now + 5000, false, now)) {
                    ok.store(false);
                }
                CacheRecord rec{};
                (void)store->load(key, now + 1, rec);
                if ((i % 5) == 0) {
                    (void)store->pruneExpired(now);
                }
            }
        });
    }
    for (auto& th : threads) {
        th.join();
    }
    EXPECT_TRUE(ok.load());
    EXPECT_GT(store->entryCount(), 0U);
}

} // namespace
