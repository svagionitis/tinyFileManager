/// @file DeezerScraper.cpp
/// @brief Implementation of Deezer keyless REST JSON music scraper.
#include "DeezerScraper.h"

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

constexpr std::string_view kDefaultDeezerBase{"https://api.deezer.com"};

} // namespace

DeezerScraper::DeezerScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("deezer")} {}

ScraperCaps DeezerScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.music = true;
    return caps;
}

void DeezerScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError DeezerScraper::searchMusic(const ScraperQuery& query,
                                        std::vector<SearchResult>& outResults) {
    outResults.clear();
    if (query.title.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultDeezerBase} : config_.baseUrl};
    const std::string enc{urlEncode(query.title)};
    std::string endpoint{"album"};
    if (query.mediaKind == ScraperMediaKind::Artist) {
        endpoint = "artist";
    } else if (query.mediaKind == ScraperMediaKind::Song) {
        endpoint = "track";
    }

    HttpRequest req{};
    req.url = base + "/search/" + endpoint + "?q=" + enc;
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "deezer:s:" + endpoint + ":" + enc, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const arr{root.find("data")};
    if (arr == nullptr || !arr->isArray()) {
        return ScraperError::NotFound;
    }

    for (const tfm::file::JsonValue& item : arr->arrayVal) {
        if (!item.isObject()) {
            continue;
        }
        const std::int64_t idVal{item.getInt64("id", 0)};
        const std::string_view title{
            (query.mediaKind == ScraperMediaKind::Artist)
                ? item.getString("name")
                : item.getString("title")};
        if (idVal <= 0 || title.empty()) {
            continue;
        }
        SearchResult sr{};
        sr.title = std::string{title};
        const std::string_view cov{item.getString("cover_xl")};
        const std::string_view pic{item.getString("picture_xl")};
        sr.posterUrl = std::string{!cov.empty() ? cov : pic};
        sr.externalId = {std::to_string(idVal), tfm::media::ExternalProvider::Deezer, true};
        sr.score = computeMatchScore(query.title, query.year, sr.title, std::nullopt);
        sr.providerId = id_;
        outResults.push_back(std::move(sr));
    }
    return outResults.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

ScraperError DeezerScraper::fetchArtist(const tfm::media::ExternalId& extId,
                                        const ScrapeOptions& opts,
                                        tfm::media::Artist& outArtist) {
    const LanguageCode lang{opts.language};
    (void)lang;
    if (extId.id.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultDeezerBase} : config_.baseUrl};
    const std::string encId{urlEncode(extId.id)};
    HttpRequest req{};
    req.url = base + "/artist/" + encId;
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "deezer:ar:" + encId, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const std::string_view name{root.getString("name")};
    if (name.empty()) {
        return ScraperError::NotFound;
    }

    outArtist = tfm::media::Artist{};
    outArtist.name = std::string{name};
    outArtist.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Deezer, true});
    const std::string_view pic{root.getString("picture_xl")};
    if (!pic.empty()) {
        outArtist.artwork.push_back({std::string{pic}, tfm::media::ArtworkKind::Poster});
    }
    return ScraperError::Ok;
}

ScraperError DeezerScraper::fetchAlbum(const tfm::media::ExternalId& extId,
                                       const ScrapeOptions& opts,
                                       tfm::media::Album& outAlbum) {
    const LanguageCode lang{opts.language};
    (void)lang;
    if (extId.id.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultDeezerBase} : config_.baseUrl};
    const std::string encId{urlEncode(extId.id)};
    HttpRequest req{};
    req.url = base + "/album/" + encId;
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "deezer:al:" + encId, limiter_, cache_, body)};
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

    outAlbum = tfm::media::Album{};
    outAlbum.title = std::string{title};
    if (const tfm::file::JsonValue* const art{root.find("artist")}; art != nullptr && art->isObject()) {
        outAlbum.artistName = std::string{art->getString("name")};
    }
    outAlbum.year = parseYearPrefix(root.getString("release_date"));
    outAlbum.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Deezer, true});

    const std::string_view cov{root.getString("cover_xl")};
    if (!cov.empty()) {
        outAlbum.artwork.push_back({std::string{cov}, tfm::media::ArtworkKind::Poster});
    }

    if (const tfm::file::JsonValue* const gObj{root.find("genres")}; gObj != nullptr && gObj->isObject()) {
        if (const tfm::file::JsonValue* const gArr{gObj->find("data")}; gArr != nullptr && gArr->isArray()) {
            for (const tfm::file::JsonValue& g : gArr->arrayVal) {
                const std::string_view nm{g.getString("name")};
                if (!nm.empty()) {
                    outAlbum.genres.emplace_back(nm);
                }
            }
        }
    }

    if (const tfm::file::JsonValue* const tObj{root.find("tracks")}; tObj != nullptr && tObj->isObject()) {
        if (const tfm::file::JsonValue* const tArr{tObj->find("data")}; tArr != nullptr && tArr->isArray()) {
            std::uint16_t pos{1U};
            for (const tfm::file::JsonValue& t : tArr->arrayVal) {
                if (!t.isObject()) {
                    continue;
                }
                tfm::media::Song s{};
                s.title = std::string{t.getString("title")};
                s.artistName = outAlbum.artistName;
                s.albumTitle = outAlbum.title;
                const std::int64_t tp{t.getInt64("track_position", static_cast<std::int64_t>(pos))};
                if (tp > 0 && tp <= 0xFFFF) {
                    s.trackNumber = tfm::media::TrackNumber::create(static_cast<std::uint16_t>(tp));
                }
                const std::int64_t dur{t.getInt64("duration", 0)};
                if (dur > 0) {
                    s.durationSec = static_cast<std::uint32_t>(dur);
                }
                if (!s.title.empty()) {
                    outAlbum.songs.push_back(std::move(s));
                    ++pos;
                }
            }
        }
    }
    return ScraperError::Ok;
}

ScraperError DeezerScraper::fetchSong(const tfm::media::ExternalId& extId,
                                      const ScrapeOptions& opts,
                                      tfm::media::Song& outSong) {
    const LanguageCode lang{opts.language};
    (void)lang;
    if (extId.id.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultDeezerBase} : config_.baseUrl};
    const std::string encId{urlEncode(extId.id)};
    HttpRequest req{};
    req.url = base + "/track/" + encId;
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "deezer:tr:" + encId, limiter_, cache_, body)};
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

    outSong = tfm::media::Song{};
    outSong.title = std::string{title};
    if (const tfm::file::JsonValue* const art{root.find("artist")}; art != nullptr && art->isObject()) {
        outSong.artistName = std::string{art->getString("name")};
    }
    if (const tfm::file::JsonValue* const alb{root.find("album")}; alb != nullptr && alb->isObject()) {
        outSong.albumTitle = std::string{alb->getString("title")};
    }
    const std::int64_t tp{root.getInt64("track_position", 0)};
    if (tp > 0 && tp <= 0xFFFF) {
        outSong.trackNumber = tfm::media::TrackNumber::create(static_cast<std::uint16_t>(tp));
    }
    const std::int64_t dur{root.getInt64("duration", 0)};
    if (dur > 0) {
        outSong.durationSec = static_cast<std::uint32_t>(dur);
    }
    outSong.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Deezer, true});
    return ScraperError::Ok;
}

} // namespace tfm::scraper
