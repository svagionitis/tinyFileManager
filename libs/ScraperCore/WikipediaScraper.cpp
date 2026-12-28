/// @file WikipediaScraper.cpp
/// @brief Implementation of Wikipedia REST v1 and MediaWiki JSON scraper.
#include "WikipediaScraper.h"

#include <cstddef>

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

std::string wikiBaseUrl(const ScraperConfig& cfg, LanguageCode lang) {
    if (!cfg.baseUrl.empty()) {
        return cfg.baseUrl;
    }
    return "https://" + std::string{lang.view()} + ".wikipedia.org";
}

std::optional<tfm::media::ReleaseYear> findYearInText(std::string_view text) noexcept {
    if (text.size() < 4U) {
        return std::nullopt;
    }
    const std::size_t limit{text.size() - 4U};
    for (std::size_t idx{0U}; idx <= limit; ++idx) {
        if (!tfm::file::isAsciiDigit(text[idx])) {
            continue;
        }
        if (idx > 0U && tfm::file::isAsciiDigit(text[idx - 1U])) {
            continue;
        }
        if ((idx + 4U) < text.size() && tfm::file::isAsciiDigit(text[idx + 4U])) {
            continue;
        }
        const auto yr{parseYearPrefix(text.substr(idx, 4U))};
        if (yr.has_value()) {
            return yr;
        }
    }
    return std::nullopt;
}

} // namespace

WikipediaScraper::WikipediaScraper(IHttpClient& http,
                                   RateLimiter* limiter,
                                   ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("wikipedia")} {}

ScraperCaps WikipediaScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.metadata = true;
    caps.music = true;
    return caps;
}

void WikipediaScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError WikipediaScraper::search(const ScraperQuery& query,
                                      std::vector<SearchResult>& outResults) {
    outResults.clear();
    if (query.title.empty()) {
        return ScraperError::NotFound;
    }

    const std::string base{wikiBaseUrl(config_, query.options.language)};
    std::string suffix{" film"};
    if (query.mediaKind == ScraperMediaKind::TvShow) {
        suffix = " TV series";
    } else if (query.mediaKind == ScraperMediaKind::Artist) {
        suffix = " musician";
    } else if (query.mediaKind == ScraperMediaKind::Album) {
        suffix = " album";
    } else if (query.mediaKind == ScraperMediaKind::Song) {
        suffix = " song";
    }
    const std::string enc{urlEncode(query.title + suffix)};

    HttpRequest req{};
    req.url = base + "/w/api.php?action=query&list=search&format=json&srsearch=" + enc;
    req.timeoutMs = config_.timeoutMs;

    const std::string cacheKey{"wiki:search:" + std::string{query.options.language.view()} + ":" + enc};
    std::string body{};
    const ScraperError err{fetchCachedGet(http_, id_.view(), req, cacheKey, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const qObj{root.find("query")};
    if (qObj == nullptr || !qObj->isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const arr{qObj->find("search")};
    if (arr == nullptr || !arr->isArray()) {
        return ScraperError::ParseError;
    }

    for (const tfm::file::JsonValue& item : arr->arrayVal) {
        const std::string_view title{item.getString("title")};
        if (title.empty()) {
            continue;
        }
        SearchResult res{};
        res.title = std::string{title};
        res.overview = std::string{item.getString("snippet")};
        res.year = findYearInText(res.overview);
        res.externalId = {std::string{title}, tfm::media::ExternalProvider::Custom, false};
        res.score = computeMatchScore(query.title, query.year, res.title, res.year);
        res.providerId = id_;
        outResults.push_back(std::move(res));
    }
    return ScraperError::Ok;
}

ScraperError WikipediaScraper::fetchMovie(const tfm::media::ExternalId& extId,
                                          const ScrapeOptions& opts,
                                          tfm::media::Movie& outMovie) {
    const LanguageCode lang{opts.language};
    if (extId.id.empty()) {
        return ScraperError::NotFound;
    }

    const std::string base{wikiBaseUrl(config_, lang)};
    const std::string enc{urlEncode(extId.id)};
    HttpRequest req{};
    req.url = base + "/api/rest_v1/page/summary/" + enc;
    req.timeoutMs = config_.timeoutMs;

    const std::string cacheKey{"wiki:summary:" + std::string{lang.view()} + ":" + enc};
    std::string body{};
    const ScraperError err{fetchCachedGet(http_, id_.view(), req, cacheKey, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    outMovie = tfm::media::Movie{};
    outMovie.title = std::string{root.getString("title")};
    outMovie.tagline = std::string{root.getString("description")};
    outMovie.plot = std::string{root.getString("extract")};
    outMovie.year = findYearInText(outMovie.tagline);
    if (!outMovie.year.has_value()) {
        outMovie.year = findYearInText(outMovie.plot);
    }
    outMovie.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Custom, false});

    if (const tfm::file::JsonValue* const thumb{root.find("originalimage")}; thumb != nullptr && thumb->isObject()) {
        const std::string_view src{thumb->getString("source")};
        if (!src.empty()) {
            outMovie.artwork.push_back({std::string{src}, tfm::media::ArtworkKind::Poster});
        }
    }
    return ScraperError::Ok;
}

ScraperError WikipediaScraper::fetchTvShow(const tfm::media::ExternalId& extId,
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
    outShow.artwork = std::move(tmp.artwork);
    outShow.externalIds = std::move(tmp.externalIds);
    return ScraperError::Ok;
}

ScraperError WikipediaScraper::searchMusic(const ScraperQuery& query,
                                           std::vector<SearchResult>& outResults) {
    return search(query, outResults);
}

ScraperError WikipediaScraper::fetchArtist(const tfm::media::ExternalId& extId,
                                           const ScrapeOptions& opts,
                                           tfm::media::Artist& outArtist) {
    const LanguageCode lang{opts.language};
    tfm::media::Movie tmp{};
    const ScraperError err{fetchMovie(extId, opts, tmp)};
    if (err != ScraperError::Ok) {
        return err;
    }
    outArtist = tfm::media::Artist{};
    outArtist.name = std::move(tmp.title);
    outArtist.biography = std::move(tmp.plot);
    outArtist.artwork = std::move(tmp.artwork);
    outArtist.externalIds = std::move(tmp.externalIds);
    return ScraperError::Ok;
}

ScraperError WikipediaScraper::fetchAlbum(const tfm::media::ExternalId& extId,
                                          const ScrapeOptions& opts,
                                          tfm::media::Album& outAlbum) {
    const LanguageCode lang{opts.language};
    tfm::media::Movie tmp{};
    const ScraperError err{fetchMovie(extId, opts, tmp)};
    if (err != ScraperError::Ok) {
        return err;
    }
    outAlbum = tfm::media::Album{};
    outAlbum.title = std::move(tmp.title);
    outAlbum.review = std::move(tmp.plot);
    outAlbum.year = tmp.year;
    outAlbum.artwork = std::move(tmp.artwork);
    outAlbum.externalIds = std::move(tmp.externalIds);
    return ScraperError::Ok;
}

ScraperError WikipediaScraper::fetchSong(const tfm::media::ExternalId& extId,
                                         const ScrapeOptions& opts,
                                         tfm::media::Song& outSong) {
    const LanguageCode lang{opts.language};
    tfm::media::Movie tmp{};
    const ScraperError err{fetchMovie(extId, opts, tmp)};
    if (err != ScraperError::Ok) {
        return err;
    }
    outSong = tfm::media::Song{};
    outSong.title = std::move(tmp.title);
    outSong.year = tmp.year;
    outSong.externalIds = std::move(tmp.externalIds);
    return ScraperError::Ok;
}

} // namespace tfm::scraper
