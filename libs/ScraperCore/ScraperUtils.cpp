/// @file ScraperUtils.cpp
/// @brief Implementation of shared ScraperCore URL, HTTP, scoring, and JSON-LD utilities.
#include "ScraperUtils.h"

#include <cstddef>
#include <cstdint>

#include <optional>
#include <string>
#include <string_view>

#include "AsciiUtils.h"
#include "IHttpClient.h"
#include "MediaValueObjects.h"
#include "RateLimiter.h"
#include "ResponseCache.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

namespace {

bool isUnreservedUrlChar(char ch) noexcept {
    return tfm::file::isAsciiAlpha(ch) || tfm::file::isAsciiDigit(ch) ||
           (ch == '-') || (ch == '_') || (ch == '.') || (ch == '~');
}

std::size_t findIgnoreCase(std::string_view haystack,
                           std::string_view needle,
                           std::size_t startPos) noexcept {
    if (needle.empty() || startPos >= haystack.size() || needle.size() > (haystack.size() - startPos)) {
        return std::string_view::npos;
    }
    const std::size_t limit{haystack.size() - needle.size()};
    for (std::size_t idx{startPos}; idx <= limit; ++idx) {
        if (tfm::file::equalsIgnoreCase(haystack.substr(idx, needle.size()), needle)) {
            return idx;
        }
    }
    return std::string_view::npos;
}

} // namespace

std::string urlEncode(std::string_view raw) {
    static constexpr char kHex[16]{
        '0', '1', '2', '3', '4', '5', '6', '7',
        '8', '9', 'A', 'B', 'C', 'D', 'E', 'F'
    };

    std::string out{};
    out.reserve(raw.size());
    for (char ch : raw) {
        if (isUnreservedUrlChar(ch)) {
            out.push_back(ch);
        } else {
            const std::uint8_t byte{static_cast<std::uint8_t>(ch)};
            out.push_back('%');
            out.push_back(kHex[(byte >> 4U) & 0x0FU]);
            out.push_back(kHex[byte & 0x0FU]);
        }
    }
    return out;
}

ScraperError mapHttpStatus(bool transportOk, std::uint16_t statusCode) noexcept {
    if (!transportOk || statusCode == 0U) {
        return ScraperError::NetworkError;
    }
    if (statusCode >= 200U && statusCode < 300U) {
        return ScraperError::Ok;
    }
    if (statusCode == 401U || statusCode == 403U) {
        return ScraperError::Unauthorized;
    }
    if (statusCode == 404U) {
        return ScraperError::NotFound;
    }
    if (statusCode == 429U) {
        return ScraperError::RateLimited;
    }
    return ScraperError::NetworkError;
}

std::uint32_t parseRetryAfterMs(std::string_view headerVal,
                                std::uint32_t fallbackMs) noexcept {
    constexpr std::uint64_t kMinMs{1000U};
    constexpr std::uint64_t kMaxMs{300000U};
    constexpr std::uint64_t kMaxSec{300U};

    const std::string_view trimmed{tfm::file::trimAscii(headerVal)};
    if (trimmed.empty()) {
        return fallbackMs;
    }

    std::uint64_t seconds{0U};
    for (const char ch : trimmed) {
        if (!tfm::file::isAsciiDigit(ch)) {
            return fallbackMs;
        }
        const std::uint64_t digit{static_cast<std::uint64_t>(ch - '0')};
        if (seconds <= kMaxSec) {
            seconds = (seconds * 10U) + digit;
        }
    }
    const std::uint64_t ms{(seconds > kMaxSec) ? kMaxMs : (seconds * 1000U)};
    if (ms < kMinMs) {
        return static_cast<std::uint32_t>(kMinMs);
    }
    if (ms > kMaxMs) {
        return static_cast<std::uint32_t>(kMaxMs);
    }
    return static_cast<std::uint32_t>(ms);
}

