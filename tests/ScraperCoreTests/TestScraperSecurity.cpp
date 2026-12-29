/// @file TestScraperSecurity.cpp
/// @brief Edge-case, fault-injection, and zero-heap tests for Section 2.3 Security Hardening.
#include <cstddef>
#include <cstdint>

#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if !defined(_WIN32)
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <gtest/gtest.h>

#include "FileTypes.h"
#include "ISecretStore.h"
#include "LocalFileSystem.h"
#include "MockFileSystem.h"
#include "ScraperConfigSchema.h"
#include "ScraperConfigStore.h"
#include "ScraperTypes.h"
#include "ScraperUtils.h"
#include "ScraperValueObjects.h"
#include "ZeroHeapGuard.h"

namespace tfm::scraper {
namespace {

class MemorySecretStore final : public ISecretStore {
public:
    bool available{true};

    [[nodiscard]] bool isAvailable() const noexcept override { return available; }

    [[nodiscard]] SecretError set(std::string_view key, std::string_view value) override {
        if (!available) {
            return SecretError::Unavailable;
        }
        entries_[std::string{key}] = std::string{value};
        return SecretError::Ok;
    }

    [[nodiscard]] SecretError get(std::string_view key, std::string& outValue) const override {
        if (!available) {
            return SecretError::Unavailable;
        }
        const auto it{entries_.find(std::string{key})};
        if (it == entries_.end()) {
            return SecretError::NotFound;
        }
        outValue = it->second;
        return SecretError::Ok;
    }

