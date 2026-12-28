/// @file TraktScraper.cpp
/// @brief Implementation of Trakt.tv v2 REST API scraper.
#include "TraktScraper.h"

#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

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

constexpr std::string_view kDefaultTraktBase{"https://api.trakt.tv"};

HttpRequest makeTraktReq(const ScraperConfig& cfg, std::string url) {
    HttpRequest req{};
    req.url = std::move(url);
    req.timeoutMs = cfg.timeoutMs;
    req.headers.emplace_back("trakt-api-version", "2");
    const std::string_view key{
        cfg.apiKey.empty() ? cfg.getString("clientId") : cfg.apiKey.raw()};
    req.headers.emplace_back("trakt-api-key", std::string{key});
    return req;
}

void extractTraktIds(const tfm::file::JsonValue* idsNode, std::vector<tfm::media::ExternalId>& outIds) {
    if (idsNode == nullptr || !idsNode->isObject()) {
        return;
    }
    const std::string_view slug{idsNode->getString("slug")};
    if (!slug.empty()) {
        outIds.push_back({std::string{slug}, tfm::media::ExternalProvider::Trakt, true});
    }
    const std::string_view imdb{idsNode->getString("imdb")};
    if (!imdb.empty()) {
        outIds.push_back({std::string{imdb}, tfm::media::ExternalProvider::Imdb, false});
    }
    const std::int64_t tmdb{idsNode->getInt64("tmdb", 0)};
    if (tmdb > 0) {
        outIds.push_back({std::to_string(tmdb), tfm::media::ExternalProvider::Tmdb, false});
    }
    const std::int64_t tvdb{idsNode->getInt64("tvdb", 0)};
    if (tvdb > 0) {
        outIds.push_back({std::to_string(tvdb), tfm::media::ExternalProvider::Tvdb, false});
    }
}

} // namespace

TraktScraper::TraktScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("trakt")} {}

ScraperCaps TraktScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.metadata = true;
    return caps;
}

std::vector<ScraperOptionDef> TraktScraper::configSchema() const {
    return {
        {"clientId", "Client ID", "Trakt.tv application client ID.",
         ScraperOptionType::Secret, ScraperOptionValue::makeSecret(""), {}, 0, 0, true}
    };
}

void TraktScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError TraktScraper::search(const ScraperQuery& query,
                                  std::vector<SearchResult>& outResults) {
    outResults.clear();
    if (config_.apiKey.empty() && config_.getString("clientId").empty()) {
        return ScraperError::Unauthorized;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultTraktBase} : config_.baseUrl};
    const std::string kind{(query.mediaKind == ScraperMediaKind::TvShow) ? "show" : "movie"};
    const std::string enc{urlEncode(query.title)};
    const HttpRequest req{makeTraktReq(config_, base + "/search/" + kind + "?query=" + enc)};

    std::string body{};
    const ScraperError err{fetchCachedGet(
        http_, id_.view(), req, "trakt:search:" + kind + ":" + enc, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isArray()) {
        return ScraperError::ParseError;
    }

    for (const tfm::file::JsonValue& item : root.arrayVal) {
        const tfm::file::JsonValue* const obj{item.find(kind)};
        if (obj == nullptr || !obj->isObject()) {
            continue;
        }
        SearchResult res{};
        res.title = std::string{obj->getString("title")};
        const std::int64_t yr{obj->getInt64("year", 0)};
        if (yr > 0 && yr <= 0xFFFF) {
            res.year = tfm::media::ReleaseYear::create(static_cast<std::uint16_t>(yr));
        }
        if (const tfm::file::JsonValue* const ids{obj->find("ids")}; ids != nullptr && ids->isObject()) {
            res.externalId = {std::string{ids->getString("slug")},
                              tfm::media::ExternalProvider::Trakt, true};
        }
        res.score = computeMatchScore(query.title, query.year, res.title, res.year);
        res.providerId = id_;
        outResults.push_back(std::move(res));
    }
    return ScraperError::Ok;
}

ScraperError TraktScraper::fetchMovie(const tfm::media::ExternalId& extId,
                                      const ScrapeOptions&,
                                      tfm::media::Movie& outMovie) {
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultTraktBase} : config_.baseUrl};
    const HttpRequest req{
        makeTraktReq(config_, base + "/movies/" + urlEncode(extId.id) + "?extended=full")};

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "trakt:movie:" + extId.id, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    outMovie = tfm::media::Movie{};
    outMovie.title = std::string{root.getString("title")};
    outMovie.tagline = std::string{root.getString("tagline")};
    outMovie.plot = std::string{root.getString("overview")};
    const std::int64_t yr{root.getInt64("year", 0)};
    if (yr > 0 && yr <= 0xFFFF) {
        outMovie.year = tfm::media::ReleaseYear::create(static_cast<std::uint16_t>(yr));
    }
    const std::int64_t rt{root.getInt64("runtime", 0)};
    if (rt > 0 && rt <= 0xFFFF) {
        outMovie.runtime = tfm::media::RuntimeSeconds::fromMinutes(static_cast<std::uint16_t>(rt));
    }
    extractTraktIds(root.find("ids"), outMovie.externalIds);

    const auto score{tfm::media::RatingScore::create(static_cast<float>(root.getNumber("rating", 0.0)))};
    if (score.has_value()) {
        tfm::media::RatingEntry r{};
        r.source = "trakt";
        r.score = score;
        const std::int64_t votes{root.getInt64("votes", 0)};
        r.votes = (votes > 0) ? static_cast<std::uint32_t>(votes) : 0U;
        outMovie.ratings.push_back(std::move(r));
    }
    return ScraperError::Ok;
}

ScraperError TraktScraper::fetchTvShow(const tfm::media::ExternalId& extId,
                                       const ScrapeOptions&,
                                       tfm::media::TvShow& outShow) {
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultTraktBase} : config_.baseUrl};
    const HttpRequest req{
        makeTraktReq(config_, base + "/shows/" + urlEncode(extId.id) + "?extended=full")};

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "trakt:show:" + extId.id, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    outShow = tfm::media::TvShow{};
    outShow.title = std::string{root.getString("title")};
    outShow.plot = std::string{root.getString("overview")};
    outShow.status = std::string{root.getString("status")};
    const std::int64_t yr{root.getInt64("year", 0)};
    if (yr > 0 && yr <= 0xFFFF) {
        outShow.year = tfm::media::ReleaseYear::create(static_cast<std::uint16_t>(yr));
    }
    extractTraktIds(root.find("ids"), outShow.externalIds);
    return ScraperError::Ok;
}

} // namespace tfm::scraper
