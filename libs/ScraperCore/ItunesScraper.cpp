/// @file ItunesScraper.cpp
/// @brief Implementation of Apple iTunes Search API keyless multi-domain scraper.
#include "ItunesScraper.h"

#include <cstddef>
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

constexpr std::string_view kDefaultItunesBase{"https://itunes.apple.com"};

std::string upscaleArtworkUrl(std::string_view url) {
    std::string out{url};
    const std::size_t pos{out.rfind("100x100bb")};
    if (pos != std::string::npos) {
        out.replace(pos, 9U, "1200x1200bb");
    }
    return out;
}

} // namespace

ItunesScraper::ItunesScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("itunes")} {}

ScraperCaps ItunesScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.metadata = true;
    caps.music = true;
    return caps;
}

void ItunesScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError ItunesScraper::search(const ScraperQuery& query,
                                   std::vector<SearchResult>& outResults) {
    outResults.clear();
    if (query.title.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultItunesBase} : config_.baseUrl};
    const std::string enc{urlEncode(query.title)};
    const std::string media{(query.mediaKind == ScraperMediaKind::TvShow) ? "tvShow" : "movie"};
    HttpRequest req{};
    req.url = base + "/search?term=" + enc + "&media=" + media + "&limit=10";
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "itunes:s:" + media + ":" + enc, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const arr{root.find("results")};
    if (arr == nullptr || !arr->isArray()) {
        return ScraperError::NotFound;
    }

    for (const tfm::file::JsonValue& item : arr->arrayVal) {
        if (!item.isObject()) {
            continue;
        }
        const std::string_view title{
            (query.mediaKind == ScraperMediaKind::TvShow)
                ? item.getString("collectionName")
                : item.getString("trackName")};
        const std::int64_t idVal{
            (query.mediaKind == ScraperMediaKind::TvShow)
                ? item.getInt64("collectionId", item.getInt64("trackId", 0))
                : item.getInt64("trackId", item.getInt64("collectionId", 0))};
        if (title.empty() || idVal <= 0) {
            continue;
        }
        SearchResult sr{};
        sr.title = std::string{title};
        sr.overview = std::string{item.getString("longDescription")};
        sr.posterUrl = upscaleArtworkUrl(item.getString("artworkUrl100"));
        sr.year = parseYearPrefix(item.getString("releaseDate"));
        sr.externalId = {std::to_string(idVal), tfm::media::ExternalProvider::Itunes, true};
        sr.score = computeMatchScore(query.title, query.year, sr.title, sr.year);
        sr.providerId = id_;
        outResults.push_back(std::move(sr));
    }
    return outResults.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

ScraperError ItunesScraper::fetchMovie(const tfm::media::ExternalId& extId,
                                       const ScrapeOptions& opts,
                                       tfm::media::Movie& outMovie) {
    const LanguageCode lang{opts.language};
    (void)lang;
    if (extId.id.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultItunesBase} : config_.baseUrl};
    const std::string encId{urlEncode(extId.id)};
    HttpRequest req{};
    req.url = base + "/lookup?id=" + encId;
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "itunes:l:" + encId, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const arr{root.find("results")};
    if (arr == nullptr || !arr->isArray() || arr->arrayVal.empty()) {
        return ScraperError::NotFound;
    }

    const tfm::file::JsonValue& item{arr->arrayVal[0U]};
    const std::string_view title{item.getString("trackName")};
    if (title.empty()) {
        return ScraperError::NotFound;
    }

    outMovie = tfm::media::Movie{};
    outMovie.title = std::string{title};
    outMovie.plot = std::string{item.getString("longDescription")};
    outMovie.year = parseYearPrefix(item.getString("releaseDate"));
    const std::int64_t ms{item.getInt64("trackTimeMillis", 0)};
    if (ms > 0) {
        const std::uint64_t mins{static_cast<std::uint64_t>(ms) / 60000ULL};
        if (mins > 0U && mins <= 0xFFFFU) {
            outMovie.runtime = tfm::media::RuntimeSeconds::fromMinutes(static_cast<std::uint16_t>(mins));
        }
    }
    const std::string_view genre{item.getString("primaryGenreName")};
    if (!genre.empty()) {
        outMovie.genres.emplace_back(genre);
    }
    const std::string_view dir{item.getString("artistName")};
    if (!dir.empty()) {
        outMovie.directors.emplace_back(dir);
    }
    outMovie.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Itunes, true});
    const std::string art{upscaleArtworkUrl(item.getString("artworkUrl100"))};
    if (!art.empty()) {
        outMovie.artwork.push_back({art, tfm::media::ArtworkKind::Poster});
    }
    return ScraperError::Ok;
}

