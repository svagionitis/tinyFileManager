/// @file ImdbScraper.cpp
/// @brief Implementation of IMDb suggestion JSON and JSON-LD metadata scraper.
#include "ImdbScraper.h"

#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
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

constexpr std::string_view kDefaultImdbBase{"https://www.imdb.com"};
constexpr std::string_view kImdbSuggestBase{"https://v3.sg.media-imdb.com/suggestion"};

} // namespace

ImdbScraper::ImdbScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("imdb")} {}

ScraperCaps ImdbScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.metadata = true;
    return caps;
}

std::vector<ScraperOptionDef> ImdbScraper::configSchema() const {
    return {
        {"includeTvMovie", "Include TV Movies", "Include TV movie results during search.",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(false), {}, 0, 0, true},
        {"includeShort", "Include Shorts", "Include short films during search.",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(false), {}, 0, 0, true},
        {"includeVideoGame", "Include Video Games", "Include video games during search.",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(false), {}, 0, 0, true},
        {"includeAdult", "Include Adult", "Include adult titles during search.",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(false), {}, 0, 0, true},
        {"includeMetacritic", "Include Metacritic", "Include Metacritic score when present.",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(true), {}, 0, 0, true},
        {"localReleaseDate", "Local Release Date", "Prefer release date for configured country.",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(true), {}, 0, 0, true},
        {"includePremiereDate", "Include Premiere Date", "Fall back to premiere date when local release is absent.",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(true), {}, 0, 0, true},
        {"scrapeUncreditedActors", "Uncredited Actors", "Include uncredited cast members.",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(true), {}, 0, 0, true},
        {"scrapeKeywordsPage", "Scrape Keywords Page", "Fetch full keywords page (extra HTTP request).",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(false), {}, 0, 0, true},
        {"maxKeywordCount", "Max Keywords", "Maximum number of keywords/tags to keep.",
         ScraperOptionType::Int, ScraperOptionValue::makeInt(5), {}, 0, 100, true}
    };
}

void ImdbScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError ImdbScraper::search(const ScraperQuery& query,
                                 std::vector<SearchResult>& outResults) {
    outResults.clear();
    if (query.title.empty()) {
        return ScraperError::NotFound;
    }

    const char bucket{tfm::file::toLowerAscii(query.title[0])};
    const std::string enc{urlEncode(query.title)};
    HttpRequest req{};
    req.url = std::string{kImdbSuggestBase} + "/" + std::string(1U, bucket) + "/" + enc + ".json";
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "imdb:suggest:" + enc, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const arr{root.find("d")};
    if (arr == nullptr || !arr->isArray()) {
        return ScraperError::ParseError;
    }

    const bool allowTvMovie{config_.getBool("includeTvMovie", false)};
    const bool allowShort{config_.getBool("includeShort", false)};
    const bool allowVideoGame{config_.getBool("includeVideoGame", false)};

    for (const tfm::file::JsonValue& item : arr->arrayVal) {
        const std::string_view imdbId{item.getString("id")};
        if (imdbId.empty()) {
            continue;
        }
        const std::string_view qType{item.getString("q")};
        if (!allowTvMovie && tfm::file::equalsIgnoreCase(qType, "TV movie")) {
            continue;
        }
        if (!allowShort && tfm::file::equalsIgnoreCase(qType, "short")) {
            continue;
        }
        if (!allowVideoGame && tfm::file::equalsIgnoreCase(qType, "video game")) {
            continue;
        }
        SearchResult res{};
        res.title = std::string{item.getString("l")};
        const std::int64_t yr{item.getInt64("y", 0)};
        if (yr > 0 && yr <= 0xFFFF) {
            res.year = tfm::media::ReleaseYear::create(static_cast<std::uint16_t>(yr));
        }
        if (const tfm::file::JsonValue* const img{item.find("i")}; img != nullptr && img->isObject()) {
            res.posterUrl = std::string{img->getString("imageUrl")};
        }
        res.externalId = {std::string{imdbId}, tfm::media::ExternalProvider::Imdb, true};
        res.score = computeMatchScore(query.title, query.year, res.title, res.year);
        res.providerId = id_;
        outResults.push_back(std::move(res));
    }
    return ScraperError::Ok;
}

ScraperError ImdbScraper::fetchMovie(const tfm::media::ExternalId& extId,
                                     const ScrapeOptions&,
                                     tfm::media::Movie& outMovie) {
    if (extId.id.empty()) {
        return ScraperError::NotFound;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultImdbBase} : config_.baseUrl};
    HttpRequest req{};
    req.url = base + "/title/" + urlEncode(extId.id) + "/";
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "imdb:title:" + extId.id, limiter_, cache_, body)};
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
    outMovie.year = parseYearPrefix(root.getString("datePublished"));
    outMovie.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Imdb, true});

    if (const tfm::file::JsonValue* const genres{root.find("genre")}; genres != nullptr && genres->isArray()) {
        for (const tfm::file::JsonValue& g : genres->arrayVal) {
            if (g.isString() && !g.stringVal.empty()) {
                outMovie.genres.push_back(g.stringVal);
            }
        }
    }

    if (const tfm::file::JsonValue* const agg{root.find("aggregateRating")}; agg != nullptr && agg->isObject()) {
        const auto score{tfm::media::RatingScore::create(
            static_cast<float>(agg->getNumber("ratingValue", 0.0)))};
        if (score.has_value()) {
            tfm::media::RatingEntry r{};
            r.source = "imdb";
            r.score = score;
            const std::int64_t votes{agg->getInt64("ratingCount", 0)};
            r.votes = (votes > 0) ? static_cast<std::uint32_t>(votes) : 0U;
            r.isDefault = true;
            outMovie.ratings.push_back(std::move(r));
        }
    }

    if (const tfm::file::JsonValue* const actors{root.find("actor")}; actors != nullptr && actors->isArray()) {
        for (const tfm::file::JsonValue& a : actors->arrayVal) {
            const std::string_view name{a.getString("name")};
            if (!name.empty()) {
                outMovie.cast.push_back({std::string{name}, "", ""});
            }
        }
    }
    return ScraperError::Ok;
}

ScraperError ImdbScraper::fetchTvShow(const tfm::media::ExternalId& extId,
                                      const ScrapeOptions& opts,
                                      tfm::media::TvShow& outShow) {
    const LanguageCode lang{opts.language};
    tfm::media::Movie tmp{};
    const ScraperError err{fetchMovie(extId, opts, tmp)};
    if (err != ScraperError::Ok) {
        return err;
    }
    outShow = tfm::media::TvShow{};
    outShow.title = std::move(tmp.title);
    outShow.plot = std::move(tmp.plot);
    outShow.year = tmp.year;
    outShow.genres = std::move(tmp.genres);
    outShow.cast = std::move(tmp.cast);
    outShow.externalIds = std::move(tmp.externalIds);
    return ScraperError::Ok;
}

} // namespace tfm::scraper