    [[nodiscard]] SecretError erase(std::string_view key) override {
        if (!available) {
            return SecretError::Unavailable;
        }
        const auto it{entries_.find(std::string{key})};
        if (it == entries_.end()) {
            return SecretError::NotFound;
        }
        entries_.erase(it);
        return SecretError::Ok;
    }

private:
    std::map<std::string, std::string> entries_{};
};

std::vector<ScraperOptionDef> makeSecretSchema() {
    ScraperOptionDef pin{};
    pin.key = "pin";
    pin.label = "PIN";
    pin.type = ScraperOptionType::Secret;
    pin.defaultValue = ScraperOptionValue::makeSecret("");
    return {pin};
}

TEST(ScraperSecurityTest, SecureZeroAndStringScrubbing) {
    // nullptr and zero-length are safe no-ops.
    secureZero(nullptr, 0U);
    std::uint8_t buf[16]{};
    for (std::size_t i{0U}; i < sizeof(buf); ++i) {
        buf[i] = static_cast<std::uint8_t>(0xA5U);
    }
    secureZero(buf, 0U);
    EXPECT_EQ(buf[0U], 0xA5U);

    secureZero(buf, sizeof(buf));
    for (std::size_t i{0U}; i < sizeof(buf); ++i) {
        EXPECT_EQ(buf[i], 0U);
    }

    // SSO and heap strings.
    std::string sso{"short-key"};
    secureZeroStr(sso);
    EXPECT_TRUE(sso.empty());

    std::string heap(2048U, 'S');
    secureZeroStr(heap);
    EXPECT_TRUE(heap.empty());
}

TEST(ScraperSecurityTest, ApiKeyAndOptionValueZeroizeOnMoveAndAssign) {
    ApiKey k1{"secret-one"};
    ApiKey k2{std::move(k1)};
    EXPECT_TRUE(k1.empty());
    EXPECT_EQ(k2.raw(), "secret-one");

    ApiKey k3{"secret-three"};
    k2 = k3;
    EXPECT_EQ(k2.raw(), "secret-three");

    k2 = std::move(k3);
    EXPECT_TRUE(k3.empty());
    EXPECT_EQ(k2.raw(), "secret-three");

    ScraperOptionValue s1{ScraperOptionValue::makeSecret("pin-1234")};
    ScraperOptionValue s2{std::move(s1)};
    EXPECT_TRUE(s1.textValue.empty());
    EXPECT_EQ(s2.textValue, "pin-1234");

    ScraperOptionValue s3{ScraperOptionValue::makeSecret("pin-9999")};
    s2 = std::move(s3);
    EXPECT_TRUE(s3.textValue.empty());
    EXPECT_EQ(s2.textValue, "pin-9999");

    // Non-secret Text value remains intact on copy.
    ScraperOptionValue t1{ScraperOptionValue::makeText("hello")};
    ScraperOptionValue t2{t1};
    EXPECT_EQ(t1.textValue, "hello");
    EXPECT_EQ(t2.textValue, "hello");
}

TEST(ScraperSecurityTest, ValidateBaseUrlBlocksSsrfAndIsZeroHeap) {
    {
        tfm::test::ZeroHeapGuard guard{};
        EXPECT_EQ(validateBaseUrl(""), UrlGuardResult::Empty);
        EXPECT_EQ(validateBaseUrl("file:///etc/passwd"), UrlGuardResult::UnsupportedScheme);
        EXPECT_EQ(validateBaseUrl("ftp://example.com"), UrlGuardResult::UnsupportedScheme);
        EXPECT_EQ(validateBaseUrl("gopher://example.com"), UrlGuardResult::UnsupportedScheme);
        EXPECT_EQ(validateBaseUrl("https://trusted.com@127.0.0.1"),
                  UrlGuardResult::ContainsUserInfo);
        EXPECT_EQ(validateBaseUrl("http://user:pass@example.com"),
                  UrlGuardResult::ContainsUserInfo);
        EXPECT_EQ(validateBaseUrl("https://example.com:0"), UrlGuardResult::InvalidSyntax);
        EXPECT_EQ(validateBaseUrl("https://example.com:65536"), UrlGuardResult::InvalidSyntax);
        EXPECT_EQ(validateBaseUrl("https://example.com:abc"), UrlGuardResult::InvalidSyntax);
        EXPECT_EQ(validateBaseUrl("https://"), UrlGuardResult::InvalidSyntax);
        EXPECT_EQ(validateBaseUrl("https://bad host.com"), UrlGuardResult::InvalidSyntax);
        EXPECT_EQ(validateBaseUrl(std::string_view{"https://a\0b.com", 15U}),
                  UrlGuardResult::InvalidSyntax);

        // Blocked hostnames and IP ranges.
        EXPECT_EQ(validateBaseUrl("http://localhost"), UrlGuardResult::BlockedHost);
        EXPECT_EQ(validateBaseUrl("http://LOCALHOST."), UrlGuardResult::BlockedHost);
        EXPECT_EQ(validateBaseUrl("http://api.localhost:8080/v1"), UrlGuardResult::BlockedHost);
        EXPECT_EQ(validateBaseUrl("http://0.0.0.0"), UrlGuardResult::BlockedHost);
        EXPECT_EQ(validateBaseUrl("http://10.0.0.1"), UrlGuardResult::BlockedHost);
        EXPECT_EQ(validateBaseUrl("http://100.64.0.1"), UrlGuardResult::BlockedHost);
        EXPECT_EQ(validateBaseUrl("http://127.0.0.1:8080"), UrlGuardResult::BlockedHost);
        EXPECT_EQ(validateBaseUrl("http://127.255.255.254"), UrlGuardResult::BlockedHost);
        EXPECT_EQ(validateBaseUrl("http://169.254.169.254/latest/meta-data"),
                  UrlGuardResult::BlockedHost);
        EXPECT_EQ(validateBaseUrl("http://172.16.0.1"), UrlGuardResult::BlockedHost);
        EXPECT_EQ(validateBaseUrl("http://172.31.255.255"), UrlGuardResult::BlockedHost);
        EXPECT_EQ(validateBaseUrl("http://192.168.1.1"), UrlGuardResult::BlockedHost);
        EXPECT_EQ(validateBaseUrl("http://224.0.0.1"), UrlGuardResult::BlockedHost);
        EXPECT_EQ(validateBaseUrl("http://240.0.0.1"), UrlGuardResult::BlockedHost);
        EXPECT_EQ(validateBaseUrl("http://[::]"), UrlGuardResult::BlockedHost);
        EXPECT_EQ(validateBaseUrl("http://[::1]:8080"), UrlGuardResult::BlockedHost);
        EXPECT_EQ(validateBaseUrl("http://[fc00::1]"), UrlGuardResult::BlockedHost);
        EXPECT_EQ(validateBaseUrl("http://[fd12::1]"), UrlGuardResult::BlockedHost);
        EXPECT_EQ(validateBaseUrl("http://[fe80::1]"), UrlGuardResult::BlockedHost);
        EXPECT_EQ(validateBaseUrl("http://[::ffff:127.0.0.1]"), UrlGuardResult::BlockedHost);
        EXPECT_EQ(validateBaseUrl("http://[::FFFF:169.254.169.254]"), UrlGuardResult::BlockedHost);

        // Allowed public hosts and IP boundaries.
        EXPECT_EQ(validateBaseUrl("https://api.themoviedb.org/3"), UrlGuardResult::Ok);
        EXPECT_EQ(validateBaseUrl("http://172.32.0.1"), UrlGuardResult::Ok);
        EXPECT_EQ(validateBaseUrl("http://100.63.255.254"), UrlGuardResult::Ok);
        EXPECT_EQ(validateBaseUrl("http://100.128.0.1"), UrlGuardResult::Ok);
        EXPECT_EQ(validateBaseUrl("http://8.8.8.8:443"), UrlGuardResult::Ok);
        EXPECT_EQ(validateBaseUrl("http://[::ffff:8.8.8.8]"), UrlGuardResult::Ok);
        EXPECT_EQ(validateBaseUrl("https://[2606:4700:4700::1111]/v1"), UrlGuardResult::Ok);

        // Opt-in allows private/loopback while still blocking schemes and userinfo.
        EXPECT_EQ(validateBaseUrl("http://127.0.0.1:8080/v1", true), UrlGuardResult::Ok);
        EXPECT_EQ(validateBaseUrl("http://192.168.1.10/api", true), UrlGuardResult::Ok);
        EXPECT_EQ(validateBaseUrl("file:///etc/passwd", true), UrlGuardResult::UnsupportedScheme);
        EXPECT_EQ(validateBaseUrl("https://u:p@127.0.0.1", true),
                  UrlGuardResult::ContainsUserInfo);

        if (tfm::test::ZeroHeapGuard::isSupported()) {
            EXPECT_EQ(guard.allocCount(), 0U);
        }
    }
}

TEST(ScraperSecurityTest, ConfigStoreEnforcesSsrfAndPrivateMode) {
    const auto schema{makeSecretSchema()};
    tfm::test::MockFileSystem fs{};
    ScraperConfigStore store{"/cfg/scrapers"};

    // SSRF baseUrl rejected on save() and fromJson().
    ScraperConfig ssrf{ScraperConfigStore::defaultsFor("tmdb", schema)};
    ssrf.baseUrl = "http://169.254.169.254/latest/meta-data";
    EXPECT_EQ(store.save(fs, schema, ssrf), tfm::file::FileError::InvalidPath);

    ScraperConfig parsed{};
    EXPECT_FALSE(ScraperConfigStore::fromJson(
        R"({"version":1,"providerId":"tmdb","baseUrl":"http://127.0.0.1:9000","timeoutMs":5000})",
        "tmdb", schema, parsed));

    // Explicit opt-in permits private baseUrl and round-trips flag.
    ssrf.baseUrl = "http://127.0.0.1:9000";
    ssrf.allowPrivateBaseUrl = true;
    ASSERT_EQ(store.save(fs, schema, ssrf), tfm::file::FileError::Ok);
    EXPECT_EQ(fs.privateModeCount(), 0U); // no plaintext secret present

    ASSERT_EQ(store.load(fs, "tmdb", schema, parsed), tfm::file::FileError::Ok);
    EXPECT_TRUE(parsed.allowPrivateBaseUrl);
    EXPECT_EQ(parsed.baseUrl, "http://127.0.0.1:9000");

    // Plaintext apiKey triggers setPrivateMode().
    ScraperConfig withKey{ScraperConfigStore::defaultsFor("tmdb", schema)};
    withKey.apiKey = ApiKey{"plain-key"};
    ASSERT_EQ(store.save(fs, schema, withKey), tfm::file::FileError::Ok);
    EXPECT_EQ(fs.privateModeCount(), 1U);

    // Plaintext Secret option (with empty apiKey) triggers setPrivateMode().
    ScraperConfig withPin{ScraperConfigStore::defaultsFor("tmdb", schema)};
    withPin.options["pin"] = ScraperOptionValue::makeSecret("1234");
    ASSERT_EQ(store.save(fs, schema, withPin), tfm::file::FileError::Ok);
    EXPECT_EQ(fs.privateModeCount(), 2U);

    // Fault injection: setPrivateMode failure fails closed.
    fs.setNextPrivateModeError(tfm::file::FileError::PermissionDenied);
    EXPECT_EQ(store.save(fs, schema, withKey), tfm::file::FileError::PermissionDenied);

    // Active ISecretStore offloads secrets -> setPrivateMode() is skipped.
    MemorySecretStore keychain{};
    store.setSecretStore(&keychain);
    ASSERT_EQ(store.save(fs, schema, withKey), tfm::file::FileError::Ok);
    EXPECT_EQ(fs.privateModeCount(), 2U);
}

#if !defined(_WIN32)
TEST(ScraperSecurityTest, LocalFileSystemSetsPosix0600Mode) {
    tfm::file::LocalFileSystem localFs{};
    const std::string tmpPath{
        "/tmp/tfm_sec_test_" + std::to_string(static_cast<std::uint64_t>(::getpid())) + ".json"};
    const std::vector<std::uint8_t> data{'{', '}'};
    ASSERT_EQ(localFs.writeAtomic(tmpPath, data), tfm::file::FileError::Ok);
    ASSERT_EQ(::chmod(tmpPath.c_str(), 0644), 0);

    ASSERT_EQ(localFs.setPrivateMode(tmpPath), tfm::file::FileError::Ok);
    struct stat st{};
    ASSERT_EQ(::stat(tmpPath.c_str(), &st), 0);
    EXPECT_EQ(st.st_mode & 0777, 0600);

    EXPECT_EQ(localFs.setPrivateMode("/tmp/tfm_nonexistent_sec_999999.json"),
              tfm::file::FileError::NotFound);
    EXPECT_EQ(localFs.setPrivateMode(std::string_view{"/tmp/a\0b", 8U}),
              tfm::file::FileError::InvalidPath);
    static_cast<void>(::unlink(tmpPath.c_str()));
}
#endif

} // namespace
} // namespace tfm::scraper
