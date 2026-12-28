/// @file TvdbScraper.cpp
/// @brief Implementation of TheTVDB v4 metadata and artwork scraper.
#include "TvdbScraper.h"

#include <cstddef>
#include <cstdint>

#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "EpisodeOrdering.h"
#include "IHttpClient.h"
#include "JsonLite.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "ScraperConfigSchema.h"
#include "ScraperTypes.h"
#include "ScraperUtils.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

namespace {

constexpr std::string_view kDefaultTvdbBase{"https://api4.thetvdb.com/v4"};
constexpr std::size_t kMaxTvdbPages{20U};

HttpRequest makeAuthReq(const ScraperConfig& cfg, std::string url) {
    HttpRequest req{};
    req.url = std::move(url);
    req.timeoutMs = cfg.timeoutMs;
    req.headers.emplace_back("Authorization", "Bearer " + std::string{cfg.apiKey.raw()});
    const std::string_view pin{cfg.getString("pin")};
    if (!pin.empty()) {
        req.headers.emplace_back("X-TVDB-Pin", std::string{pin});
    }
    return req;
}

struct TvdbEpNum final {
    std::uint16_t season{0U};
    std::uint16_t episode{0U};
};

[[nodiscard]] bool toTvdbUint16(std::int64_t val, std::uint16_t& out) noexcept {
    if (val < 0 || val > 0xFFFF) {
        return false;
    }
    out = static_cast<std::uint16_t>(val);
    return true;
}

[[nodiscard]] bool tvdbHasNextPage(const tfm::file::JsonValue& root) noexcept {
    const tfm::file::JsonValue* const links{root.find("links")};
    if (links == nullptr || !links->isObject()) {
        return false;
    }
    const tfm::file::JsonValue* const next{links->find("next")};
    if (next == nullptr) {
        return false;
    }
    if (next->isString()) {
        return !next->stringVal.empty();
    }
    return false;
}

[[nodiscard]] ScraperError fetchTvdbEpMap(
    IHttpClient& http,
    std::string_view scraperId,
    const ScraperConfig& cfg,
    RateLimiter* limiter,
    ResponseCache* cache,
    const std::string& seriesId,
    std::string_view orderType,
    std::map<std::int64_t, TvdbEpNum>& outMap,
    bool& outTruncated) {
    outMap.clear();
    outTruncated = false;
    const std::string base{cfg.baseUrl.empty() ? std::string{kDefaultTvdbBase} : cfg.baseUrl};
    for (std::size_t page{0U}; page < kMaxTvdbPages; ++page) {
        const std::string url{base + "/series/" + urlEncode(seriesId) + "/episodes/" +
                              std::string{orderType} + "?page=" + std::to_string(page)};
        const std::string cacheKey{"tvdb:ep:" + seriesId + ":" + std::string{orderType} + ":" +
                                   std::to_string(page)};
        const HttpRequest req{makeAuthReq(cfg, url)};
        std::string body{};
        const ScraperError err{
            fetchCachedGet(http, scraperId, req, cacheKey, limiter, cache, body)};
        if (err != ScraperError::Ok) {
            return err;
        }
        tfm::file::JsonValue root{};
        if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
            return ScraperError::ParseError;
        }
        const tfm::file::JsonValue* const data{root.find("data")};
        if (data == nullptr || !data->isObject()) {
            return ScraperError::ParseError;
        }
        const tfm::file::JsonValue* const eps{data->find("episodes")};
        if (eps == nullptr || !eps->isArray()) {
            break;
        }
        for (const tfm::file::JsonValue& ep : eps->arrayVal) {
            if (!ep.isObject()) {
                continue;
            }
            const std::int64_t epId{ep.getInt64("id", -1)};
            std::uint16_t sNum{0U};
            std::uint16_t eNum{0U};
            if (epId < 0 || !toTvdbUint16(ep.getInt64("seasonNumber", -1), sNum) ||
                !toTvdbUint16(ep.getInt64("number", -1), eNum)) {
                continue;
            }
            outMap[epId] = {sNum, eNum};
        }
        if (!tvdbHasNextPage(root)) {
            break;
        }
        if ((page + 1U) == kMaxTvdbPages) {
            outTruncated = true;
        }
    }
    return ScraperError::Ok;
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

std::vector<ScraperOptionDef> TvdbScraper::configSchema() const {
    return {
        {"pin", "Subscriber PIN", "Optional TheTVDB subscriber PIN.",
         ScraperOptionType::Secret, ScraperOptionValue::makeSecret(""), {}, 0, 0, true},
        {"scrapeLanguageNames", "Language Names", "Store localized language names instead of ISO codes.",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(true), {}, 0, 0, true},
        {"fallbackLanguage", "Fallback Language", "Fallback ISO 639-1 language when translation is missing.",
         ScraperOptionType::Select, ScraperOptionValue::makeSelect("en"),
         {"en", "de", "fr", "es", "it", "ja", "el"}, 0, 0, true}
    };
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

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const data{root.find("data")};
    if (data == nullptr || !data->isArray()) {
        return ScraperError::ParseError;
    }

    for (const tfm::file::JsonValue& item : data->arrayVal) {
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
                                     const ScrapeOptions& opts,
                                     tfm::media::Movie& outMovie) {
    const LanguageCode lang{opts.language};
    tfm::media::TvShow tmp{};
    const ScraperError err{fetchTvShow(extId, opts, tmp)};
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
                                      const ScrapeOptions&,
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

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const data{root.find("data")};
    if (data == nullptr || !data->isObject()) {
        return ScraperError::ParseError;
    }

    outShow = tfm::media::TvShow{};
    outShow.title = std::string{data->getString("name")};
    outShow.plot = std::string{data->getString("overview")};
    outShow.year = parseYearPrefix(data->getString("firstAired"));
    if (const tfm::file::JsonValue* const st{data->find("status")}; st != nullptr && st->isObject()) {
        outShow.status = std::string{st->getString("name")};
    }
    outShow.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Tvdb, true});
    return ScraperError::Ok;
}

