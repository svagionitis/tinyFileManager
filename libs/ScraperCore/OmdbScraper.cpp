/// @file OmdbScraper.cpp
/// @brief Implementation of OMDb API metadata scraper.
#include "OmdbScraper.h"

#include <cstddef>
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
#include "ScraperTypes.h"
#include "ScraperUtils.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

namespace {

constexpr std::string_view kDefaultOmdbBase{"https://www.omdbapi.com/"};

void splitCsv(std::string_view csv, std::vector<std::string>& out) {
    std::size_t pos{0U};
    while (pos < csv.size()) {
        const std::size_t comma{csv.find(',', pos)};
        const std::size_t end{(comma == std::string_view::npos) ? csv.size() : comma};
        std::string_view seg{csv.substr(pos, end - pos)};
        while (!seg.empty() && seg.front() == ' ') {
            seg.remove_prefix(1U);
        }
        while (!seg.empty() && seg.back() == ' ') {
            seg.remove_suffix(1U);
        }
        if (!seg.empty() && seg != "N/A") {
            out.emplace_back(seg);
        }
        if (comma == std::string_view::npos) {
            break;
        }
        pos = comma + 1U;
    }
}

std::uint32_t parseVotes(std::string_view raw) noexcept {
    std::uint64_t acc{0U};
    for (char ch : raw) {
        if (ch == ',') {
            continue;
        }
        if (!tfm::file::isAsciiDigit(ch)) {
            return 0U;
        }
        acc = (acc * 10U) + static_cast<std::uint64_t>(ch - '0');
        if (acc > 0xFFFFFFFFULL) {
            return 0xFFFFFFFFU;
        }
    }
    return static_cast<std::uint32_t>(acc);
}

} // namespace

OmdbScraper::OmdbScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("omdb")} {}

ScraperCaps OmdbScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.metadata = true;
    return caps;
}

void OmdbScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError OmdbScraper::search(const ScraperQuery& query,
                                 std::vector<SearchResult>& outResults) {
    outResults.clear();
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultOmdbBase} : config_.baseUrl};
    const std::string enc{urlEncode(query.title)};
    HttpRequest req{};
    req.url = base + "?s=" + enc + "&apikey=" + std::string{config_.apiKey.raw()};
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "omdb:s:" + enc, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    const tfm::file::JsonValue* const arr{root.find("Search")};
    if (arr == nullptr || !arr->isArray()) {
        return ScraperError::NotFound;
    }

    for (const tfm::file::JsonValue& item : arr->arrayVal) {
        SearchResult res{};
        res.title = std::string{item.getString("Title")};
        res.year = parseYearPrefix(item.getString("Year"));
        res.posterUrl = std::string{item.getString("Poster")};
        res.externalId = {std::string{item.getString("imdbID")},
                          tfm::media::ExternalProvider::Imdb, true};
        res.score = computeMatchScore(query.title, query.year, res.title, res.year);
        res.providerId = id_;
        outResults.push_back(std::move(res));
    }
    return ScraperError::Ok;
}

ScraperError OmdbScraper::fetchMovie(const tfm::media::ExternalId& extId,
                                     const ScrapeOptions&,
                                     tfm::media::Movie& outMovie) {
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultOmdbBase} : config_.baseUrl};
    HttpRequest req{};
    req.url = base + "?i=" + urlEncode(extId.id) + "&plot=full&apikey=" +
              std::string{config_.apiKey.raw()};
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "omdb:i:" + extId.id, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    if (tfm::file::equalsIgnoreCase(root.getString("Response"), "False")) {
        return ScraperError::NotFound;
    }

    outMovie = tfm::media::Movie{};
    outMovie.title = std::string{root.getString("Title")};
    outMovie.plot = std::string{root.getString("Plot")};
    outMovie.year = parseYearPrefix(root.getString("Year"));
    outMovie.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Imdb, true});

    splitCsv(root.getString("Genre"), outMovie.genres);
    splitCsv(root.getString("Director"), outMovie.directors);

    const std::string_view ratingStr{root.getString("imdbRating")};
    if (!ratingStr.empty() && ratingStr != "N/A") {
        try {
            const float val{std::stof(std::string{ratingStr})};
            const auto score{tfm::media::RatingScore::create(val)};
            if (score.has_value()) {
                tfm::media::RatingEntry entry{};
                entry.source = "imdb";
                entry.score = score;
                entry.votes = parseVotes(root.getString("imdbVotes"));
                entry.isDefault = true;
                outMovie.ratings.push_back(std::move(entry));
            }
        } catch (...) {
            // Ignore malformed numeric rating field.
        }
    }
    return ScraperError::Ok;
}

ScraperError OmdbScraper::fetchTvShow(const tfm::media::ExternalId& extId,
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
    outShow.externalIds = std::move(tmp.externalIds);
    return ScraperError::Ok;
}

} // namespace tfm::scraper
