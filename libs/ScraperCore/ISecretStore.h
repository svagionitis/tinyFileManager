/// @file ISecretStore.h
/// @brief Zero-Qt optional OS keychain seam for storing scraper credentials off-disk.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>

namespace tfm::scraper {

/// @enum SecretError
/// @brief Status codes returned by ISecretStore operations.
enum class SecretError : std::uint8_t {
    Ok = 0U,     ///< Operation succeeded.
    NotFound,    ///< Requested secret key does not exist.
    Unavailable, ///< OS keychain backend is unavailable or disabled.
    InvalidKey,  ///< Key failed ASCII/length/traversal validation.
    IoError      ///< Underlying keychain read/write/delete failed.
};

/// @brief Maximum permitted length of an ISecretStore key.
inline constexpr std::size_t kMaxSecretKeyLen{128U};

/// @brief Sentinel stored in JSON when a secret value lives in ISecretStore.
inline constexpr std::string_view kKeychainSentinel{"__keychain__"};

/// @brief Validate an ISecretStore key (ASCII [a-zA-Z0-9_.-], length 1..128, no "..").
[[nodiscard]] inline bool isValidSecretKey(std::string_view key) noexcept {
    if (key.empty() || (key.size() > kMaxSecretKeyLen)) {
        return false;
    }
    char prev{'\0'};
    for (const char ch : key) {
        const bool isAlpha{(ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')};
        const bool isDigit{ch >= '0' && ch <= '9'};
        const bool isSym{(ch == '_') || (ch == '.') || (ch == '-')};
        if (!isAlpha && !isDigit && !isSym) {
            return false;
        }
        if ((prev == '.') && (ch == '.')) {
            return false;
        }
        prev = ch;
    }
    return true;
}

/// @class ISecretStore
/// @brief Abstract credential store seam (Win32 CredMan, Linux libsecret, or test fake).
class ISecretStore {
public:
    /// @brief Virtual destructor for polymorphic ownership.
    virtual ~ISecretStore() = default;

    /// @brief Return true if the backing keychain is usable on this host.
    [[nodiscard]] virtual bool isAvailable() const noexcept = 0;

    /// @brief Read the secret stored under key into outValue.
    [[nodiscard]] virtual SecretError get(std::string_view key,
                                          std::string& outValue) const = 0;

    /// @brief Store value under key, replacing any previous entry.
    [[nodiscard]] virtual SecretError set(std::string_view key,
                                          std::string_view value) = 0;

    /// @brief Delete the secret stored under key (NotFound if absent).
    [[nodiscard]] virtual SecretError erase(std::string_view key) = 0;
};

/// @class NullSecretStore
/// @brief Default no-op store reporting Unavailable for all operations.
class NullSecretStore final : public ISecretStore {
public:
    [[nodiscard]] bool isAvailable() const noexcept override { return false; }

    [[nodiscard]] SecretError get(std::string_view, std::string& outValue) const override {
        outValue.clear();
        return SecretError::Unavailable;
    }

    [[nodiscard]] SecretError set(std::string_view, std::string_view) override {
        return SecretError::Unavailable;
    }

    [[nodiscard]] SecretError erase(std::string_view) override {
        return SecretError::Unavailable;
    }
};

} // namespace tfm::scraper