ScraperError TvdbScraper::fetchArtwork(const tfm::media::ExternalId& extId,
                                       ScraperMediaKind,
                                       const ScrapeOptions&,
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

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const data{root.find("data")};
    if (data == nullptr || !data->isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const arts{data->find("artworks")};
    if (arts == nullptr || !arts->isArray()) {
        return ScraperError::Ok;
    }

    for (const tfm::file::JsonValue& a : arts->arrayVal) {
        const std::string_view img{a.getString("image")};
        if (!img.empty()) {
            outArtwork.push_back({std::string{img}, tfm::media::ArtworkKind::Poster});
        }
    }
    return ScraperError::Ok;
}

ScraperError TvdbScraper::fetchEpisodeGroups(
    const tfm::media::ExternalId& extId,
    const ScrapeOptions&,
    std::vector<tfm::media::EpisodeGroup>& outGroups) {
    outGroups.clear();
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }
    if (extId.id.empty()) {
        return ScraperError::NotFound;
    }

    std::map<std::int64_t, TvdbEpNum> baseMap{};
    bool baseTruncated{false};
    const ScraperError baseErr{fetchTvdbEpMap(
        http_, id_.view(), config_, limiter_, cache_, extId.id, "default", baseMap, baseTruncated)};
    if (baseErr != ScraperError::Ok) {
        return baseErr;
    }
    if (baseMap.empty()) {
        return ScraperError::Ok;
    }

    struct OrderSpec final {
        std::string_view slug;
        std::string_view id;
        std::string_view name;
        tfm::media::EpisodeOrder order;
    };
    const OrderSpec kSpecs[]{
        {"dvd", "tvdb:dvd", "DVD", tfm::media::EpisodeOrder::Dvd},
        {"absolute", "tvdb:absolute", "Absolute", tfm::media::EpisodeOrder::Absolute},
        {"alternate", "tvdb:alternate", "Alternate", tfm::media::EpisodeOrder::Streaming}};

    for (const OrderSpec& spec : kSpecs) {
        std::map<std::int64_t, TvdbEpNum> altMap{};
        bool altTruncated{false};
        const ScraperError err{fetchTvdbEpMap(
            http_, id_.view(), config_, limiter_, cache_, extId.id, spec.slug, altMap, altTruncated)};
        if (err == ScraperError::NotFound) {
            continue;
        }
        if (err != ScraperError::Ok) {
            return err;
        }

        tfm::media::EpisodeGroup group{};
        group.id = std::string{spec.id};
        group.name = std::string{spec.name};
        group.order = spec.order;
        group.truncated = baseTruncated || altTruncated;
        for (const auto& kv : altMap) {
            const auto baseIt{baseMap.find(kv.first)};
            if (baseIt == baseMap.end()) {
                continue;
            }
            group.entries.push_back(
                {baseIt->second.season, baseIt->second.episode, kv.second.season, kv.second.episode});
        }
        if (!group.entries.empty()) {
            outGroups.push_back(std::move(group));
        }
    }
    return ScraperError::Ok;
}

} // namespace tfm::scraper
