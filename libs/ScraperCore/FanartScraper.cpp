/// @file FanartScraper.cpp
/// @brief Implementation of Fanart.tv v3 artwork scraper.
#include "FanartScraper.h"

#include <string>
#include <string_view>
#include <vector>

#include "IHttpClient.h"
#include "JsonLite.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "ScraperTypes.h"
#include "ScraperUtils.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

namespace {

constexpr std::string_view kDefaultFanartBase{"https://webservice.fanart.tv/v3"};

void collectUrls(const JsonValue& root,
                 std::string_view key,
                 tfm::media::ArtworkKind kind,
                 std::vector<tfm::media::ArtworkRef>& out) {
    const JsonValue* const arr{root.find(key)};
    if (arr == nullptr || !arr->isArray()) {
        return;
    }
    for (const JsonValue& item : arr->arrayVal) {
        const std::string_view url{item.getString("url")};
        if (!url.empty()) {
            out.push_back({std::string{url}, kind});
        }
    }
}

} // namespace

FanartScraper::FanartScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("fanart")} {}

ScraperCaps FanartScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.artwork = true;
    return caps;
}

void FanartScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError FanartScraper::fetchArtwork(const tfm::media::ExternalId& extId,
                                         ScraperMediaKind kind,
                                         LanguageCode,
                                         std::vector<tfm::media::ArtworkRef>& outArtwork) {
    outArtwork.clear();
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultFanartBase} : config_.baseUrl};
    const std::string seg{(kind == ScraperMediaKind::TvShow) ? "tv" : "movies"};
    HttpRequest req{};
    req.url = base + "/" + seg + "/" + urlEncode(extId.id) +
              "?api_key=" + std::string{config_.apiKey.raw()};
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{fetchCachedGet(
        http_, id_.view(), req, "fanart:" + seg + ":" + extId.id, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    JsonValue root{};
    if (JsonLite::parse(body, root) != JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    if (kind == ScraperMediaKind::TvShow) {
        collectUrls(root, "tvposter", tfm::media::ArtworkKind::Poster, outArtwork);
        collectUrls(root, "showbackground", tfm::media::ArtworkKind::Fanart, outArtwork);
        collectUrls(root, "tvbanner", tfm::media::ArtworkKind::Banner, outArtwork);
        collectUrls(root, "hdtvlogo", tfm::media::ArtworkKind::ClearLogo, outArtwork);
    } else {
        collectUrls(root, "movieposter", tfm::media::ArtworkKind::Poster, outArtwork);
        collectUrls(root, "moviebackground", tfm::media::ArtworkKind::Fanart, outArtwork);
        collectUrls(root, "moviebanner", tfm::media::ArtworkKind::Banner, outArtwork);
        collectUrls(root, "hdmovielogo", tfm::media::ArtworkKind::ClearLogo, outArtwork);
        collectUrls(root, "moviedisc", tfm::media::ArtworkKind::DiscArt, outArtwork);
    }
    return ScraperError::Ok;
}

} // namespace tfm::scraper