ScraperError ItunesScraper::fetchTvShow(const tfm::media::ExternalId& extId,
                                        const ScrapeOptions& opts,
                                        tfm::media::TvShow& outShow) {
    const LanguageCode lang{opts.language};
    (void)lang;
    if (extId.id.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultItunesBase} : config_.baseUrl};
    const std::string encId{urlEncode(extId.id)};
    HttpRequest req{};
    req.url = base + "/lookup?id=" + encId;
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "itunes:l:" + encId, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const arr{root.find("results")};
    if (arr == nullptr || !arr->isArray() || arr->arrayVal.empty()) {
        return ScraperError::NotFound;
    }

    const tfm::file::JsonValue& item{arr->arrayVal[0U]};
    const std::string_view title{item.getString("collectionName")};
    if (title.empty()) {
        return ScraperError::NotFound;
    }

    outShow = tfm::media::TvShow{};
    outShow.title = std::string{title};
    outShow.plot = std::string{item.getString("longDescription")};
    outShow.year = parseYearPrefix(item.getString("releaseDate"));
    const std::string_view genre{item.getString("primaryGenreName")};
    if (!genre.empty()) {
        outShow.genres.emplace_back(genre);
    }
    outShow.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Itunes, true});
    const std::string art{upscaleArtworkUrl(item.getString("artworkUrl100"))};
    if (!art.empty()) {
        outShow.artwork.push_back({art, tfm::media::ArtworkKind::Poster});
    }
    return ScraperError::Ok;
}

ScraperError ItunesScraper::searchMusic(const ScraperQuery& query,
                                        std::vector<SearchResult>& outResults) {
    outResults.clear();
    if (query.title.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultItunesBase} : config_.baseUrl};
    const std::string enc{urlEncode(query.title)};
    std::string entity{"album"};
    if (query.mediaKind == ScraperMediaKind::Artist) {
        entity = "musicArtist";
    } else if (query.mediaKind == ScraperMediaKind::Song) {
        entity = "song";
    }

    HttpRequest req{};
    req.url = base + "/search?term=" + enc + "&media=music&entity=" + entity + "&limit=10";
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "itunes:ms:" + entity + ":" + enc, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const arr{root.find("results")};
    if (arr == nullptr || !arr->isArray()) {
        return ScraperError::NotFound;
    }

    for (const tfm::file::JsonValue& item : arr->arrayVal) {
        if (!item.isObject()) {
            continue;
        }
        std::string_view title{};
        std::int64_t idVal{0};
        if (query.mediaKind == ScraperMediaKind::Artist) {
            title = item.getString("artistName");
            idVal = item.getInt64("artistId", 0);
        } else if (query.mediaKind == ScraperMediaKind::Song) {
            title = item.getString("trackName");
            idVal = item.getInt64("trackId", 0);
        } else {
            title = item.getString("collectionName");
            idVal = item.getInt64("collectionId", 0);
        }
        if (title.empty() || idVal <= 0) {
            continue;
        }
        SearchResult sr{};
        sr.title = std::string{title};
        sr.posterUrl = upscaleArtworkUrl(item.getString("artworkUrl100"));
        sr.year = parseYearPrefix(item.getString("releaseDate"));
        sr.externalId = {std::to_string(idVal), tfm::media::ExternalProvider::Itunes, true};
        sr.score = computeMatchScore(query.title, query.year, sr.title, sr.year);
        sr.providerId = id_;
        outResults.push_back(std::move(sr));
    }
    return outResults.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

ScraperError ItunesScraper::fetchArtist(const tfm::media::ExternalId& extId,
                                        const ScrapeOptions& opts,
                                        tfm::media::Artist& outArtist) {
    const LanguageCode lang{opts.language};
    (void)lang;
    if (extId.id.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultItunesBase} : config_.baseUrl};
    const std::string encId{urlEncode(extId.id)};
    HttpRequest req{};
    req.url = base + "/lookup?id=" + encId;
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "itunes:ar:" + encId, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const arr{root.find("results")};
    if (arr == nullptr || !arr->isArray() || arr->arrayVal.empty()) {
        return ScraperError::NotFound;
    }

    const tfm::file::JsonValue& item{arr->arrayVal[0U]};
    const std::string_view name{item.getString("artistName")};
    if (name.empty()) {
        return ScraperError::NotFound;
    }

    outArtist = tfm::media::Artist{};
    outArtist.name = std::string{name};
    const std::string_view genre{item.getString("primaryGenreName")};
    if (!genre.empty()) {
        outArtist.genres.emplace_back(genre);
    }
    outArtist.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Itunes, true});
    return ScraperError::Ok;
}

