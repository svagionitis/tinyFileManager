/// @file LastFmScraper.cpp
/// @brief Implementation of Last.fm 2.0 JSON API music scraper.
#include "LastFmScraper.h"

#include <cstdint>

#include <optional>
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

constexpr std::string_view kDefaultLastFmBase{"https://ws.audioscrobbler.com/2.0/"};

} // namespace

LastFmScraper::LastFmScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("lastfm")} {}

ScraperCaps LastFmScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.music = true;
    return caps;
}

void LastFmScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError LastFmScraper::searchMusic(const ScraperQuery& query,
                                        std::vector<SearchResult>& outResults) {
    outResults.clear();
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultLastFmBase} : config_.baseUrl};
    const std::string enc{urlEncode(query.title)};
    HttpRequest req{};
    req.url = base + "?method=track.search&track=" + enc + "&format=json&api_key=" +
              std::string{config_.apiKey.raw()};
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "lastfm:s:" + enc, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const resObj{root.find("results")};
    const tfm::file::JsonValue* const matches{(resObj != nullptr) ? resObj->find("trackmatches") : nullptr};
    const tfm::file::JsonValue* const tracks{(matches != nullptr) ? matches->find("track") : nullptr};
    if (tracks == nullptr || !tracks->isArray()) {
        return ScraperError::ParseError;
    }

    for (const tfm::file::JsonValue& t : tracks->arrayVal) {
        SearchResult res{};
        res.title = std::string{t.getString("name")};
        res.externalId = {std::string{t.getString("mbid")},
                          tfm::media::ExternalProvider::MusicBrainz, false};
        res.score = computeMatchScore(query.title, query.year, res.title, std::nullopt);
        res.providerId = id_;
        outResults.push_back(std::move(res));
    }
    return ScraperError::Ok;
}

ScraperError LastFmScraper::fetchArtist(const tfm::media::ExternalId& extId,
                                        const ScrapeOptions&,
                                        tfm::media::Artist& outArtist) {
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultLastFmBase} : config_.baseUrl};
    HttpRequest req{};
    req.url = base + "?method=artist.getInfo&mbid=" + urlEncode(extId.id) +
              "&format=json&api_key=" + std::string{config_.apiKey.raw()};
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "lastfm:a:" + extId.id, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const artist{root.find("artist")};
    if (artist == nullptr || !artist->isObject()) {
        return ScraperError::NotFound;
    }

    outArtist = tfm::media::Artist{};
    outArtist.name = std::string{artist->getString("name")};
    if (const tfm::file::JsonValue* const bio{artist->find("bio")}; bio != nullptr && bio->isObject()) {
        outArtist.biography = std::string{bio->getString("summary")};
    }
    if (const tfm::file::JsonValue* const tags{artist->find("tags")}; tags != nullptr && tags->isObject()) {
        if (const tfm::file::JsonValue* const arr{tags->find("tag")}; arr != nullptr && arr->isArray()) {
            for (const tfm::file::JsonValue& t : arr->arrayVal) {
                const std::string_view name{t.getString("name")};
                if (!name.empty()) {
                    outArtist.genres.emplace_back(name);
                }
            }
        }
    }
    outArtist.externalIds.push_back({extId.id, tfm::media::ExternalProvider::MusicBrainz, true});
    return ScraperError::Ok;
}

ScraperError LastFmScraper::fetchAlbum(const tfm::media::ExternalId& extId,
                                       const ScrapeOptions&,
                                       tfm::media::Album& outAlbum) {
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultLastFmBase} : config_.baseUrl};
    HttpRequest req{};
    req.url = base + "?method=album.getInfo&mbid=" + urlEncode(extId.id) +
              "&format=json&api_key=" + std::string{config_.apiKey.raw()};
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "lastfm:al:" + extId.id, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const album{root.find("album")};
    if (album == nullptr || !album->isObject()) {
        return ScraperError::NotFound;
    }

    outAlbum = tfm::media::Album{};
    outAlbum.title = std::string{album->getString("name")};
    outAlbum.artistName = std::string{album->getString("artist")};
    if (const tfm::file::JsonValue* const wiki{album->find("wiki")}; wiki != nullptr && wiki->isObject()) {
        outAlbum.review = std::string{wiki->getString("summary")};
    }
    return ScraperError::Ok;
}

ScraperError LastFmScraper::fetchSong(const tfm::media::ExternalId& extId,
                                      const ScrapeOptions&,
                                      tfm::media::Song& outSong) {
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultLastFmBase} : config_.baseUrl};
    HttpRequest req{};
    req.url = base + "?method=track.getInfo&mbid=" + urlEncode(extId.id) +
              "&format=json&api_key=" + std::string{config_.apiKey.raw()};
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "lastfm:t:" + extId.id, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const track{root.find("track")};
    if (track == nullptr || !track->isObject()) {
        return ScraperError::NotFound;
    }

    outSong = tfm::media::Song{};
    outSong.title = std::string{track->getString("name")};
    if (const tfm::file::JsonValue* const art{track->find("artist")}; art != nullptr && art->isObject()) {
        outSong.artistName = std::string{art->getString("name")};
    }
    const std::int64_t durMs{track->getInt64("duration", 0)};
    if (durMs > 0) {
        outSong.durationSec = static_cast<std::uint32_t>(durMs / 1000);
    }
    return ScraperError::Ok;
}

} // namespace tfm::scraper
