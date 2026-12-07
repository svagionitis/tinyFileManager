/// @file TvdbScraper.cpp
/// @brief Implementation of TheTVDB v4 metadata and artwork scraper.
#include "TvdbScraper.h"

#include <string>
#include <string_view>
#include <utility>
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

constexpr std::string_view kDefaultTvdbBase{"https://api4.thetvdb.com/v4"};

HttpRequest makeAuthReq(const ScraperConfig& cfg, std::string url) {
    HttpRequest req{};
    req.url = std::move(url);
    req.timeoutMs = cfg.timeoutMs;
    req.headers.emplace_back("Authorization", "Bearer " + std::string{cfg.apiKey.raw()});
    return req;
}

} // namespace

TvdbScraper::TvdbScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("tvdb")} {}

ScraperCaps TvdbScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.metadata = true;
    caps.artwork = true;
    return caps;
}

void TvdbScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError TvdbScraper::search(const ScraperQuery& query,
                                 std::vector<SearchResult>& outResults) {
    outResults.clear();
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultTvdbBase} : config_.baseUrl};
    const std::string enc{urlEncode(query.title)};
    const HttpRequest req{makeAuthReq(config_, base + "/search?query=" + enc)};

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "tvdb:search:" + enc, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    JsonValue root{};
    if (JsonLite::parse(body, root) != JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const JsonValue* const data{root.find("data")};
    if (data == nullptr || !data->isArray()) {
        return ScraperError::ParseError;
    }

    for (const JsonValue& item : data->arrayVal) {
        SearchResult res{};
        res.title = std::string{item.getString("name")};
        res.overview = std::string{item.getString("overview")};
        res.posterUrl = std::string{item.getString("image_url")};
        res.year = parseYearPrefix(item.getString("year"));
        res.externalId = {std::string{item.getString("tvdb_id")},
                          tfm::media::ExternalProvider::Tvdb, true};
        res.score = computeMatchScore(query.title, query.year, res.title, res.year);
        res.providerId = id_;
        outResults.push_back(std::move(res));
    }
    return ScraperError::Ok;
}

ScraperError TvdbScraper::fetchMovie(const tfm::media::ExternalId& extId,
                                     LanguageCode lang,
                                     tfm::media::Movie& outMovie) {
    tfm::media::TvShow tmp{};
    const ScraperError err{fetchTvShow(extId, lang, tmp)};
    if (err != ScraperError::Ok) {
        return err;
    }
    outMovie = tfm::media::Movie{};
    outMovie.title = std::move(tmp.title);
    outMovie.plot = std::move(tmp.plot);
    outMovie.year = tmp.year;
    outMovie.externalIds = std::move(tmp.externalIds);
    return ScraperError::Ok;
}

ScraperError TvdbScraper::fetchTvShow(const tfm::media::ExternalId& extId,
                                      LanguageCode,
                                      tfm::media::TvShow& outShow) {
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultTvdbBase} : config_.baseUrl};
    const HttpRequest req{
        makeAuthReq(config_, base + "/series/" + urlEncode(extId.id) + "/extended")};

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "tvdb:series:" + extId.id, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    JsonValue root{};
    if (JsonLite::parse(body, root) != JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const JsonValue* const data{root.find("data")};
    if (data == nullptr || !data->isObject()) {
        return ScraperError::ParseError;
    }

    outShow = tfm::media::TvShow{};
    outShow.title = std::string{data->getString("name")};
    outShow.plot = std::string{data->getString("overview")};
    outShow.year = parseYearPrefix(data->getString("firstAired"));
    if (const JsonValue* const st{data->find("status")}; st != nullptr && st->isObject()) {
        outShow.status = std::string{st->getString("name")};
    }
    outShow.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Tvdb, true});
    return ScraperError::Ok;
}

ScraperError TvdbScraper::fetchArtwork(const tfm::media::ExternalId& extId,
                                       ScraperMediaKind,
                                       LanguageCode,
                                       std::vector<tfm::media::ArtworkRef>& outArtwork) {
    outArtwork.clear();
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultTvdbBase} : config_.baseUrl};
    const HttpRequest req{
        makeAuthReq(config_, base + "/series/" + urlEncode(extId.id) + "/artworks")};

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "tvdb:art:" + extId.id, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    JsonValue root{};
    if (JsonLite::parse(body, root) != JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const JsonValue* const data{root.find("data")};
    if (data == nullptr || !data->isObject()) {
        return ScraperError::ParseError;
    }
    const JsonValue* const arts{data->find("artworks")};
    if (arts == nullptr || !arts->isArray()) {
        return ScraperError::Ok;
    }

    for (const JsonValue& a : arts->arrayVal) {
        const std::string_view img{a.getString("image")};
        if (!img.empty()) {
            outArtwork.push_back({std::string{img}, tfm::media::ArtworkKind::Poster});
        }
    }
    return ScraperError::Ok;
}

} // namespace tfm::scraper
