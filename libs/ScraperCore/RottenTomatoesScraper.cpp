/// @file RottenTomatoesScraper.cpp
/// @brief Implementation of Rotten Tomatoes JSON-LD and rating scraper.
#include "RottenTomatoesScraper.h"

#include <cstdint>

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

constexpr std::string_view kDefaultRtBase{"https://www.rottentomatoes.com"};

} // namespace

RottenTomatoesScraper::RottenTomatoesScraper(IHttpClient& http,
                                             RateLimiter* limiter,
                                             ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("rottentomatoes")} {}

ScraperCaps RottenTomatoesScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.metadata = true;
    return caps;
}

void RottenTomatoesScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError RottenTomatoesScraper::search(const ScraperQuery& query,
                                           std::vector<SearchResult>& outResults) {
    outResults.clear();
    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultRtBase} : config_.baseUrl};
    const std::string enc{urlEncode(query.title)};

    HttpRequest req{};
    req.url = base + "/napi/search/all?searchQuery=" + enc;
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "rt:search:" + enc, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    const std::string_view secKey{(query.mediaKind == ScraperMediaKind::TvShow) ? "tvSeries" : "movies"};
    const tfm::file::JsonValue* const items{root.find(secKey)};
    if (items == nullptr || !items->isArray()) {
        return ScraperError::NotFound;
    }

    for (const tfm::file::JsonValue& item : items->arrayVal) {
        SearchResult res{};
        res.title = std::string{item.getString("name")};
        res.year = parseYearPrefix(item.getString("releaseYear"));
        res.externalId = {std::string{item.getString("vanity")},
                          tfm::media::ExternalProvider::Custom, false};
        res.score = computeMatchScore(query.title, query.year, res.title, res.year);
        res.providerId = id_;
        outResults.push_back(std::move(res));
    }
    return ScraperError::Ok;
}

ScraperError RottenTomatoesScraper::fetchMovie(const tfm::media::ExternalId& extId,
                                               const ScrapeOptions&,
                                               tfm::media::Movie& outMovie) {
    if (extId.id.empty()) {
        return ScraperError::NotFound;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultRtBase} : config_.baseUrl};
    HttpRequest req{};
    req.url = base + "/m/" + urlEncode(extId.id);
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "rt:m:" + extId.id, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    std::string_view jsonLd{};
    if (!extractJsonLd(body, jsonLd)) {
        return ScraperError::ParseError;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(jsonLd, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    outMovie = tfm::media::Movie{};
    outMovie.title = std::string{root.getString("name")};
    outMovie.plot = std::string{root.getString("description")};
    outMovie.year = parseYearPrefix(root.getString("dateCreated"));

    // Normalize 0..100 Tomatometer percentage to MediaCore [0.0f, 10.0f].
    if (const tfm::file::JsonValue* const agg{root.find("aggregateRating")}; agg != nullptr && agg->isObject()) {
        const double rawPct{agg->getNumber("ratingValue", -1.0)};
        const float scaled{static_cast<float>(rawPct / 10.0)};
        const auto score{tfm::media::RatingScore::create(scaled)};
        if (score.has_value()) {
            tfm::media::RatingEntry r{};
            r.source = "rottentomatoes";
            r.score = score;
            const std::int64_t votes{agg->getInt64("ratingCount", 0)};
            r.votes = (votes > 0) ? static_cast<std::uint32_t>(votes) : 0U;
            outMovie.ratings.push_back(std::move(r));
        }
    }
    return ScraperError::Ok;
}

ScraperError RottenTomatoesScraper::fetchTvShow(const tfm::media::ExternalId& extId,
                                                const ScrapeOptions&,
                                                tfm::media::TvShow& outShow) {
    if (extId.id.empty()) {
        return ScraperError::NotFound;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultRtBase} : config_.baseUrl};
    HttpRequest req{};
    req.url = base + "/tv/" + urlEncode(extId.id);
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "rt:tv:" + extId.id, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    std::string_view jsonLd{};
    if (!extractJsonLd(body, jsonLd)) {
        return ScraperError::ParseError;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(jsonLd, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    outShow = tfm::media::TvShow{};
    outShow.title = std::string{root.getString("name")};
    outShow.plot = std::string{root.getString("description")};
    outShow.year = parseYearPrefix(root.getString("dateCreated"));
    return ScraperError::Ok;
}

} // namespace tfm::scraper
