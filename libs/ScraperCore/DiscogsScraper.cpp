/// @file DiscogsScraper.cpp
/// @brief Implementation of Discogs REST JSON API music scraper.
#include "DiscogsScraper.h"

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

constexpr std::string_view kDefaultDiscogsBase{"https://api.discogs.com"};

HttpRequest makeDiscogsReq(const ScraperConfig& cfg, std::string url) {
    HttpRequest req{};
    req.url = std::move(url);
    req.timeoutMs = cfg.timeoutMs;
    req.headers.emplace_back("User-Agent", "tinyFileManager/0.1");
    if (!cfg.apiKey.empty()) {
        req.headers.emplace_back("Authorization", "Discogs token=" + std::string{cfg.apiKey.raw()});
    }
    return req;
}

} // namespace

DiscogsScraper::DiscogsScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("discogs")} {}

ScraperCaps DiscogsScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.music = true;
    return caps;
}

void DiscogsScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError DiscogsScraper::searchMusic(const ScraperQuery& query,
                                         std::vector<SearchResult>& outResults) {
    outResults.clear();
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultDiscogsBase} : config_.baseUrl};
    const std::string enc{urlEncode(query.title)};
    const HttpRequest req{makeDiscogsReq(config_, base + "/database/search?q=" + enc)};

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "discogs:s:" + enc, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const arr{root.find("results")};
    if (arr == nullptr || !arr->isArray()) {
        return ScraperError::ParseError;
    }

    for (const tfm::file::JsonValue& item : arr->arrayVal) {
        SearchResult res{};
        res.title = std::string{item.getString("title")};
        res.posterUrl = std::string{item.getString("cover_image")};
        res.year = parseYearPrefix(item.getString("year"));
        res.externalId = {std::to_string(item.getInt64("id", 0)),
                          tfm::media::ExternalProvider::Discogs, true};
        res.score = computeMatchScore(query.title, query.year, res.title, res.year);
        res.providerId = id_;
        outResults.push_back(std::move(res));
    }
    return ScraperError::Ok;
}

ScraperError DiscogsScraper::fetchArtist(const tfm::media::ExternalId& extId,
                                         const ScrapeOptions&,
                                         tfm::media::Artist& outArtist) {
    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultDiscogsBase} : config_.baseUrl};
    const HttpRequest req{makeDiscogsReq(config_, base + "/artists/" + urlEncode(extId.id))};

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "discogs:a:" + extId.id, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    outArtist = tfm::media::Artist{};
    outArtist.name = std::string{root.getString("name")};
    outArtist.biography = std::string{root.getString("profile")};
    outArtist.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Discogs, true});
    return ScraperError::Ok;
}

ScraperError DiscogsScraper::fetchAlbum(const tfm::media::ExternalId& extId,
                                        const ScrapeOptions&,
                                        tfm::media::Album& outAlbum) {
    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultDiscogsBase} : config_.baseUrl};
    const HttpRequest req{makeDiscogsReq(config_, base + "/releases/" + urlEncode(extId.id))};

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "discogs:r:" + extId.id, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    outAlbum = tfm::media::Album{};
    outAlbum.title = std::string{root.getString("title")};
    const std::int64_t yr{root.getInt64("year", 0)};
    if (yr > 0 && yr <= 0xFFFF) {
        outAlbum.year = tfm::media::ReleaseYear::create(static_cast<std::uint16_t>(yr));
    }
    if (const tfm::file::JsonValue* const genres{root.find("genres")}; genres != nullptr && genres->isArray()) {
        for (const tfm::file::JsonValue& g : genres->arrayVal) {
            if (g.isString() && !g.stringVal.empty()) {
                outAlbum.genres.push_back(g.stringVal);
            }
        }
    }
    if (const tfm::file::JsonValue* const tracks{root.find("tracklist")}; tracks != nullptr && tracks->isArray()) {
        std::uint16_t idx{1U};
        for (const tfm::file::JsonValue& t : tracks->arrayVal) {
            tfm::media::Song s{};
            s.title = std::string{t.getString("title")};
            s.albumTitle = outAlbum.title;
            s.trackNumber = tfm::media::TrackNumber::create(idx);
            outAlbum.songs.push_back(std::move(s));
            ++idx;
        }
    }
    outAlbum.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Discogs, true});
    return ScraperError::Ok;
}

ScraperError DiscogsScraper::fetchSong(const tfm::media::ExternalId&,
                                       const ScrapeOptions&,
                                       tfm::media::Song&) {
    return ScraperError::NotFound;
}

} // namespace tfm::scraper
