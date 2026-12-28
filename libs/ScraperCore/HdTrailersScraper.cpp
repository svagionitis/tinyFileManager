/// @file HdTrailersScraper.cpp
/// @brief Implementation of HD-Trailers.net zero-regex HTML trailer extractor.
#include "HdTrailersScraper.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ArtworkDownloader.h"
#include "AsciiUtils.h"
#include "IHttpClient.h"
#include "ScraperTypes.h"
#include "ScraperUtils.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

namespace {

constexpr std::string_view kDefaultHdTrailersBase{"https://www.hd-trailers.net"};
constexpr std::size_t kMaxHtmlScanBytes{2U * 1024U * 1024U};
constexpr std::size_t kMaxTrailersPerPage{64U};

bool containsAsciiIgnoreCase(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty() || needle.size() > haystack.size()) {
        return false;
    }
    for (std::size_t i{0U}; i + needle.size() <= haystack.size(); ++i) {
        bool match{true};
        for (std::size_t j{0U}; j < needle.size(); ++j) {
            if (tfm::file::toLowerAscii(haystack[i + j]) != tfm::file::toLowerAscii(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

std::string detectQuality(std::string_view url, std::string_view label) {
    if (containsAsciiIgnoreCase(label, "1080p") || containsAsciiIgnoreCase(url, "1080p") ||
        containsAsciiIgnoreCase(url, "h1080p")) {
        return "1080p";
    }
    if (containsAsciiIgnoreCase(label, "720p") || containsAsciiIgnoreCase(url, "720p") ||
        containsAsciiIgnoreCase(url, "h720p")) {
        return "720p";
    }
    if (containsAsciiIgnoreCase(label, "480p") || containsAsciiIgnoreCase(url, "480p") ||
        containsAsciiIgnoreCase(url, "h480p")) {
        return "480p";
    }
    return "HD";
}

bool isDirectTrailerUrl(std::string_view url) noexcept {
    if (!ArtworkDownloader::isSafeHttpUrl(url)) {
        return false;
    }
    return containsAsciiIgnoreCase(url, ".mp4") || containsAsciiIgnoreCase(url, ".mov") ||
           containsAsciiIgnoreCase(url, "apple.com") || containsAsciiIgnoreCase(url, "hd-trailers");
}

std::string stripTagsAndTrim(std::string_view raw) {
    std::string out{};
    out.reserve(raw.size());
    bool inTag{false};
    for (char ch : raw) {
        if (ch == '<') {
            inTag = true;
            continue;
        }
        if (ch == '>') {
            inTag = false;
            continue;
        }
        if (!inTag) {
            out.push_back(ch);
        }
    }
    while (!out.empty() && (out.front() == ' ' || out.front() == '\t' || out.front() == '\r' || out.front() == '\n')) {
        out.erase(out.begin());
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '\t' || out.back() == '\r' || out.back() == '\n')) {
        out.pop_back();
    }
    return out;
}

} // namespace

HdTrailersScraper::HdTrailersScraper(IHttpClient& http,
                                     RateLimiter* limiter,
                                     ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("hdtrailers")} {}

ScraperCaps HdTrailersScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.trailers = true;
    return caps;
}

void HdTrailersScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

std::string HdTrailersScraper::toMovieSlug(std::string_view title) {
    std::string slug{};
    slug.reserve(title.size());
    bool prevDash{true};
    for (char ch : title) {
        const char low{tfm::file::toLowerAscii(ch)};
        const bool isAlnum{((low >= 'a') && (low <= 'z')) || tfm::file::isAsciiDigit(low)};
        if (isAlnum) {
            slug.push_back(low);
            prevDash = false;
        } else if (!prevDash) {
            slug.push_back('-');
            prevDash = true;
        }
    }
    while (!slug.empty() && slug.back() == '-') {
        slug.pop_back();
    }
    return slug;
}

ScraperError HdTrailersScraper::fetchTrailers(const tfm::media::ExternalId& extId,
                                              const ScrapeOptions& opts,
                                              std::vector<TrailerResult>& outTrailers) {
    const LanguageCode lang{opts.language};
    (void)lang;
    outTrailers.clear();
    const std::string slug{toMovieSlug(extId.id)};
    if (slug.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultHdTrailersBase} : config_.baseUrl};
    HttpRequest req{};
    req.url = base + "/movie/" + slug + "/";
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "hdtrailers:m:" + slug, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    const std::string_view html{
        body.data(), (body.size() > kMaxHtmlScanBytes) ? kMaxHtmlScanBytes : body.size()};

    // Bounded linear scan over <a ... href="...">label</a> without std::regex.
    std::size_t pos{0U};
    while ((pos < html.size()) && (outTrailers.size() < kMaxTrailersPerPage)) {
        const std::size_t aOpen{html.find("<a ", pos)};
        if (aOpen == std::string_view::npos) {
            break;
        }
        const std::size_t tagEnd{html.find('>', aOpen + 3U)};
        if (tagEnd == std::string_view::npos) {
            break;
        }
        const std::string_view attrs{html.substr(aOpen + 3U, tagEnd - (aOpen + 3U))};
        const std::size_t hrefPos{attrs.find("href=\"")};
        pos = tagEnd + 1U;
        if (hrefPos == std::string_view::npos) {
            continue;
        }
        const std::size_t urlStart{hrefPos + 6U};
        const std::size_t urlEnd{attrs.find('"', urlStart)};
        if (urlEnd == std::string_view::npos) {
            continue;
        }
        const std::string_view url{attrs.substr(urlStart, urlEnd - urlStart)};
        if (!isDirectTrailerUrl(url)) {
            continue;
        }

        const std::size_t aClose{html.find("</a>", pos)};
        std::string label{};
        if (aClose != std::string_view::npos && (aClose - pos) <= 256U) {
            label = stripTagsAndTrim(html.substr(pos, aClose - pos));
            pos = aClose + 4U;
        }

        // Also check optional title="..." attribute on the anchor for descriptive trailer name.
        std::string name{label};
        const std::size_t titleAttr{attrs.find("title=\"")};
        if (titleAttr != std::string_view::npos) {
            const std::size_t tStart{titleAttr + 7U};
            const std::size_t tEnd{attrs.find('"', tStart)};
            if (tEnd != std::string_view::npos && tEnd > tStart) {
                name = std::string{attrs.substr(tStart, tEnd - tStart)};
            }
        }
        if (name.empty()) {
            name = "Trailer";
        }

        TrailerResult tr{};
        tr.name = std::move(name);
        tr.url = std::string{url};
        tr.quality = detectQuality(url, label);
        tr.site = "HD-Trailers";
        tr.language = "en";
        tr.official = containsAsciiIgnoreCase(tr.name, "trailer") ||
                      containsAsciiIgnoreCase(tr.name, "teaser");
        tr.providerId = id_;
        outTrailers.push_back(std::move(tr));
    }

    return outTrailers.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

} // namespace tfm::scraper
