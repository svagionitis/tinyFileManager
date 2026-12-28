/// @file MdbListScraper.cpp
/// @brief Implementation of MdbList multi-source rating aggregator scraper.
#include "MdbListScraper.h"

#include <cstdint>

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "IHttpClient.h"
#include "JsonLite.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "ScraperTypes.h"
#include "ScraperUtils.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

namespace {

constexpr std::string_view kDefaultMdbListBase{"https://mdblist.com/api"};

float normalizeRating(std::string_view source, double value, double score100) noexcept {
    if (tfm::file::equalsIgnoreCase(source, "letterboxd") && value > 0.0 && value <= 5.0) {
        return static_cast<float>(value * 2.0);
    }
    if (value > 10.0 && value <= 100.0) {
        return static_cast<float>(value / 10.0);
    }
    if (value > 0.0 && value <= 10.0) {
        return static_cast<float>(value);
    }
    if (score100 > 0.0 && score100 <= 100.0) {
        return static_cast<float>(score100 / 10.0);
    }
    return -1.0F;
}

void parseMdbListRatings(const tfm::file::JsonValue& root, std::vector<tfm::media::RatingEntry>& out) {
    const tfm::file::JsonValue* const arr{root.find("ratings")};
    if (arr == nullptr || !arr->isArray()) {
        return;
    }
    for (const tfm::file::JsonValue& item : arr->arrayVal) {
        if (!item.isObject()) {
            continue;
        }
        const std::string_view src{item.getString("source")};
        if (src.empty()) {
            continue;
        }
        const double val{item.getNumber("value", 0.0)};
        const double sc100{item.getNumber("score", 0.0)};
        const float norm{normalizeRating(src, val, sc100)};
        const auto score{tfm::media::RatingScore::create(norm)};
        if (!score.has_value()) {
            continue;
        }
        tfm::media::RatingEntry re{};
        re.source = std::string{src};
        re.score = score;
        const std::int64_t votes{item.getInt64("votes", 0)};
        re.votes = (votes > 0) ? static_cast<std::uint32_t>(votes) : 0U;
        re.isDefault = tfm::file::equalsIgnoreCase(src, "imdb");
        out.push_back(std::move(re));
    }
}

void parseMdbListIds(const tfm::file::JsonValue& root, std::vector<tfm::media::ExternalId>& out) {
    const std::string_view imdb{root.getString("imdbid")};
    if (!imdb.empty()) {
        out.push_back({std::string{imdb}, tfm::media::ExternalProvider::Imdb, true});
    }
    const std::int64_t tmdb{root.getInt64("tmdbid", 0)};
    if (tmdb > 0) {
        out.push_back({std::to_string(tmdb), tfm::media::ExternalProvider::Tmdb, imdb.empty()});
    }
    const std::int64_t tvdb{root.getInt64("tvdbid", 0)};
    if (tvdb > 0) {
        out.push_back({std::to_string(tvdb), tfm::media::ExternalProvider::Tvdb, false});
    }
    const std::int64_t trakt{root.getInt64("traktid", 0)};
    if (trakt > 0) {
        out.push_back({std::to_string(trakt), tfm::media::ExternalProvider::Trakt, false});
    }
}

std::string buildLookupParam(const tfm::media::ExternalId& extId) {
    if (extId.provider == tfm::media::ExternalProvider::Tmdb) {
        return "&tm=" + urlEncode(extId.id);
    }
    if (extId.provider == tfm::media::ExternalProvider::Tvdb) {
        return "&tv=" + urlEncode(extId.id);
    }
    return "&i=" + urlEncode(extId.id);
}

} // namespace

MdbListScraper::MdbListScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("mdblist")} {}

ScraperCaps MdbListScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.metadata = true;
    return caps;
}

void MdbListScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError MdbListScraper::search(const ScraperQuery& query,
                                    std::vector<SearchResult>& outResults) {
    outResults.clear();
    if (config_.apiKey.empty() || query.title.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultMdbListBase} : config_.baseUrl};
    const std::string enc{urlEncode(query.title)};
    const std::string mediaParam{
        (query.mediaKind == ScraperMediaKind::TvShow) ? "&m=show" : "&m=movie"};

    HttpRequest req{};
    req.url = base + "/?apikey=" + urlEncode(config_.apiKey.raw()) + "&s=" + enc + mediaParam;
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "mdblist:s:" + enc + mediaParam, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    const tfm::file::JsonValue* const arr{root.find("search")};
    if (arr == nullptr || !arr->isArray()) {
        return ScraperError::NotFound;
    }

    for (const tfm::file::JsonValue& item : arr->arrayVal) {
        if (!item.isObject()) {
            continue;
        }
        const std::string_view title{item.getString("title")};
        const std::string_view imdb{item.getString("imdbid")};
        const std::int64_t tmdb{item.getInt64("tmdbid", 0)};
        if (title.empty() || (imdb.empty() && tmdb <= 0)) {
            continue;
        }
        SearchResult sr{};
        sr.title = std::string{title};
        const std::int64_t yr{item.getInt64("year", 0)};
        if (yr >= 1888 && yr <= 2150) {
            sr.year = tfm::media::ReleaseYear::create(static_cast<std::uint16_t>(yr));
        }
        if (!imdb.empty()) {
            sr.externalId = {std::string{imdb}, tfm::media::ExternalProvider::Imdb, true};
        } else {
            sr.externalId = {std::to_string(tmdb), tfm::media::ExternalProvider::Tmdb, true};
        }
        sr.score = computeMatchScore(query.title, query.year, sr.title, sr.year);
        sr.providerId = id_;
        outResults.push_back(std::move(sr));
    }
    return outResults.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

