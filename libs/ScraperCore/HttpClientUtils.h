/// @file HttpClientUtils.h
/// @brief Shared URL parsing, header sanitization, DNS/IP SSRF guards, and redirect helpers.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tfm::scraper {

/// @struct ParsedHttpUrl
/// @brief Decomposed HTTP(S) URL components (host has IPv6 brackets stripped).
struct ParsedHttpUrl final {
    std::string scheme{};       ///< Lowercase "http" or "https".
    std::string host{};         ///< Hostname or IP literal (no brackets).
    std::uint16_t port{0U};     ///< Effective port (80 for http, 443 for https if omitted).
    std::string pathQuery{};    ///< Path + optional "?query" (fragment stripped), starts with '/'.
    bool isIpv6{false};         ///< True if host came from "[...]" IPv6 literal.
};

/// @brief Check whether text contains CR ('\r'), LF ('\n'), or NUL ('\0') (zero-heap, noexcept).
[[nodiscard]] bool hasCrlfOrNul(std::string_view text) noexcept;

/// @brief Return true for sensitive headers that must be stripped on cross-origin redirects.
[[nodiscard]] bool isSensitiveHeader(std::string_view name) noexcept;

/// @brief Clamp request timeout into [500, 120000] ms (zero-heap, noexcept).
[[nodiscard]] std::uint32_t clampTimeoutMs(std::uint32_t timeoutMs,
                                           std::uint32_t fallbackMs = 10000U) noexcept;

/// @brief Parse an HTTP(S) URL into scheme, host, port, and path/query (rejects userinfo/control).
[[nodiscard]] bool parseHttpUrl(std::string_view url, ParsedHttpUrl& out);

/// @brief Return true if two URLs share scheme, lowercased host, and effective port.
[[nodiscard]] bool isSameOrigin(const ParsedHttpUrl& a, const ParsedHttpUrl& b) noexcept;

/// @brief Resolve a 3xx Location header against baseUrl and validate safety invariants.
/// @param[in] base Current parsed URL.
/// @param[in] location Raw Location header value.
/// @param[out] outUrl Resolved absolute HTTP(S) URL.
/// @return True if valid and not a scheme downgrade (https -> http).
[[nodiscard]] bool resolveRedirectUrl(const ParsedHttpUrl& base,
                                      std::string_view location,
                                      std::string& outUrl);

/// @brief Filter sensitive headers in-place when crossing origin boundaries.
void stripSensitiveHeaders(std::vector<std::pair<std::string, std::string>>& headers);

/// @brief Return true if a 4-byte IPv4 address is loopback, private, link-local, or reserved.
[[nodiscard]] bool isBlockedIpv4Bytes(const std::uint8_t ip[4]) noexcept;

/// @brief Return true if a 16-byte IPv6 address (incl. v4-mapped) is blocked for SSRF.
[[nodiscard]] bool isBlockedIpv6Bytes(const std::uint8_t ip[16]) noexcept;

/// @brief Parse an HTTP numeric IPv4 or IPv6 literal and check SSRF blocking (zero-heap, noexcept).
/// @return True if literal is a valid IP address AND is blocked; false if allowed or not an IP.
[[nodiscard]] bool isBlockedIpLiteral(std::string_view ipText) noexcept;

/// @brief Resolve hostname via getaddrinfo() and return allowed numeric IP strings.
/// @param[in] host Hostname or IP literal (no brackets).
/// @param[in] port Target TCP port.
/// @param[in] allowPrivate If false, rejects the host when ANY resolved address is blocked.
/// @param[out] outIps Numeric IP strings (IPv4 or IPv6) ready for IP pinning.
/// @return True if resolution succeeded and passed SSRF policy.
[[nodiscard]] bool resolveAllowedIps(std::string_view host,
                                     std::uint16_t port,
                                     bool allowPrivate,
                                     std::vector<std::string>& outIps);

/// @brief Parse a single HTTP response header line for "Retry-After: <seconds>".
/// @param[in] headerLine Raw header line (with or without trailing CRLF).
/// @param[out] outSec Parsed seconds clamped to [1, 300] when header matches.
/// @return True if line was a valid Retry-After header with delta-seconds.
[[nodiscard]] bool parseRetryAfterLine(std::string_view headerLine,
                                       std::uint32_t& outSec) noexcept;

/// @brief Validate and check whether a header pair is safe to send (no CR/LF/NUL, non-empty name).
[[nodiscard]] bool isValidHeaderPair(std::string_view name, std::string_view value) noexcept;

} // namespace tfm::scraper
