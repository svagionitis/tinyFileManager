/// @file TestSecretStore.cpp
/// @brief Edge-case, fail-closed, redaction, and keychain round-trip tests for ISecretStore.
#include <cstdint>

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "FileTypes.h"
#include "ISecretStore.h"
#include "MockFileSystem.h"
#include "OsSecretStore.h"
#include "ScraperConfigSchema.h"
#include "ScraperConfigStore.h"
#include "ScraperTypes.h"

namespace {

using tfm::file::FileError;
using tfm::scraper::ApiKey;
using tfm::scraper::ISecretStore;
using tfm::scraper::NullSecretStore;
using tfm::scraper::ScraperConfig;
using tfm::scraper::ScraperConfigStore;
using tfm::scraper::ScraperOptionDef;
using tfm::scraper::ScraperOptionType;
using tfm::scraper::ScraperOptionValue;
using tfm::scraper::SecretError;
using tfm::scraper::isValidSecretKey;
using tfm::scraper::kKeychainSentinel;
using tfm::scraper::kMaxSecretKeyLen;
using tfm::test::MockFileSystem;

class FakeSecretStore final : public ISecretStore {
public:
    bool available{true};
    bool failWrites{false};
    std::map<std::string, std::string, std::less<>> entries{};

    [[nodiscard]] bool isAvailable() const noexcept override { return available; }

    [[nodiscard]] SecretError get(std::string_view key, std::string& outValue) const override {
        if (!available) {
            return SecretError::Unavailable;
        }
        if (!isValidSecretKey(key)) {
            return SecretError::InvalidKey;
        }
        const auto it{entries.find(key)};
        if (it == entries.end()) {
            return SecretError::NotFound;
        }
        outValue = it->second;
        return SecretError::Ok;
    }

    [[nodiscard]] SecretError set(std::string_view key, std::string_view value) override {
        if (!available) {
            return SecretError::Unavailable;
        }
        if (!isValidSecretKey(key)) {
            return SecretError::InvalidKey;
        }
        if (failWrites) {
            return SecretError::IoError;
        }
        entries[std::string{key}] = std::string{value};
        return SecretError::Ok;
    }

