/// @file MediaServerRefresh.h
/// @brief Zero-Qt Jellyfin, Emby, and Plex library refresh HTTP client.
#pragma once

#include <cstdint>

#include <string>
#include <string_view>

namespace tfm::scraper {

class IHttpClient;

/// @enum MediaServerKind
/// @brief Supported remote media server refresh backends.
enum class MediaServerKind : std::uint8_t {
    Jellyfin = 0U, ///< POST <baseUrl>/Library/Refresh (X-Emby-Token)
    Emby,          ///< POST <baseUrl>/emby/Library/Refresh (X-Emby-Token)
    Plex           ///< GET <baseUrl>/library/sections/<id|all>/refresh (X-Plex-Token)
};

/// @enum ServerRefreshError
/// @brief Error codes returned by MediaServerRefresh::refresh().
enum class ServerRefreshError : std::uint8_t {
    Ok = 0U,        ///< Server accepted refresh trigger (HTTP 2xx).
    InvalidConfig,  ///< Bad URL scheme, empty host, CRLF/control chars, or invalid section ID.
    TransportError, ///< IHttpClient call failed or timed out.
    AuthFailed,     ///< HTTP 401 or 403.
    HttpError       ///< Other non-2xx HTTP status code.
};

/// @struct MediaServerConfig
/// @brief Connection settings for a Jellyfin, Emby, or Plex server refresh trigger.
struct MediaServerConfig final {
    MediaServerKind kind{MediaServerKind::Jellyfin};
    std::string baseUrl{};          ///< Server origin (e.g. "http://127.0.0.1:8096").
    std::string apiKey{};           ///< API key / X-Plex-Token (header-only, never logged).
    std::string plexSectionId{};    ///< Optional Plex numeric section ID (empty -> "all").
    std::uint32_t timeoutMs{10000U}; ///< HTTP request timeout in milliseconds.
};

/// @struct ServerRefreshResult
/// @brief Outcome of MediaServerRefresh::refresh() with redacted diagnostic text.
struct ServerRefreshResult final {
    ServerRefreshError error{ServerRefreshError::Ok};
    std::uint16_t statusCode{0U};
    std::string detail{}; ///< Redacted message (never contains apiKey).
};

/// @class MediaServerRefresh
/// @brief Sends safe, header-authenticated library refresh requests to Jellyfin, Emby, or Plex.
class MediaServerRefresh final {
public:
    /// @brief Validate URL scheme (http/https), control chars, and Plex section ID digits.
    [[nodiscard]] static bool validateConfig(const MediaServerConfig& cfg) noexcept;

    /// @brief Parse server kind slug ("jellyfin", "emby", "plex") case-insensitively.
    [[nodiscard]] static bool parseKind(std::string_view slug, MediaServerKind& outKind) noexcept;

    /// @brief Return canonical lowercase slug for a MediaServerKind.
    [[nodiscard]] static std::string_view kindSlug(MediaServerKind kind) noexcept;

    /// @brief Trigger a remote library refresh over the supplied IHttpClient seam.
    [[nodiscard]] static ServerRefreshResult refresh(IHttpClient& http,
                                                     const MediaServerConfig& cfg);
};

} // namespace tfm::scraper
