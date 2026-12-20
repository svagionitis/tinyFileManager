/// @file TraktAuth.h
/// @brief Zero-Qt Trakt.tv v2 OAuth 2.0 Device Flow client and secure token store.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>

#include "FileTypes.h"
#include "IFileSystem.h"
#include "IHttpClient.h"

namespace tfm::scraper {

/// @enum TraktAuthStatus
/// @brief Status codes returned by Trakt.tv OAuth 2.0 device flow and token operations.
enum class TraktAuthStatus : std::uint8_t {
    Ok = 0U,             ///< Request succeeded / user authorized.
    Pending,             ///< HTTP 400: user has not yet entered the device code.
    SlowDown,            ///< HTTP 429: polling too fast; back off interval.
    Expired,             ///< HTTP 410: device code or token expired.
    Denied,              ///< HTTP 418: user explicitly denied authorization.
    AlreadyUsed,         ///< HTTP 409: device code was already redeemed.
    InvalidCode,         ///< HTTP 404: unknown device code.
    InvalidCredentials,  ///< Missing client ID/secret or HTTP 401 unauthorized.
    NetworkError,        ///< Transport/timeout error or unexpected HTTP 5xx.
    ParseError           ///< Malformed JSON response body.
};

/// @struct TraktCredentials
/// @brief Application OAuth credentials for Trakt.tv v2 API.
struct TraktCredentials final {
    std::string clientId{};
    std::string clientSecret{};
    std::string apiBaseUrl{"https://api.trakt.tv"};
};

/// @struct TraktDeviceCode
/// @brief Device authorization challenge returned by POST /oauth/device/code.
struct TraktDeviceCode final {
    std::string deviceCode{};
    std::string userCode{};
    std::string verificationUrl{};
    std::uint32_t expiresInSec{600U};
    std::uint32_t intervalSec{5U};
};

/// @struct TraktTokenSet
/// @brief Persisted OAuth bearer and refresh tokens for Trakt.tv.
struct TraktTokenSet final {
    std::string accessToken{};
    std::string refreshToken{};
    std::int64_t createdAtSec{0};
    std::uint32_t expiresInSec{0U};

    /// @brief True when a non-empty accessToken is present (zero-heap, noexcept).
    [[nodiscard]] bool isValid() const noexcept { return !accessToken.empty(); }

    /// @brief Check whether accessToken is expired at nowSec (zero-heap, noexcept).
    [[nodiscard]] bool isExpired(std::int64_t nowSec) const noexcept;

    /// @brief Check whether accessToken should be refreshed within marginSec (zero-heap, noexcept).
    [[nodiscard]] bool needsRefresh(std::int64_t nowSec,
                                    std::uint32_t marginSec = 300U) const noexcept;

    /// @brief Mask all but the last 4 characters of a secret token for safe logging.
    [[nodiscard]] static std::string redactToken(std::string_view token);
};

/// @class TraktAuthStore
/// @brief Atomic JSON persistence for `<dataDir>/trakt_auth.json` (<= 16 KiB).
class TraktAuthStore final {
public:
    static constexpr std::uint32_t kCurrentVersion{1U};
    static constexpr std::size_t kMaxAuthBytes{16U * 1024U};

    /// @brief Serialize credentials and token set to formatted UTF-8 JSON.
    [[nodiscard]] static std::string toJson(const TraktCredentials& creds,
                                            const TraktTokenSet& tokens);

    /// @brief Parse credentials and token set from UTF-8 JSON with strict bounds.
    [[nodiscard]] static bool fromJson(std::string_view jsonText,
                                       TraktCredentials& outCreds,
                                       TraktTokenSet& outTokens);

    /// @brief Load Trakt auth file (missing file returns Ok with empty tokens).
    [[nodiscard]] static tfm::file::FileError load(const tfm::file::IFileSystem& fs,
                                                   std::string_view filePath,
                                                   TraktCredentials& outCreds,
                                                   TraktTokenSet& outTokens);

    /// @brief Atomically persist Trakt auth file via IFileSystem::writeAtomic().
    [[nodiscard]] static tfm::file::FileError save(tfm::file::IFileSystem& fs,
                                                   std::string_view filePath,
                                                   const TraktCredentials& creds,
                                                   const TraktTokenSet& tokens);

    /// @brief Remove stored Trakt auth file if present.
    [[nodiscard]] static tfm::file::FileError clear(tfm::file::IFileSystem& fs,
                                                    std::string_view filePath);
};

/// @class TraktAuthClient
/// @brief Executes Trakt.tv OAuth 2.0 Device Flow, refresh, and revocation over IHttpClient.
class TraktAuthClient final {
public:
    /// @brief Construct a TraktAuthClient bound to an injectable IHttpClient seam.
    explicit TraktAuthClient(IHttpClient& http) noexcept;

    /// @brief Return canonical ASCII slug for a TraktAuthStatus (zero-heap, noexcept).
    [[nodiscard]] static std::string_view statusSlug(TraktAuthStatus status) noexcept;

    /// @brief Request a new OAuth device code (`POST /oauth/device/code`).
    [[nodiscard]] TraktAuthStatus requestDeviceCode(const TraktCredentials& creds,
                                                    TraktDeviceCode& outCode) const;

    /// @brief Poll for token approval (`POST /oauth/device/token`).
    [[nodiscard]] TraktAuthStatus pollDeviceToken(const TraktCredentials& creds,
                                                  std::string_view deviceCode,
                                                  TraktTokenSet& outTokens) const;

    /// @brief Refresh an expiring access token (`POST /oauth/token`).
    [[nodiscard]] TraktAuthStatus refreshAccessToken(const TraktCredentials& creds,
                                                     const TraktTokenSet& current,
                                                     TraktTokenSet& outTokens) const;

    /// @brief Revoke an access token (`POST /oauth/revoke`).
    [[nodiscard]] TraktAuthStatus revokeToken(const TraktCredentials& creds,
                                              std::string_view accessToken) const;

private:
    IHttpClient& http_;
};

} // namespace tfm::scraper