    [[nodiscard]] SecretError erase(std::string_view key) override {
        if (!available) {
            return SecretError::Unavailable;
        }
        if (!isValidSecretKey(key)) {
            return SecretError::InvalidKey;
        }
        const auto it{entries.find(key)};
        if (it == entries.end()) {
            return SecretError::NotFound;
        }
        entries.erase(it);
        return SecretError::Ok;
    }
};

std::vector<ScraperOptionDef> makePinSchema() {
    ScraperOptionDef pin{};
    pin.key = "pin";
    pin.label = "Subscriber PIN";
    pin.type = ScraperOptionType::Secret;
    pin.defaultValue = ScraperOptionValue::makeSecret("");
    return {pin};
}

std::string readText(const MockFileSystem& fs, std::string_view path) {
    std::vector<std::uint8_t> raw{};
    if (fs.readBytes(path, raw) != FileError::Ok) {
        return {};
    }
    return std::string{reinterpret_cast<const char*>(raw.data()), raw.size()};
}

TEST(SecretStoreTest, ValidatesKeyBoundariesAndNullStore) {
    EXPECT_TRUE(isValidSecretKey("scraper.tvdb.apiKey"));
    EXPECT_TRUE(isValidSecretKey("a_b-c.123"));
    EXPECT_TRUE(isValidSecretKey(std::string(kMaxSecretKeyLen, 'a')));

    EXPECT_FALSE(isValidSecretKey(""));
    EXPECT_FALSE(isValidSecretKey(std::string(kMaxSecretKeyLen + 1U, 'a')));
    EXPECT_FALSE(isValidSecretKey("scraper..tvdb"));
    EXPECT_FALSE(isValidSecretKey("scraper/tvdb"));
    EXPECT_FALSE(isValidSecretKey("scraper\\tvdb"));
    EXPECT_FALSE(isValidSecretKey(std::string_view{"bad\0key", 7U}));

    NullSecretStore nullStore{};
    EXPECT_FALSE(nullStore.isAvailable());
    std::string out{"stale"};
    EXPECT_EQ(nullStore.get("scraper.tmdb.apiKey", out), SecretError::Unavailable);
    EXPECT_TRUE(out.empty());
    EXPECT_EQ(nullStore.set("scraper.tmdb.apiKey", "x"), SecretError::Unavailable);
    EXPECT_EQ(nullStore.erase("scraper.tmdb.apiKey"), SecretError::Unavailable);
}

TEST(SecretStoreTest, OffloadsSecretsToKeychainAndNeverWritesPlaintextToDisk) {
    MockFileSystem fs{};
    FakeSecretStore keychain{};
    ScraperConfigStore store{"/cfg/scrapers"};
    store.setSecretStore(&keychain);
    const auto schema{makePinSchema()};

    ScraperConfig cfg{ScraperConfigStore::defaultsFor("tvdb", schema)};
    cfg.apiKey = ApiKey{"TOP_SECRET_API_KEY"};
    cfg.options["pin"] = ScraperOptionValue::makeSecret("9876-PIN");

    ASSERT_EQ(store.save(fs, schema, cfg), FileError::Ok);

    // On-disk JSON holds only the sentinel, never the raw secrets.
    const std::string diskJson{readText(fs, "/cfg/scrapers/tvdb.json")};
    EXPECT_EQ(diskJson.find("TOP_SECRET_API_KEY"), std::string::npos);
    EXPECT_EQ(diskJson.find("9876-PIN"), std::string::npos);
    EXPECT_NE(diskJson.find(kKeychainSentinel), std::string::npos);
    EXPECT_EQ(keychain.entries["scraper.tvdb.apiKey"], "TOP_SECRET_API_KEY");
    EXPECT_EQ(keychain.entries["scraper.tvdb.pin"], "9876-PIN");

    // Load resolves sentinels cleanly back into ScraperConfig.
    ScraperConfig loaded{};
    ASSERT_EQ(store.load(fs, "tvdb", schema, loaded), FileError::Ok);
    EXPECT_EQ(loaded.apiKey.raw(), "TOP_SECRET_API_KEY");
    EXPECT_EQ(loaded.getString("pin"), "9876-PIN");

    // Redaction masks sentinel as <REDACTED>.
    ScraperConfig sentinelCfg{};
    sentinelCfg.providerId = "tvdb";
    sentinelCfg.apiKey = ApiKey{std::string{kKeychainSentinel}};
    const std::string redacted{ScraperConfigStore::toRedactedJson(sentinelCfg, schema)};
    EXPECT_EQ(redacted.find(kKeychainSentinel), std::string::npos);
    EXPECT_NE(redacted.find("<REDACTED>"), std::string::npos);

    // Reset erases keychain entries cleanly.
    ASSERT_EQ(store.reset(fs, "tvdb", schema), FileError::Ok);
    EXPECT_TRUE(keychain.entries.empty());
}

TEST(SecretStoreTest, FailsClosedOnWriteErrorAndNeverLeaksSentinelOnMissingKey) {
    MockFileSystem fs{};
    FakeSecretStore keychain{};
    keychain.failWrites = true;
    ScraperConfigStore store{"/cfg/scrapers"};
    store.setSecretStore(&keychain);
    const auto schema{makePinSchema()};

    ScraperConfig cfg{ScraperConfigStore::defaultsFor("tvdb", schema)};
    cfg.apiKey = ApiKey{"DO_NOT_LEAK_PLAINTEXT"};
    EXPECT_EQ(store.save(fs, schema, cfg), FileError::IoError);
    EXPECT_FALSE(fs.exists("/cfg/scrapers/tvdb.json"));

    // Save with working store, then clear keychain and verify load returns empty (not sentinel).
    keychain.failWrites = false;
    ASSERT_EQ(store.save(fs, schema, cfg), FileError::Ok);
    keychain.entries.clear();

    ScraperConfig loaded{};
    ASSERT_EQ(store.load(fs, "tvdb", schema, loaded), FileError::Ok);
    EXPECT_TRUE(loaded.apiKey.raw().empty());

    // Loading with no secret store also never leaks the literal sentinel.
    store.setSecretStore(nullptr);
    ScraperConfig loadedNoStore{};
    ASSERT_EQ(store.load(fs, "tvdb", schema, loadedNoStore), FileError::Ok);
    EXPECT_TRUE(loadedNoStore.apiKey.raw().empty());
}

TEST(SecretStoreTest, OsSecretStoreFactoryReturnsNonNullAndValidatesKeys) {
    const auto osStore{tfm::scraper::createOsSecretStore()};
    ASSERT_NE(osStore, nullptr);
    std::string out{};
    const SecretError getErr{osStore->get("../invalid", out)};
    EXPECT_TRUE((getErr == SecretError::InvalidKey) || (getErr == SecretError::Unavailable));
    const SecretError setErr{osStore->set("bad/key", "secret")};
    EXPECT_TRUE((setErr == SecretError::InvalidKey) || (setErr == SecretError::Unavailable));
    const SecretError delErr{osStore->erase("")};
    EXPECT_TRUE((delErr == SecretError::InvalidKey) || (delErr == SecretError::Unavailable));
}

} // namespace