ScraperError MdbListScraper::fetchMovie(const tfm::media::ExternalId& extId,
                                        const ScrapeOptions& opts,
                                        tfm::media::Movie& outMovie) {
    const LanguageCode lang{opts.language};
    (void)lang;
    if (config_.apiKey.empty() || extId.id.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultMdbListBase} : config_.baseUrl};
    const std::string param{buildLookupParam(extId)};
    HttpRequest req{};
    req.url = base + "/?apikey=" + urlEncode(config_.apiKey.raw()) + param + "&m=movie";
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "mdblist:m:" + param, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const std::string_view title{root.getString("title")};
    if (title.empty()) {
        return ScraperError::NotFound;
    }

    outMovie = tfm::media::Movie{};
    outMovie.title = std::string{title};
    outMovie.plot = std::string{root.getString("description")};
    const std::int64_t yr{root.getInt64("year", 0)};
    if (yr >= 1888 && yr <= 2150) {
        outMovie.year = tfm::media::ReleaseYear::create(static_cast<std::uint16_t>(yr));
    }
    const std::int64_t rt{root.getInt64("runtime", 0)};
    if (rt > 0 && rt <= 0xFFFF) {
        outMovie.runtime = tfm::media::RuntimeSeconds::fromMinutes(static_cast<std::uint16_t>(rt));
    }
    parseMdbListIds(root, outMovie.externalIds);
    parseMdbListRatings(root, outMovie.ratings);

    if (const tfm::file::JsonValue* const genres{root.find("genres")}; genres != nullptr && genres->isArray()) {
        for (const tfm::file::JsonValue& g : genres->arrayVal) {
            if (g.isString() && !g.stringVal.empty()) {
                outMovie.genres.push_back(g.stringVal);
            }
        }
    }
    const std::string_view poster{root.getString("poster")};
    if (!poster.empty()) {
        outMovie.artwork.push_back({std::string{poster}, tfm::media::ArtworkKind::Poster});
    }
    return ScraperError::Ok;
}

ScraperError MdbListScraper::fetchTvShow(const tfm::media::ExternalId& extId,
                                         const ScrapeOptions& opts,
                                         tfm::media::TvShow& outShow) {
    const LanguageCode lang{opts.language};
    (void)lang;
    if (config_.apiKey.empty() || extId.id.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultMdbListBase} : config_.baseUrl};
    const std::string param{buildLookupParam(extId)};
    HttpRequest req{};
    req.url = base + "/?apikey=" + urlEncode(config_.apiKey.raw()) + param + "&m=show";
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "mdblist:t:" + param, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const std::string_view title{root.getString("title")};
    if (title.empty()) {
        return ScraperError::NotFound;
    }

    outShow = tfm::media::TvShow{};
    outShow.title = std::string{title};
    outShow.plot = std::string{root.getString("description")};
    outShow.status = std::string{root.getString("status")};
    const std::int64_t yr{root.getInt64("year", 0)};
    if (yr >= 1888 && yr <= 2150) {
        outShow.year = tfm::media::ReleaseYear::create(static_cast<std::uint16_t>(yr));
    }
    parseMdbListIds(root, outShow.externalIds);
    parseMdbListRatings(root, outShow.ratings);

    if (const tfm::file::JsonValue* const genres{root.find("genres")}; genres != nullptr && genres->isArray()) {
        for (const tfm::file::JsonValue& g : genres->arrayVal) {
            if (g.isString() && !g.stringVal.empty()) {
                outShow.genres.push_back(g.stringVal);
            }
        }
    }
    const std::string_view poster{root.getString("poster")};
    if (!poster.empty()) {
        outShow.artwork.push_back({std::string{poster}, tfm::media::ArtworkKind::Poster});
    }
    return ScraperError::Ok;
}

} // namespace tfm::scraper
