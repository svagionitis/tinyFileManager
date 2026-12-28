/// @file MusicBrainzScraper.cpp
/// @brief Implementation of MusicBrainz WS/2 JSON API scraper.
#include "MusicBrainzScraper.h"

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

constexpr std::string_view kDefaultMbBase{"https://musicbrainz.org/ws/2"};
constexpr std::string_view kCoverArtBase{"https://coverartarchive.org/release/"};

HttpRequest makeMbReq(const ScraperConfig& cfg, std::string url) {
    HttpRequest req{};
    req.url = std::move(url);
    req.timeoutMs = cfg.timeoutMs;
    req.headers.emplace_back("User-Agent", "tinyFileManager/0.1 (https://github.com/tinyFileManager)");
    req.headers.emplace_back("Accept", "application/json");
    return req;
}

} // namespace

MusicBrainzScraper::MusicBrainzScraper(IHttpClient& http,
                                       RateLimiter* limiter,
                                       ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("musicbrainz")} {}

ScraperCaps MusicBrainzScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.music = true;
    return caps;
}

void MusicBrainzScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError MusicBrainzScraper::searchMusic(const ScraperQuery& query,
                                             std::vector<SearchResult>& outResults) {
    outResults.clear();
    if (query.title.empty()) {
        return ScraperError::NotFound;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultMbBase} : config_.baseUrl};
    std::string endpoint{"recording"};
    std::string listKey{"recordings"};
    std::string nameKey{"title"};
    if (query.mediaKind == ScraperMediaKind::Artist) {
        endpoint = "artist";
        listKey = "artists";
        nameKey = "name";
    } else if (query.mediaKind == ScraperMediaKind::Album) {
        endpoint = "release";
        listKey = "releases";
        nameKey = "title";
    }

    const std::string enc{urlEncode(query.title)};
    const HttpRequest req{makeMbReq(config_, base + "/" + endpoint + "?query=" + enc + "&fmt=json")};

    std::string body{};
    const ScraperError err{fetchCachedGet(
        http_, id_.view(), req, "mb:search:" + endpoint + ":" + enc, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const arr{root.find(listKey)};
    if (arr == nullptr || !arr->isArray()) {
        return ScraperError::ParseError;
    }

    for (const tfm::file::JsonValue& item : arr->arrayVal) {
        SearchResult res{};
        res.title = std::string{item.getString(nameKey)};
        res.year = parseYearPrefix(item.getString("date"));
        res.externalId = {std::string{item.getString("id")},
                          tfm::media::ExternalProvider::MusicBrainz, true};
        res.score = computeMatchScore(query.title, query.year, res.title, res.year);
        res.providerId = id_;
        outResults.push_back(std::move(res));
    }
    return ScraperError::Ok;
}

ScraperError MusicBrainzScraper::fetchArtist(const tfm::media::ExternalId& extId,
                                             const ScrapeOptions&,
                                             tfm::media::Artist& outArtist) {
    if (extId.id.empty()) {
        return ScraperError::NotFound;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultMbBase} : config_.baseUrl};
    const HttpRequest req{
        makeMbReq(config_, base + "/artist/" + urlEncode(extId.id) + "?inc=genres&fmt=json")};

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "mb:artist:" + extId.id, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    outArtist = tfm::media::Artist{};
    outArtist.name = std::string{root.getString("name")};
    outArtist.sortName = std::string{root.getString("sort-name")};
    outArtist.externalIds.push_back({extId.id, tfm::media::ExternalProvider::MusicBrainz, true});
    if (const tfm::file::JsonValue* const genres{root.find("genres")}; genres != nullptr && genres->isArray()) {
        for (const tfm::file::JsonValue& g : genres->arrayVal) {
            const std::string_view name{g.getString("name")};
            if (!name.empty()) {
                outArtist.genres.emplace_back(name);
            }
        }
    }
    return ScraperError::Ok;
}