ScraperError ItunesScraper::fetchAlbum(const tfm::media::ExternalId& extId,
                                       const ScrapeOptions& opts,
                                       tfm::media::Album& outAlbum) {
    const LanguageCode lang{opts.language};
    (void)lang;
    if (extId.id.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultItunesBase} : config_.baseUrl};
    const std::string encId{urlEncode(extId.id)};
    HttpRequest req{};
    req.url = base + "/lookup?id=" + encId + "&entity=song";
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "itunes:al:" + encId, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const arr{root.find("results")};
    if (arr == nullptr || !arr->isArray() || arr->arrayVal.empty()) {
        return ScraperError::NotFound;
    }

    outAlbum = tfm::media::Album{};
    for (const tfm::file::JsonValue& item : arr->arrayVal) {
        if (!item.isObject()) {
            continue;
        }
        const std::string_view wrapper{item.getString("wrapperType")};
        if (wrapper == "collection" || outAlbum.title.empty()) {
            const std::string_view colName{item.getString("collectionName")};
            if (!colName.empty()) {
                outAlbum.title = std::string{colName};
                outAlbum.artistName = std::string{item.getString("artistName")};
                outAlbum.year = parseYearPrefix(item.getString("releaseDate"));
                const std::string_view genre{item.getString("primaryGenreName")};
                if (!genre.empty() && outAlbum.genres.empty()) {
                    outAlbum.genres.emplace_back(genre);
                }
                const std::string art{upscaleArtworkUrl(item.getString("artworkUrl100"))};
                if (!art.empty() && outAlbum.artwork.empty()) {
                    outAlbum.artwork.push_back({art, tfm::media::ArtworkKind::Poster});
                }
            }
        }
        if (wrapper == "track") {
            tfm::media::Song s{};
            s.title = std::string{item.getString("trackName")};
            s.artistName = std::string{item.getString("artistName")};
            s.albumTitle = outAlbum.title;
            const std::int64_t tn{item.getInt64("trackNumber", 0)};
            if (tn > 0 && tn <= 0xFFFF) {
                s.trackNumber = tfm::media::TrackNumber::create(static_cast<std::uint16_t>(tn));
            }
            const std::int64_t ms{item.getInt64("trackTimeMillis", 0)};
            if (ms > 0) {
                s.durationSec = static_cast<std::uint32_t>(static_cast<std::uint64_t>(ms) / 1000ULL);
            }
            if (!s.title.empty()) {
                outAlbum.songs.push_back(std::move(s));
            }
        }
    }
    if (outAlbum.title.empty()) {
        return ScraperError::NotFound;
    }
    outAlbum.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Itunes, true});
    return ScraperError::Ok;
}

ScraperError ItunesScraper::fetchSong(const tfm::media::ExternalId& extId,
                                      const ScrapeOptions& opts,
                                      tfm::media::Song& outSong) {
    const LanguageCode lang{opts.language};
    (void)lang;
    if (extId.id.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultItunesBase} : config_.baseUrl};
    const std::string encId{urlEncode(extId.id)};
    HttpRequest req{};
    req.url = base + "/lookup?id=" + encId;
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "itunes:tr:" + encId, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const arr{root.find("results")};
    if (arr == nullptr || !arr->isArray() || arr->arrayVal.empty()) {
        return ScraperError::NotFound;
    }

    const tfm::file::JsonValue& item{arr->arrayVal[0U]};
    const std::string_view title{item.getString("trackName")};
    if (title.empty()) {
        return ScraperError::NotFound;
    }

    outSong = tfm::media::Song{};
    outSong.title = std::string{title};
    outSong.artistName = std::string{item.getString("artistName")};
    outSong.albumTitle = std::string{item.getString("collectionName")};
    outSong.year = parseYearPrefix(item.getString("releaseDate"));
    const std::int64_t tn{item.getInt64("trackNumber", 0)};
    if (tn > 0 && tn <= 0xFFFF) {
        outSong.trackNumber = tfm::media::TrackNumber::create(static_cast<std::uint16_t>(tn));
    }
    const std::int64_t ms{item.getInt64("trackTimeMillis", 0)};
    if (ms > 0) {
        outSong.durationSec = static_cast<std::uint32_t>(static_cast<std::uint64_t>(ms) / 1000ULL);
    }
    outSong.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Itunes, true});
    return ScraperError::Ok;
}

} // namespace tfm::scraper
