/// @file HttpClientConfig.h
/// @brief Configuration, redacted log event, and factory for production IHttpClient drivers.
#pragma once

#include <cstddef>
#include <cstdint>

#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "IHttpClient.h"

namespace tfm::scraper {

/// @struct HttpLogEvent
/// @brief Redacted HTTP request diagnostic emitted after completion (never contains secrets).
struct HttpLogEvent final {
    std::string_view method{};      ///< HTTP method ("GET" or "POST").
    std::string_view host{};        ///< Target host only (no path, query string, or credentials).
    std::uint16_t statusCode{0U};   ///< HTTP status code (0 indicates transport/guard failure).
    std::uint32_t elapsedMs{0U};    ///< Elapsed wall-clock duration in milliseconds.
    std::size_t bodyBytes{0U};      ///< Received response body byte count.
    std::string_view error{};       ///< Short static reason on failure (empty on success).
};

/// @struct HttpClientConfig
/// @brief Runtime policy and safety limits for concrete IHttpClient backends.
struct HttpClientConfig final {
    std::string userAgent{"tinyFileManager/0.1"};
    std::string caBundlePath{};                        ///< Optional custom CA bundle path.
    std::uint32_t maxRedirects{5U};                    ///< Max 3xx hops (clamped to <= 10).
    std::uint32_t defaultTimeoutMs{10000U};            ///< Fallback timeout when req.timeoutMs == 0.
    std::size_t hardMaxBodyBytes{64U * 1024U * 1024U}; ///< Absolute body ceiling (64 MiB).
    bool allowPrivateTargets{false};                   ///< True only for LAN servers (Kodi/Jellyfin).
    bool verifyTls{true};                              ///< Always true in production.
    std::function<void(const HttpLogEvent&)> onLog{};  ///< Optional redacted log callback.
};

/// @brief Create the platform HTTP/TLS client (libcurl if enabled, else WinHTTP on Windows).
/// @param[in] config Transport and SSRF policy configuration.
/// @return Concrete IHttpClient instance, or nullptr when no backend is compiled in.
[[nodiscard]] std::unique_ptr<IHttpClient> makeHttpClient(const HttpClientConfig& config);

/// @brief Report whether a live HTTP/TLS backend was compiled into this binary.
[[nodiscard]] bool hasHttpBackend() noexcept;

} // namespace tfm::scraper