ScraperError MusicBrainzScraper::fetchAlbum(const tfm::media::ExternalId& extId,
                                            const ScrapeOptions&,
                                            tfm::media::Album& outAlbum) {
    if (extId.id.empty()) {
        return ScraperError::NotFound;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultMbBase} : config_.baseUrl};
    const HttpRequest req{
        makeMbReq(config_, base + "/release/" + urlEncode(extId.id) + "?inc=recordings+artists&fmt=json")};

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "mb:release:" + extId.id, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    outAlbum = tfm::media::Album{};
    outAlbum.title = std::string{root.getString("title")};
    outAlbum.year = parseYearPrefix(root.getString("date"));
    outAlbum.externalIds.push_back({extId.id, tfm::media::ExternalProvider::MusicBrainz, true});
    outAlbum.artwork.push_back({std::string{kCoverArtBase} + extId.id + "/front",
                                tfm::media::ArtworkKind::Poster});

    if (const tfm::file::JsonValue* const credits{root.find("artist-credit")};
        credits != nullptr && credits->isArray() && !credits->arrayVal.empty()) {
        outAlbum.artistName = std::string{credits->arrayVal[0].getString("name")};
    }

    if (const tfm::file::JsonValue* const media{root.find("media")}; media != nullptr && media->isArray()) {
        std::uint16_t discIdx{1U};
        for (const tfm::file::JsonValue& medium : media->arrayVal) {
            const tfm::file::JsonValue* const tracks{medium.find("tracks")};
            if (tracks == nullptr || !tracks->isArray()) {
                ++discIdx;
                continue;
            }
            for (const tfm::file::JsonValue& trk : tracks->arrayVal) {
                tfm::media::Song s{};
                s.title = std::string{trk.getString("title")};
                s.artistName = outAlbum.artistName;
                s.albumTitle = outAlbum.title;
                s.year = outAlbum.year;
                const std::int64_t posVal{trk.getInt64("position", 0)};
                if (posVal > 0 && posVal <= 0xFFFF) {
                    s.trackNumber = tfm::media::TrackNumber::create(static_cast<std::uint16_t>(posVal));
                }
                s.discNumber = tfm::media::DiscNumber::create(discIdx);
                const std::int64_t lenMs{trk.getInt64("length", 0)};
                if (lenMs > 0) {
                    s.durationSec = static_cast<std::uint32_t>(lenMs / 1000);
                }
                outAlbum.songs.push_back(std::move(s));
            }
            ++discIdx;
        }
    }
    return ScraperError::Ok;
}

ScraperError MusicBrainzScraper::fetchSong(const tfm::media::ExternalId& extId,
                                           const ScrapeOptions&,
                                           tfm::media::Song& outSong) {
    if (extId.id.empty()) {
        return ScraperError::NotFound;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultMbBase} : config_.baseUrl};
    const HttpRequest req{
        makeMbReq(config_, base + "/recording/" + urlEncode(extId.id) + "?inc=artists+releases&fmt=json")};

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "mb:rec:" + extId.id, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    outSong = tfm::media::Song{};
    outSong.title = std::string{root.getString("title")};
    const std::int64_t lenMs{root.getInt64("length", 0)};
    if (lenMs > 0) {
        outSong.durationSec = static_cast<std::uint32_t>(lenMs / 1000);
    }
    if (const tfm::file::JsonValue* const credits{root.find("artist-credit")};
        credits != nullptr && credits->isArray() && !credits->arrayVal.empty()) {
        outSong.artistName = std::string{credits->arrayVal[0].getString("name")};
    }
    if (const tfm::file::JsonValue* const rels{root.find("releases")};
        rels != nullptr && rels->isArray() && !rels->arrayVal.empty()) {
        outSong.albumTitle = std::string{rels->arrayVal[0].getString("title")};
        outSong.year = parseYearPrefix(rels->arrayVal[0].getString("date"));
    }
    outSong.externalIds.push_back({extId.id, tfm::media::ExternalProvider::MusicBrainz, true});
    return ScraperError::Ok;
}

} // namespace tfm::scraper
