/// @file KodiRpcClient.h
/// @brief Zero-Qt Kodi JSON-RPC 2.0 client (ping, scan, clean, watched-state sync).
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "MediaEntities.h"

namespace tfm::scraper {

class IHttpClient;

/// @enum KodiRpcError
/// @brief Error codes returned by KodiRpcClient operations.
enum class KodiRpcError : std::uint8_t {
    Ok = 0U,        ///< Operation succeeded.
    InvalidConfig,  ///< Invalid URL scheme, empty host, or control chars in config.
    TransportError, ///< IHttpClient::post() failed or timed out.
    AuthFailed,     ///< HTTP 401 or 403 returned by Kodi server.
    HttpError,      ///< Other non-2xx HTTP status code.
    ParseError,     ///< Malformed JSON, wrong jsonrpc version, or oversized payload.
    RpcError        ///< Server returned a JSON-RPC "error" object.
};

/// @enum KodiSyncPolicy
/// @brief Direction policy for synchronizing Movie watched status with Kodi.
enum class KodiSyncPolicy : std::uint8_t {
    PushLocal = 0U, ///< Push local watched/playCount to Kodi.
    PullRemote,     ///< Pull Kodi playCount/watched into local Movie entities.
    TwoWayMax       ///< Keep max(local, remote) playCount and OR watched flags.
};

/// @struct KodiRpcConfig
/// @brief Connection settings for a Kodi JSON-RPC 2.0 HTTP endpoint.
struct KodiRpcConfig final {
    std::string baseUrl{};          ///< Base server URL (e.g. "http://127.0.0.1:8080").
    std::string username{};         ///< Optional HTTP Basic Auth username.
    std::string password{};         ///< Optional HTTP Basic Auth password (never logged).
    std::uint32_t timeoutMs{10000U}; ///< HTTP request timeout in milliseconds.
};

/// @struct KodiMovieEntry
/// @brief Minimal movie record returned by VideoLibrary.GetMovies.
struct KodiMovieEntry final {
    std::int64_t movieId{0};
    std::string title{};
    std::string imdbId{};
    std::string tmdbId{};
    std::uint32_t playCount{0U};
    std::uint16_t year{0U};
};

/// @struct KodiRpcResult
/// @brief Outcome of a single Kodi JSON-RPC 2.0 call.
struct KodiRpcResult final {
    KodiRpcError error{KodiRpcError::Ok};
    std::int64_t rpcErrorCode{0};
    std::string detail{}; ///< Redacted diagnostic message (never contains credentials).
};

/// @struct KodiSyncReport
/// @brief Summary of a Movie watched-state sync against Kodi.
struct KodiSyncReport final {
    KodiRpcError error{KodiRpcError::Ok};
    std::size_t matched{0U};
    std::size_t pushed{0U};
    std::size_t pulled{0U};
    std::size_t failed{0U};
    std::string detail{};
};

/// @class KodiRpcClient
/// @brief Bounded JSON-RPC 2.0 client over IHttpClient for Kodi library automation.
class KodiRpcClient final {
public:
    static constexpr std::size_t kMaxResponseBytes{4U * 1024U * 1024U};

    /// @brief Validate KodiRpcConfig baseUrl (http/https only, no CRLF/control chars).
    [[nodiscard]] static bool validateConfig(const KodiRpcConfig& cfg) noexcept;

    /// @brief Construct a KodiRpcClient bound to an HTTP seam and config.
    KodiRpcClient(IHttpClient& http, KodiRpcConfig cfg);

    /// @brief Verify connectivity via JSONRPC.Ping (expects result == "pong").
    [[nodiscard]] KodiRpcResult ping() const;

    /// @brief Trigger VideoLibrary.Scan (optional directory path).
    [[nodiscard]] KodiRpcResult scanVideo(std::string_view directory = {}) const;

    /// @brief Trigger AudioLibrary.Scan (optional directory path).
    [[nodiscard]] KodiRpcResult scanAudio(std::string_view directory = {}) const;

    /// @brief Trigger VideoLibrary.Clean.
    [[nodiscard]] KodiRpcResult cleanVideo() const;

    /// @brief Trigger AudioLibrary.Clean.
    [[nodiscard]] KodiRpcResult cleanAudio() const;

    /// @brief Fetch movie IDs, uniqueids, and playcounts via VideoLibrary.GetMovies.
    [[nodiscard]] KodiRpcResult getMovies(std::vector<KodiMovieEntry>& outMovies) const;

    /// @brief Update a Kodi movie's playcount via VideoLibrary.SetMovieDetails.
    [[nodiscard]] KodiRpcResult setMovieWatched(std::int64_t movieId,
                                                std::uint32_t playCount) const;

    /// @brief Synchronize watched state between local Movie entities and Kodi.
    [[nodiscard]] KodiSyncReport syncMovieWatched(std::vector<tfm::media::Movie>& movies,
                                                  KodiSyncPolicy policy,
                                                  bool dryRun = false) const;

private:
    [[nodiscard]] std::string endpointUrl() const;
    [[nodiscard]] std::string escapeJson(std::string_view raw) const;
    [[nodiscard]] KodiRpcResult callRpc(std::string_view method,
                                        std::string_view paramsJson,
                                        std::string& outBody) const;

    IHttpClient& http_;
    KodiRpcConfig cfg_{};
};

} // namespace tfm::scraper
