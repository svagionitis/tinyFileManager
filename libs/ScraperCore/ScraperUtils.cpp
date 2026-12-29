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

namespace {

[[nodiscard]] bool parseIpv4Strict(std::string_view host, std::uint8_t (&out)[4]) noexcept {
    std::size_t idx{0U};
    for (std::size_t part{0U}; part < 4U; ++part) {
        if (idx >= host.size() || !tfm::file::isAsciiDigit(host[idx])) {
            return false;
        }
        const std::size_t start{idx};
        std::uint32_t acc{0U};
        while ((idx < host.size()) && tfm::file::isAsciiDigit(host[idx])) {
            acc = (acc * 10U) + static_cast<std::uint32_t>(host[idx] - '0');
            if (acc > 255U) {
                return false;
            }
            ++idx;
        }
        const std::size_t digits{idx - start};
        if ((digits > 1U) && (host[start] == '0')) {
            return false;
        }
        out[part] = static_cast<std::uint8_t>(acc);
        if (part < 3U) {
            if ((idx >= host.size()) || (host[idx] != '.')) {
                return false;
            }
            ++idx;
        }
    }
    return idx == host.size();
}

[[nodiscard]] bool isBlockedIpv4(const std::uint8_t (&ip)[4]) noexcept {
    const std::uint8_t a{ip[0U]};
    const std::uint8_t b{ip[1U]};
    if (a == 0U || a == 10U || a == 127U) {
        return true;
    }
    if ((a == 100U) && (b >= 64U) && (b <= 127U)) {
        return true;
    }
    if ((a == 169U) && (b == 254U)) {
        return true;
    }
    if ((a == 172U) && (b >= 16U) && (b <= 31U)) {
        return true;
    }
    if ((a == 192U) && (b == 168U)) {
        return true;
    }
    return a >= 224U;
}

[[nodiscard]] bool parseHexGroup(std::string_view grp, std::uint16_t& out) noexcept {
    if (grp.empty() || (grp.size() > 4U)) {
        return false;
    }
    std::uint32_t acc{0U};
    for (const char ch : grp) {
        std::uint8_t nib{0U};
        if (!tfm::file::parseHexNibble(ch, nib)) {
            return false;
        }
        acc = (acc << 4U) | static_cast<std::uint32_t>(nib);
    }
    out = static_cast<std::uint16_t>(acc);
    return true;
}

[[nodiscard]] bool isBlockedIpv6(std::string_view inner) noexcept {
    if (inner.empty()) {
        return true;
    }
    // Check IPv4-mapped form ::ffff:a.b.c.d (ASCII case-insensitive).
    if ((inner.size() > 7U) && tfm::file::equalsIgnoreCase(inner.substr(0U, 7U), "::ffff:")) {
        std::uint8_t v4[4]{};
        if (parseIpv4Strict(inner.substr(7U), v4)) {
            return isBlockedIpv4(v4);
        }
    }
    if ((inner == "::") || (inner == "::1")) {
        return true;
    }
    const std::size_t colon{inner.find(':')};
    if (colon == std::string_view::npos) {
        return true;
    }
    std::uint16_t first{0U};
    if (colon > 0U && parseHexGroup(inner.substr(0U, colon), first)) {
        // fc00::/7 (unique local) and fe80::/10 (link-local).
        if ((first & 0xFE00U) == 0xFC00U) {
            return true;
        }
        if ((first & 0xFFC0U) == 0xFE80U) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool isValidPort(std::string_view port) noexcept {
    if (port.empty() || (port.size() > 5U)) {
        return false;
    }
    std::uint32_t acc{0U};
    for (const char ch : port) {
        if (!tfm::file::isAsciiDigit(ch)) {
            return false;
        }
        acc = (acc * 10U) + static_cast<std::uint32_t>(ch - '0');
        if (acc > 65535U) {
            return false;
        }
    }
    return acc >= 1U;
}

} // namespace

UrlGuardResult validateBaseUrl(std::string_view url, bool allowPrivate) noexcept {
    if (url.empty()) {
        return UrlGuardResult::Empty;
    }
    for (const char ch : url) {
        const auto byte{static_cast<std::uint8_t>(ch)};
        if ((byte < 0x21U) || (byte == 0x7FU)) {
            return UrlGuardResult::InvalidSyntax;
        }
    }

    std::string_view rest{};
    if ((url.size() >= 7U) && tfm::file::equalsIgnoreCase(url.substr(0U, 7U), "http://")) {
        rest = url.substr(7U);
    } else if ((url.size() >= 8U) && tfm::file::equalsIgnoreCase(url.substr(0U, 8U), "https://")) {
        rest = url.substr(8U);
    } else {
        return UrlGuardResult::UnsupportedScheme;
    }

    std::size_t authEnd{rest.size()};
    for (std::size_t i{0U}; i < rest.size(); ++i) {
        if ((rest[i] == '/') || (rest[i] == '?') || (rest[i] == '#')) {
            authEnd = i;
            break;
        }
    }
    const std::string_view authority{rest.substr(0U, authEnd)};
    if (authority.empty()) {
        return UrlGuardResult::InvalidSyntax;
    }
    if (authority.find('@') != std::string_view::npos) {
        return UrlGuardResult::ContainsUserInfo;
    }

    std::string_view host{};
    bool isIpv6{false};
    if (authority.front() == '[') {
        const std::size_t closeBracket{authority.find(']')};
        if ((closeBracket == std::string_view::npos) || (closeBracket <= 1U)) {
            return UrlGuardResult::InvalidSyntax;
        }
        host = authority.substr(1U, closeBracket - 1U);
        isIpv6 = true;
        if (closeBracket + 1U < authority.size()) {
            if (authority[closeBracket + 1U] != ':') {
                return UrlGuardResult::InvalidSyntax;
            }
            if (!isValidPort(authority.substr(closeBracket + 2U))) {
                return UrlGuardResult::InvalidSyntax;
            }
        }
    } else {
        const std::size_t colon{authority.find(':')};
        if (colon == std::string_view::npos) {
            host = authority;
        } else {
            host = authority.substr(0U, colon);
            if (!isValidPort(authority.substr(colon + 1U))) {
                return UrlGuardResult::InvalidSyntax;
            }
        }
    }

    if (host.empty()) {
        return UrlGuardResult::InvalidSyntax;
    }
    if (allowPrivate) {
        return UrlGuardResult::Ok;
    }

    if (isIpv6) {
        return isBlockedIpv6(host) ? UrlGuardResult::BlockedHost : UrlGuardResult::Ok;
    }

    while (!host.empty() && (host.back() == '.')) {
        host.remove_suffix(1U);
    }
    if (host.empty()) {
        return UrlGuardResult::InvalidSyntax;
    }
    if (tfm::file::equalsIgnoreCase(host, "localhost")) {
        return UrlGuardResult::BlockedHost;
    }
    constexpr std::string_view kLocalSuffix{".localhost"};
    if ((host.size() > kLocalSuffix.size()) &&
        tfm::file::equalsIgnoreCase(host.substr(host.size() - kLocalSuffix.size()), kLocalSuffix)) {
        return UrlGuardResult::BlockedHost;
    }

    std::uint8_t v4[4]{};
    if (parseIpv4Strict(host, v4) && isBlockedIpv4(v4)) {
        return UrlGuardResult::BlockedHost;
    }
    return UrlGuardResult::Ok;
}

} // namespace tfm::scraper
