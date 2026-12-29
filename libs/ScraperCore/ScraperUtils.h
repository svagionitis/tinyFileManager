/// @file ScraperUtils.h
/// @brief Shared URL encoding, match scoring, HTTP error mapping, and bounded JSON-LD extraction.
#pragma once

#include <cstdint>

#include <optional>
#include <string>
#include <string_view>

#include "IHttpClient.h"
#include "MediaValueObjects.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

class RateLimiter;
class ResponseCache;

/// @brief Percent-encode a UTF-8 query parameter safely without <cctype>.
/// @param[in] raw Raw string view.
/// @return Percent-encoded ASCII query string.
[[nodiscard]] std::string urlEncode(std::string_view raw);

/// @brief Parse an HTTP Retry-After delta-seconds header into clamped milliseconds [1000, 300000].
/// @param[in] headerVal Raw header value (whitespace trimmed).
/// @param[in] fallbackMs Value returned on empty, negative, non-numeric, or overflow input.
/// @return Cooldown duration in milliseconds.
[[nodiscard]] std::uint32_t parseRetryAfterMs(std::string_view headerVal,
                                              std::uint32_t fallbackMs = 10000U) noexcept;

/// @brief Map an HTTP transport result and status code into a ScraperError.
/// @param[in] transportOk True if IHttpClient::get() completed an HTTP exchange.
/// @param[in] statusCode HTTP status code (0 on transport failure).
/// @return Mapped ScraperError.
[[nodiscard]] ScraperError mapHttpStatus(bool transportOk, std::uint16_t statusCode) noexcept;

/// @brief Execute a rate-limited, optionally cached HTTP GET request.
/// @param[in,out] http HTTP client seam.
/// @param[in] providerId Provider slug for rate limiting.
/// @param[in] req Outbound HTTP request.
/// @param[in] cacheKey Sanitized cache key (must not contain raw API keys).
/// @param[in,out] limiter Optional rate limiter (may be nullptr).
/// @param[in,out] cache Optional response cache (may be nullptr).
/// @param[out] outBody Populated response body on ScraperError::Ok.
/// @return ScraperError::Ok or mapped failure code.
[[nodiscard]] ScraperError fetchCachedGet(IHttpClient& http,
                                          std::string_view providerId,
                                          const HttpRequest& req,
                                          std::string_view cacheKey,
                                          RateLimiter* limiter,
                                          ResponseCache* cache,
                                          std::string& outBody);

/// @brief Compute a deterministic MatchScore in [0.0f, 1.0f] from query/candidate title & year.
/// @param[in] queryTitle Searched title.
/// @param[in] queryYear Optional searched release year.
/// @param[in] candTitle Candidate title.
/// @param[in] candYear Optional candidate release year.
/// @return Validated MatchScore.
[[nodiscard]] MatchScore computeMatchScore(std::string_view queryTitle,
                                           std::optional<tfm::media::ReleaseYear> queryYear,
                                           std::string_view candTitle,
                                           std::optional<tfm::media::ReleaseYear> candYear) noexcept;

/// @brief Parse a leading 4-digit release year from a date string (e.g. "1999-03-31").
/// @param[in] dateStr Date string view.
/// @return Validated ReleaseYear if present and in bounds; std::nullopt otherwise.
[[nodiscard]] std::optional<tfm::media::ReleaseYear> parseYearPrefix(std::string_view dateStr) noexcept;

/// @enum UrlGuardResult
/// @brief Validation outcome for custom scraper baseUrl / outbound HTTP targets.
enum class UrlGuardResult : std::uint8_t {
    Ok = 0U,
    Empty,
    InvalidSyntax,
    UnsupportedScheme,
    ContainsUserInfo,
    BlockedHost
};

/// @brief Validate an HTTP(S) baseUrl against SSRF vectors (zero-heap, noexcept).
/// @param[in] url Candidate base URL.
/// @param[in] allowPrivate If true, permit loopback, link-local, and private IP ranges.
/// @return UrlGuardResult::Ok if allowed; specific rejection reason otherwise.
[[nodiscard]] UrlGuardResult validateBaseUrl(std::string_view url,
                                             bool allowPrivate = false) noexcept;

/// @brief Extract the first <script type="application/ld+json">...</script> body without std::regex.
/// @param[in] html Raw HTML payload.
/// @param[out] outJson Extracted JSON-LD slice on success.
/// @return True if a JSON-LD block was found; false otherwise.
[[nodiscard]] bool extractJsonLd(std::string_view html, std::string_view& outJson) noexcept;

} // namespace tfm::scraper