ScraperError fetchCachedGet(IHttpClient& http,
                            std::string_view providerId,
                            const HttpRequest& req,
                            std::string_view cacheKey,
                            RateLimiter* limiter,
                            ResponseCache* cache,
                            std::string& outBody) {
    outBody.clear();
    if (cache != nullptr && !cacheKey.empty()) {
        const CacheLookup hit{cache->lookup(cacheKey, outBody)};
        if (hit == CacheLookup::Hit) {
            return ScraperError::Ok;
        }
        if (hit == CacheLookup::NegativeHit) {
            return ScraperError::NotFound;
        }
    }

    if (limiter != nullptr && !limiter->tryAcquire(providerId)) {
        return ScraperError::RateLimited;
    }

    HttpResponse resp{};
    const bool transportOk{http.get(req, resp)};
    const ScraperError err{mapHttpStatus(transportOk, resp.statusCode)};
    if (err == ScraperError::RateLimited && limiter != nullptr) {
        constexpr std::uint32_t kMaxRetrySec{300U};
        const std::uint32_t sec{(resp.retryAfterSec > kMaxRetrySec)
                                    ? kMaxRetrySec
                                    : resp.retryAfterSec};
        const std::uint32_t cooldownMs{(sec > 0U) ? (sec * 1000U) : 1000U};
        limiter->notifyRateLimited(providerId, cooldownMs);
        return err;
    }
    if (err == ScraperError::NotFound) {
        if (cache != nullptr && !cacheKey.empty()) {
            cache->putNegative(std::string{cacheKey});
        }
        if (limiter != nullptr) {
            limiter->notifySuccess(providerId);
        }
        return err;
    }
    if (err == ScraperError::NetworkError) {
        if (limiter != nullptr) {
            limiter->notifyFailure(providerId);
        }
        return err;
    }
    if (err != ScraperError::Ok) {
        return err;
    }

    if (limiter != nullptr) {
        limiter->notifySuccess(providerId);
    }
    outBody = resp.body;
    if (cache != nullptr && !cacheKey.empty()) {
        cache->put(std::string{cacheKey}, outBody);
    }
    return ScraperError::Ok;
}

MatchScore computeMatchScore(std::string_view queryTitle,
                             std::optional<tfm::media::ReleaseYear> queryYear,
                             std::string_view candTitle,
                             std::optional<tfm::media::ReleaseYear> candYear) noexcept {
    float score{0.5F};
    if (tfm::file::equalsIgnoreCase(queryTitle, candTitle)) {
        score = 0.9F;
    } else if (!queryTitle.empty() &&
               findIgnoreCase(candTitle, queryTitle, 0U) != std::string_view::npos) {
        score = 0.75F;
    }

    if (queryYear.has_value() && candYear.has_value()) {
        if (queryYear->value() == candYear->value()) {
            score += 0.1F;
        } else {
            score -= 0.2F;
        }
    }

    if (score < 0.0F) {
        score = 0.0F;
    }
    if (score > 1.0F) {
        score = 1.0F;
    }
    const auto validated{MatchScore::create(score)};
    return validated.has_value() ? *validated : *MatchScore::create(0.0F);
}

std::optional<tfm::media::ReleaseYear> parseYearPrefix(std::string_view dateStr) noexcept {
    if (dateStr.size() < 4U) {
        return std::nullopt;
    }
    std::uint32_t yr{0U};
    for (std::size_t i{0U}; i < 4U; ++i) {
        if (!tfm::file::isAsciiDigit(dateStr[i])) {
            return std::nullopt;
        }
        yr = (yr * 10U) + static_cast<std::uint32_t>(dateStr[i] - '0');
    }
    return tfm::media::ReleaseYear::create(static_cast<std::uint16_t>(yr));
}

bool extractJsonLd(std::string_view html, std::string_view& outJson) noexcept {
    std::size_t pos{0U};
    while (pos < html.size()) {
        const std::size_t scriptOpen{findIgnoreCase(html, "<script", pos)};
        if (scriptOpen == std::string_view::npos) {
            return false;
        }
        const std::size_t tagEnd{html.find('>', scriptOpen)};
        if (tagEnd == std::string_view::npos) {
            return false;
        }

        const std::string_view openTag{html.substr(scriptOpen, tagEnd - scriptOpen)};
        if (findIgnoreCase(openTag, "application/ld+json", 0U) != std::string_view::npos) {
            const std::size_t scriptClose{findIgnoreCase(html, "</script>", tagEnd + 1U)};
            if (scriptClose == std::string_view::npos) {
                return false;
            }
            outJson = html.substr(tagEnd + 1U, scriptClose - (tagEnd + 1U));
            return true;
        }
        pos = tagEnd + 1U;
    }
    return false;
}

} // namespace tfm::scraper
