/// @file TmdbScraper.cpp
/// @brief Implementation of TMDb v3 metadata and artwork scraper.
#include "TmdbScraper.h"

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

constexpr std::string_view kDefaultTmdbBase{"https://api.themoviedb.org/3"};
constexpr std::string_view kTmdbImageBase{"https://image.tmdb.org/t/p/original"};

std::string buildBaseUrl(const ScraperConfig& cfg) {
    return cfg.baseUrl.empty() ? std::string{kDefaultTmdbBase} : cfg.baseUrl;
}

} // namespace

TmdbScraper::TmdbScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("tmdb")} {}

ScraperCaps TmdbScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.metadata = true;
    caps.artwork = true;
    return caps;
}

void TmdbScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError TmdbScraper::search(const ScraperQuery& query,
                                 std::vector<SearchResult>& outResults) {
    outResults.clear();
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }

    const std::string kindSeg{(query.mediaKind == ScraperMediaKind::TvShow) ? "tv" : "movie"};
    const std::string encodedTitle{urlEncode(query.title)};
    const std::string langStr{query.language.view()};

    std::string url{buildBaseUrl(config_) + "/search/" + kindSeg + "?query=" + encodedTitle +
                    "&language=" + langStr + "&api_key=" + std::string{config_.apiKey.raw()}};
    std::string cacheKey{"tmdb:search:" + kindSeg + ":" + langStr + ":" + encodedTitle};
    if (query.year.has_value()) {
        const std::string yrStr{std::to_string(query.year->value())};
        url += "&year=" + yrStr;
        cacheKey += ":" + yrStr;
    }

    HttpRequest req{};
    req.url = std::move(url);
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{fetchCachedGet(http_, id_.view(), req, cacheKey, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    JsonValue root{};
    if (JsonLite::parse(body, root) != JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    const JsonValue* const results{root.find("results")};
    if (results == nullptr || !results->isArray()) {
        return ScraperError::ParseError;
    }

    for (const JsonValue& item : results->arrayVal) {
        if (!item.isObject()) {
            continue;
        }
        SearchResult res{};
        const std::string_view titleKey{(query.mediaKind == ScraperMediaKind::TvShow) ? "name" : "title"};
        const std::string_view origKey{(query.mediaKind == ScraperMediaKind::TvShow) ? "original_name" : "original_title"};
        const std::string_view dateKey{(query.mediaKind == ScraperMediaKind::TvShow) ? "first_air_date" : "release_date"};

        res.title = std::string{item.getString(titleKey)};
        res.originalTitle = std::string{item.getString(origKey)};
        res.overview = std::string{item.getString("overview")};
        const std::string_view poster{item.getString("poster_path")};
        if (!poster.empty()) {
            res.posterUrl = std::string{kTmdbImageBase} + std::string{poster};
        }
        res.year = parseYearPrefix(item.getString(dateKey));
        res.externalId.provider = tfm::media::ExternalProvider::Tmdb;
        res.externalId.id = std::to_string(item.getInt64("id", 0));
        res.externalId.isDefault = true;
        res.score = computeMatchScore(query.title, query.year, res.title, res.year);
        res.providerId = id_;
        outResults.push_back(std::move(res));
    }

    return ScraperError::Ok;
}

ScraperError TmdbScraper::fetchMovie(const tfm::media::ExternalId& extId,
                                     LanguageCode lang,
                                     tfm::media::Movie& outMovie) {
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }
    if (extId.id.empty()) {
        return ScraperError::NotFound;
    }

    const std::string langStr{lang.view()};
    HttpRequest req{};
    req.url = buildBaseUrl(config_) + "/movie/" + urlEncode(extId.id) +
              "?language=" + langStr + "&api_key=" + std::string{config_.apiKey.raw()};
    req.timeoutMs = config_.timeoutMs;

    const std::string cacheKey{"tmdb:movie:" + langStr + ":" + extId.id};
    std::string body{};
    const ScraperError err{fetchCachedGet(http_, id_.view(), req, cacheKey, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    JsonValue root{};
    if (JsonLite::parse(body, root) != JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    outMovie = tfm::media::Movie{};
    outMovie.title = std::string{root.getString("title")};
    outMovie.originalTitle = std::string{root.getString("original_title")};
    outMovie.tagline = std::string{root.getString("tagline")};
    outMovie.plot = std::string{root.getString("overview")};
    outMovie.year = parseYearPrefix(root.getString("release_date"));

    const std::int64_t runtimeVal{root.getInt64("runtime", 0)};
    if (runtimeVal > 0 && runtimeVal <= 0xFFFF) {
        outMovie.runtime = tfm::media::RuntimeMinutes::create(static_cast<std::uint16_t>(runtimeVal));
    }

    const auto score{tfm::media::RatingScore::create(static_cast<float>(root.getNumber("vote_average", 0.0)))};
    if (score.has_value()) {
        tfm::media::RatingEntry r{};
        r.source = "tmdb";
        r.score = score;
        const std::int64_t votes{root.getInt64("vote_count", 0)};
        r.votes = (votes > 0) ? static_cast<std::uint32_t>(votes) : 0U;
        r.isDefault = true;
        outMovie.ratings.push_back(std::move(r));
    }

    outMovie.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Tmdb, true});
    const std::string_view imdbId{root.getString("imdb_id")};
    if (!imdbId.empty()) {
        outMovie.externalIds.push_back({std::string{imdbId}, tfm::media::ExternalProvider::Imdb, false});
    }

    if (const JsonValue* const genres{root.find("genres")}; genres != nullptr && genres->isArray()) {
        for (const JsonValue& g : genres->arrayVal) {
            const std::string_view name{g.getString("name")};
            if (!name.empty()) {
                outMovie.genres.emplace_back(name);
            }
        }
    }

    const std::string_view poster{root.getString("poster_path")};
    if (!poster.empty()) {
        outMovie.artwork.push_back({std::string{kTmdbImageBase} + std::string{poster},
                                    tfm::media::ArtworkKind::Poster});
    }
    const std::string_view backdrop{root.getString("backdrop_path")};
    if (!backdrop.empty()) {
        outMovie.artwork.push_back({std::string{kTmdbImageBase} + std::string{backdrop},
                                    tfm::media::ArtworkKind::Fanart});
    }

    return ScraperError::Ok;
}

ScraperError TmdbScraper::fetchTvShow(const tfm::media::ExternalId& extId,
                                      LanguageCode lang,
                                      tfm::media::TvShow& outShow) {
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }
    if (extId.id.empty()) {
        return ScraperError::NotFound;
    }

    const std::string langStr{lang.view()};
    HttpRequest req{};
    req.url = buildBaseUrl(config_) + "/tv/" + urlEncode(extId.id) +
              "?language=" + langStr + "&api_key=" + std::string{config_.apiKey.raw()};
    req.timeoutMs = config_.timeoutMs;

    const std::string cacheKey{"tmdb:tv:" + langStr + ":" + extId.id};
    std::string body{};
    const ScraperError err{fetchCachedGet(http_, id_.view(), req, cacheKey, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    JsonValue root{};
    if (JsonLite::parse(body, root) != JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    outShow = tfm::media::TvShow{};
    outShow.title = std::string{root.getString("name")};
    outShow.originalTitle = std::string{root.getString("original_name")};
    outShow.plot = std::string{root.getString("overview")};
    outShow.status = std::string{root.getString("status")};
    outShow.year = parseYearPrefix(root.getString("first_air_date"));
    outShow.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Tmdb, true});

    if (const JsonValue* const genres{root.find("genres")}; genres != nullptr && genres->isArray()) {
        for (const JsonValue& g : genres->arrayVal) {
            const std::string_view name{g.getString("name")};
            if (!name.empty()) {
                outShow.genres.emplace_back(name);
            }
        }
    }
    return ScraperError::Ok;
}

ScraperError TmdbScraper::fetchArtwork(const tfm::media::ExternalId& extId,
                                       ScraperMediaKind kind,
                                       LanguageCode lang,
                                       std::vector<tfm::media::ArtworkRef>& outArtwork) {
    outArtwork.clear();
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }
    const std::string kindSeg{(kind == ScraperMediaKind::TvShow) ? "tv" : "movie"};
    HttpRequest req{};
    req.url = buildBaseUrl(config_) + "/" + kindSeg + "/" + urlEncode(extId.id) +
              "/images?include_image_language=" + std::string{lang.view()} +
              "&api_key=" + std::string{config_.apiKey.raw()};
    req.timeoutMs = config_.timeoutMs;

    const std::string cacheKey{"tmdb:art:" + kindSeg + ":" + extId.id};
    std::string body{};
    const ScraperError err{fetchCachedGet(http_, id_.view(), req, cacheKey, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    JsonValue root{};
    if (JsonLite::parse(body, root) != JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    if (const JsonValue* const posters{root.find("posters")}; posters != nullptr && posters->isArray()) {
        for (const JsonValue& p : posters->arrayVal) {
            const std::string_view fp{p.getString("file_path")};
            if (!fp.empty()) {
                outArtwork.push_back({std::string{kTmdbImageBase} + std::string{fp},
                                      tfm::media::ArtworkKind::Poster});
            }
        }
    }
    if (const JsonValue* const backdrops{root.find("backdrops")}; backdrops != nullptr && backdrops->isArray()) {
        for (const JsonValue& b : backdrops->arrayVal) {
            const std::string_view fp{b.getString("file_path")};
            if (!fp.empty()) {
                outArtwork.push_back({std::string{kTmdbImageBase} + std::string{fp},
                                      tfm::media::ArtworkKind::Fanart});
            }
        }
    }
    return ScraperError::Ok;
}

} // namespace tfm::scraper
