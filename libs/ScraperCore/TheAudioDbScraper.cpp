/// @file TheAudioDbScraper.cpp
/// @brief Implementation of TheAudioDB music metadata and artwork scraper.
#include "TheAudioDbScraper.h"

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

constexpr std::string_view kDefaultAudioDbBase{"https://www.theaudiodb.com/api/v1/json"};

std::string buildAudioDbPrefix(const ScraperConfig& cfg) {
    const std::string base{cfg.baseUrl.empty() ? std::string{kDefaultAudioDbBase} : cfg.baseUrl};
    const std::string key{cfg.apiKey.empty() ? "2" : std::string{cfg.apiKey.raw()}};
    return base + "/" + key;
}

} // namespace

TheAudioDbScraper::TheAudioDbScraper(IHttpClient& http,
                                     RateLimiter* limiter,
                                     ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("theaudiodb")} {}

ScraperCaps TheAudioDbScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.music = true;
    caps.artwork = true;
    return caps;
}

void TheAudioDbScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError TheAudioDbScraper::searchMusic(const ScraperQuery& query,
                                            std::vector<SearchResult>& outResults) {
    outResults.clear();
    const std::string enc{urlEncode(query.title)};
    HttpRequest req{};
    req.url = buildAudioDbPrefix(config_) + "/search.php?s=" + enc;
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "tadb:s:" + enc, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const artists{root.find("artists")};
    if (artists == nullptr || !artists->isArray()) {
        return ScraperError::NotFound;
    }

    for (const tfm::file::JsonValue& a : artists->arrayVal) {
        SearchResult res{};
        res.title = std::string{a.getString("strArtist")};
        res.posterUrl = std::string{a.getString("strArtistThumb")};
        res.externalId = {std::string{a.getString("idArtist")},
                          tfm::media::ExternalProvider::Custom, false};
        res.score = computeMatchScore(query.title, query.year, res.title, std::nullopt);
        res.providerId = id_;
        outResults.push_back(std::move(res));
    }
    return ScraperError::Ok;
}

ScraperError TheAudioDbScraper::fetchArtist(const tfm::media::ExternalId& extId,
                                            const ScrapeOptions&,
                                            tfm::media::Artist& outArtist) {
    HttpRequest req{};
    req.url = buildAudioDbPrefix(config_) + "/artist.php?i=" + urlEncode(extId.id);
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "tadb:a:" + extId.id, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const artists{root.find("artists")};
    if (artists == nullptr || !artists->isArray() || artists->arrayVal.empty()) {
        return ScraperError::NotFound;
    }

    const tfm::file::JsonValue& a{artists->arrayVal[0]};
    outArtist = tfm::media::Artist{};
    outArtist.name = std::string{a.getString("strArtist")};
    outArtist.biography = std::string{a.getString("strBiographyEN")};
    const std::string_view genre{a.getString("strGenre")};
    if (!genre.empty()) {
        outArtist.genres.emplace_back(genre);
    }
    if (const std::string_view logo{a.getString("strArtistLogo")}; !logo.empty()) {
        outArtist.artwork.push_back({std::string{logo}, tfm::media::ArtworkKind::ClearLogo});
    }
    if (const std::string_view fanart{a.getString("strArtistFanart")}; !fanart.empty()) {
        outArtist.artwork.push_back({std::string{fanart}, tfm::media::ArtworkKind::Fanart});
    }
    return ScraperError::Ok;
}

ScraperError TheAudioDbScraper::fetchAlbum(const tfm::media::ExternalId& extId,
                                           const ScrapeOptions&,
                                           tfm::media::Album& outAlbum) {
    HttpRequest req{};
    req.url = buildAudioDbPrefix(config_) + "/album.php?m=" + urlEncode(extId.id);
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "tadb:al:" + extId.id, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const albums{root.find("album")};
    if (albums == nullptr || !albums->isArray() || albums->arrayVal.empty()) {
        return ScraperError::NotFound;
    }

    const tfm::file::JsonValue& al{albums->arrayVal[0]};
    outAlbum = tfm::media::Album{};
    outAlbum.title = std::string{al.getString("strAlbum")};
    outAlbum.artistName = std::string{al.getString("strArtist")};
    outAlbum.review = std::string{al.getString("strDescriptionEN")};
    outAlbum.year = parseYearPrefix(al.getString("intYearReleased"));
    if (const std::string_view thumb{al.getString("strAlbumThumb")}; !thumb.empty()) {
        outAlbum.artwork.push_back({std::string{thumb}, tfm::media::ArtworkKind::Poster});
    }
    if (const std::string_view disc{al.getString("strAlbumCDart")}; !disc.empty()) {
        outAlbum.artwork.push_back({std::string{disc}, tfm::media::ArtworkKind::DiscArt});
    }
    return ScraperError::Ok;
}

ScraperError TheAudioDbScraper::fetchSong(const tfm::media::ExternalId& extId,
                                          const ScrapeOptions&,
                                          tfm::media::Song& outSong) {
    HttpRequest req{};
    req.url = buildAudioDbPrefix(config_) + "/track.php?h=" + urlEncode(extId.id);
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "tadb:t:" + extId.id, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const tracks{root.find("track")};
    if (tracks == nullptr || !tracks->isArray() || tracks->arrayVal.empty()) {
        return ScraperError::NotFound;
    }

    const tfm::file::JsonValue& tr{tracks->arrayVal[0]};
    outSong = tfm::media::Song{};
    outSong.title = std::string{tr.getString("strTrack")};
    outSong.artistName = std::string{tr.getString("strArtist")};
    outSong.albumTitle = std::string{tr.getString("strAlbum")};
    return ScraperError::Ok;
}

ScraperError TheAudioDbScraper::fetchArtwork(const tfm::media::ExternalId& extId,
                                             ScraperMediaKind kind,
                                             const ScrapeOptions& opts,
                                             std::vector<tfm::media::ArtworkRef>& outArtwork) {
    const LanguageCode lang{opts.language};
    outArtwork.clear();
    if (kind == ScraperMediaKind::Album) {
        tfm::media::Album al{};
        const ScraperError err{fetchAlbum(extId, opts, al)};
        if (err == ScraperError::Ok) {
            outArtwork = std::move(al.artwork);
        }
        return err;
    }
    tfm::media::Artist ar{};
    const ScraperError err{fetchArtist(extId, opts, ar)};
    if (err == ScraperError::Ok) {
        outArtwork = std::move(ar.artwork);
    }
    return err;
}

ScraperError TheAudioDbScraper::fetchArtworkCandidates(
    const tfm::media::ExternalId& extId,
    ScraperMediaKind kind,
    const ScrapeOptions& opts,
    std::vector<ArtworkCandidate>& outCandidates) {
    const LanguageCode lang{opts.language};
    outCandidates.clear();
    std::vector<tfm::media::ArtworkRef> refs{};
    const ScraperError err{fetchArtwork(extId, kind, opts, refs)};
    if (err != ScraperError::Ok) {
        return err;
    }
    outCandidates.reserve(refs.size());
    for (const tfm::media::ArtworkRef& ref : refs) {
        ArtworkCandidate c{};
        c.url = ref.urlOrPath;
        c.previewUrl = ref.urlOrPath + "/preview";
        c.kind = ref.kind;
        c.providerId = id_;
        outCandidates.push_back(std::move(c));
    }
    return ScraperError::Ok;
}

} // namespace tfm::scraper
