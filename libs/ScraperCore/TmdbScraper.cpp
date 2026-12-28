/// @file TmdbScraper.cpp
/// @brief Implementation of TMDb v3 metadata and artwork scraper.
#include "TmdbScraper.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "EpisodeOrdering.h"
#include "IHttpClient.h"
#include "JsonLite.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "ScraperConfigSchema.h"
#include "ScraperTypes.h"
#include "ScraperUtils.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

namespace {

constexpr std::string_view kDefaultTmdbBase{"https://api.themoviedb.org/3"};
constexpr std::string_view kAlternateTmdbBase{"https://api.tmdb.org/3"};
constexpr std::string_view kTmdbImageBase{"https://image.tmdb.org/t/p/original"};
constexpr std::string_view kTmdbPreviewBase{"https://image.tmdb.org/t/p/w342"};
constexpr std::size_t kMaxTmdbEpisodeGroups{16U};
constexpr std::size_t kMaxCollectionMovies{128U};

[[nodiscard]] bool toUint16Checked(std::int64_t val, std::uint16_t& out) noexcept {
    if (val < 0 || val > 0xFFFF) {
        return false;
    }
    out = static_cast<std::uint16_t>(val);
    return true;
}

[[nodiscard]] tfm::media::EpisodeOrder mapTmdbGroupType(std::int64_t typeId) noexcept {
    switch (typeId) {
        case 1:
            return tfm::media::EpisodeOrder::Aired;
        case 2:
            return tfm::media::EpisodeOrder::Absolute;
        case 3:
            return tfm::media::EpisodeOrder::Dvd;
        case 4:
            return tfm::media::EpisodeOrder::Digital;
        default:
            return tfm::media::EpisodeOrder::Streaming;
    }
}

std::string buildBaseUrl(const ScraperConfig& cfg) {
    if (!cfg.baseUrl.empty()) {
        return cfg.baseUrl;
    }
    return cfg.getBool("alternateServer", false)
               ? std::string{kAlternateTmdbBase}
               : std::string{kDefaultTmdbBase};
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
    caps.trailers = true;
    return caps;
}

std::vector<ScraperOptionDef> TmdbScraper::configSchema() const {
    return {
        {"alternateServer", "Alternate Server", "Use alternate TMDb API endpoint.",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(false), {}, 0, 0, true},
        {"includeAdult", "Include Adult", "Include adult titles in search results.",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(false), {}, 0, 0, true},
        {"scrapeLanguageNames", "Language Names", "Store localized language names instead of ISO codes.",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(true), {}, 0, 0, true},
        {"titleFallback", "Title Fallback", "Enable fallback title language when localized title is missing.",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(false), {}, 0, 0, true},
        {"titleFallbackLanguage", "Fallback Language", "Fallback BCP-47 language tag for titles.",
         ScraperOptionType::Select, ScraperOptionValue::makeSelect("en-US"),
         {"en-US", "de-DE", "fr-FR", "es-ES", "it-IT", "ja-JP", "el-GR"}, 0, 0, true},
        {"localReleaseDate", "Local Release Date", "Prefer release date for configured country.",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(true), {}, 0, 0, true},
        {"includePremiereDate", "Include Premiere Date", "Fall back to premiere date when local release is absent.",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(true), {}, 0, 0, true},
        {"fetchPersonIds", "Fetch Person IDs", "Fetch external TMDb/IMDb IDs for cast and crew.",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(false), {}, 0, 0, true},
        {"saveSeriesTypeToTags", "Series Type Tag", "Save TV series type (Scripted, Miniseries, etc.) as a tag.",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(false), {}, 0, 0, true}
    };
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
    const std::string langStr{query.options.language.view()};

    std::string url{buildBaseUrl(config_) + "/search/" + kindSeg + "?query=" + encodedTitle +
                    "&language=" + langStr + "&api_key=" + std::string{config_.apiKey.raw()}};
    std::string cacheKey{"tmdb:search:" + kindSeg + ":" + langStr + ":" + encodedTitle};
    if (config_.getBool("includeAdult", false)) {
        url += "&include_adult=true";
        cacheKey += ":adult";
    }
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

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    const tfm::file::JsonValue* const results{root.find("results")};
    if (results == nullptr || !results->isArray()) {
        return ScraperError::ParseError;
    }

    for (const tfm::file::JsonValue& item : results->arrayVal) {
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

namespace {

[[nodiscard]] std::string sanitizeIsoCountry(std::string_view raw) {
    if (raw.size() != 2U) {
        return {};
    }
    std::string out{};
    out.reserve(2U);
    for (const char ch : raw) {
        if ((ch >= 'A' && ch <= 'Z')) {
            out.push_back(ch);
        } else if (ch >= 'a' && ch <= 'z') {
            out.push_back(static_cast<char>(ch - ('a' - 'A')));
        } else {
            return {};
        }
    }
    return out;
}

} // namespace

ScraperError TmdbScraper::fetchMovie(const tfm::media::ExternalId& extId,
                                     const ScrapeOptions& opts,
                                     tfm::media::Movie& outMovie) {
    const LanguageCode lang{opts.language};
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }
    if (extId.id.empty()) {
        return ScraperError::NotFound;
    }

    const std::string langStr{lang.view()};
    const std::string region{sanitizeIsoCountry(opts.releaseDateCountry)};
    HttpRequest req{};
    req.url = buildBaseUrl(config_) + "/movie/" + urlEncode(extId.id) +
              "?language=" + langStr +
              (region.empty() ? std::string{} : ("&region=" + region)) +
              "&api_key=" + std::string{config_.apiKey.raw()};
    req.timeoutMs = config_.timeoutMs;

    const std::string cacheKey{"tmdb:movie:" + langStr + ":" + region + ":" + extId.id};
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
    outMovie.originalTitle = std::string{root.getString("original_title")};
    outMovie.tagline = std::string{root.getString("tagline")};
    outMovie.plot = std::string{root.getString("overview")};
    outMovie.year = parseYearPrefix(root.getString("release_date"));

    const std::int64_t runtimeVal{root.getInt64("runtime", 0)};
    if (runtimeVal > 0 && runtimeVal <= 0xFFFF) {
        outMovie.runtime = tfm::media::RuntimeSeconds::fromMinutes(static_cast<std::uint16_t>(runtimeVal));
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

    if (const tfm::file::JsonValue* const genres{root.find("genres")}; genres != nullptr && genres->isArray()) {
        for (const tfm::file::JsonValue& g : genres->arrayVal) {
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
                                      const ScrapeOptions& opts,
                                      tfm::media::TvShow& outShow) {
    const LanguageCode lang{opts.language};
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

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    outShow = tfm::media::TvShow{};
    outShow.title = std::string{root.getString("name")};
    outShow.originalTitle = std::string{root.getString("original_name")};
    outShow.plot = std::string{root.getString("overview")};
    outShow.status = std::string{root.getString("status")};
    outShow.year = parseYearPrefix(root.getString("first_air_date"));
    outShow.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Tmdb, true});

    if (const tfm::file::JsonValue* const genres{root.find("genres")}; genres != nullptr && genres->isArray()) {
        for (const tfm::file::JsonValue& g : genres->arrayVal) {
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
                                       const ScrapeOptions& opts,
                                       std::vector<tfm::media::ArtworkRef>& outArtwork) {
    const LanguageCode lang{opts.language};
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

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    if (const tfm::file::JsonValue* const posters{root.find("posters")}; posters != nullptr && posters->isArray()) {
        for (const tfm::file::JsonValue& p : posters->arrayVal) {
            const std::string_view fp{p.getString("file_path")};
            if (!fp.empty()) {
                outArtwork.push_back({std::string{kTmdbImageBase} + std::string{fp},
                                      tfm::media::ArtworkKind::Poster});
            }
        }
    }
    if (const tfm::file::JsonValue* const backdrops{root.find("backdrops")}; backdrops != nullptr && backdrops->isArray()) {
        for (const tfm::file::JsonValue& b : backdrops->arrayVal) {
            const std::string_view fp{b.getString("file_path")};
            if (!fp.empty()) {
                outArtwork.push_back({std::string{kTmdbImageBase} + std::string{fp},
                                      tfm::media::ArtworkKind::Fanart});
            }
        }
    }
    if (const tfm::file::JsonValue* const logos{root.find("logos")}; logos != nullptr && logos->isArray()) {
        for (const tfm::file::JsonValue& l : logos->arrayVal) {
            const std::string_view fp{l.getString("file_path")};
            if (!fp.empty()) {
                outArtwork.push_back({std::string{kTmdbImageBase} + std::string{fp},
                                      tfm::media::ArtworkKind::ClearLogo});
            }
        }
    }
    return ScraperError::Ok;
}

ScraperError TmdbScraper::fetchArtworkCandidates(const tfm::media::ExternalId& extId,
                                                 ScraperMediaKind kind,
                                                 const ScrapeOptions& opts,
                                                 std::vector<ArtworkCandidate>& outCandidates) {
    const LanguageCode lang{opts.language};
    outCandidates.clear();
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }
    const std::string kindSeg{(kind == ScraperMediaKind::TvShow) ? "tv" : "movie"};
    HttpRequest req{};
    req.url = buildBaseUrl(config_) + "/" + kindSeg + "/" + urlEncode(extId.id) +
              "/images?include_image_language=" + std::string{lang.view()} + ",null" +
              "&api_key=" + std::string{config_.apiKey.raw()};
    req.timeoutMs = config_.timeoutMs;

    const std::string cacheKey{"tmdb:artc:" + kindSeg + ":" + std::string{lang.view()} + ":" + extId.id};
    std::string body{};
    const ScraperError err{fetchCachedGet(http_, id_.view(), req, cacheKey, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    auto collect = [&](std::string_view key, tfm::media::ArtworkKind artKind) {
        const tfm::file::JsonValue* const arr{root.find(key)};
        if (arr == nullptr || !arr->isArray()) {
            return;
        }
        for (const tfm::file::JsonValue& item : arr->arrayVal) {
            const std::string_view fp{item.getString("file_path")};
            if (fp.empty()) {
                continue;
            }
            ArtworkCandidate c{};
            c.url = std::string{kTmdbImageBase} + std::string{fp};
            c.previewUrl = std::string{kTmdbPreviewBase} + std::string{fp};
            c.kind = artKind;
            c.language = std::string{item.getString("iso_639_1")};
            const std::int64_t w{item.getInt64("width", 0)};
            const std::int64_t h{item.getInt64("height", 0)};
            const std::int64_t vc{item.getInt64("vote_count", 0)};
            c.width = (w > 0) ? static_cast<std::uint32_t>(w) : 0U;
            c.height = (h > 0) ? static_cast<std::uint32_t>(h) : 0U;
            c.likes = (vc > 0) ? static_cast<std::uint32_t>(vc) : 0U;
            c.voteAverage = static_cast<float>(item.getNumber("vote_average", 0.0));
            c.providerId = id_;
            outCandidates.push_back(std::move(c));
        }
    };

    collect("posters", tfm::media::ArtworkKind::Poster);
    collect("backdrops", tfm::media::ArtworkKind::Fanart);
    collect("logos", tfm::media::ArtworkKind::ClearLogo);
    return ScraperError::Ok;
}

ScraperError TmdbScraper::fetchTrailers(const tfm::media::ExternalId& extId,
                                        const ScrapeOptions& opts,
                                        std::vector<TrailerResult>& outTrailers) {
    const LanguageCode lang{opts.language};
    return fetchTrailersForKind(extId, ScraperMediaKind::Movie, opts, outTrailers);
}

ScraperError TmdbScraper::fetchTrailersForKind(const tfm::media::ExternalId& extId,
                                               ScraperMediaKind kind,
                                               const ScrapeOptions& opts,
                                               std::vector<TrailerResult>& outTrailers) {
    const LanguageCode lang{opts.language};
    outTrailers.clear();
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }
    if (extId.id.empty()) {
        return ScraperError::NotFound;
    }
    const std::string kindSeg{(kind == ScraperMediaKind::TvShow) ? "tv" : "movie"};
    HttpRequest req{};
    req.url = buildBaseUrl(config_) + "/" + kindSeg + "/" + urlEncode(extId.id) +
              "/videos?language=" + std::string{lang.view()} +
              "&api_key=" + std::string{config_.apiKey.raw()};
    req.timeoutMs = config_.timeoutMs;

    const std::string cacheKey{"tmdb:vid:" + kindSeg + ":" + std::string{lang.view()} + ":" + extId.id};
    std::string body{};
    const ScraperError err{fetchCachedGet(http_, id_.view(), req, cacheKey, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const results{root.find("results")};
    if (results == nullptr || !results->isArray()) {
        return ScraperError::Ok;
    }

    for (const tfm::file::JsonValue& item : results->arrayVal) {
        const std::string_view typeStr{item.getString("type")};
        if (typeStr != "Trailer" && typeStr != "Teaser") {
            continue;
        }
        const std::string_view site{item.getString("site")};
        const std::string_view key{item.getString("key")};
        if (key.empty()) {
            continue;
        }
        std::string url{};
        if (site == "YouTube") {
            url = "https://www.youtube.com/watch?v=" + urlEncode(key);
        } else if (site == "Vimeo") {
            url = "https://vimeo.com/" + urlEncode(key);
        } else {
            continue;
        }
        TrailerResult tr{};
        tr.name = std::string{item.getString("name")};
        tr.url = std::move(url);
        const std::int64_t sz{item.getInt64("size", 0)};
        if (sz > 0) {
            tr.quality = std::to_string(sz) + "p";
        }
        tr.site = std::string{site};
        tr.language = std::string{item.getString("iso_639_1")};
        const tfm::file::JsonValue* const offNode{item.find("official")};
        tr.official = (offNode != nullptr && offNode->isBool() && offNode->boolVal);
        tr.providerId = id_;
        outTrailers.push_back(std::move(tr));
    }
    return ScraperError::Ok;
}

ScraperError TmdbScraper::fetchEpisodeGroups(
    const tfm::media::ExternalId& extId,
    const ScrapeOptions& opts,
    std::vector<tfm::media::EpisodeGroup>& outGroups) {
    const LanguageCode lang{opts.language};
    outGroups.clear();
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }
    if (extId.id.empty()) {
        return ScraperError::NotFound;
    }

    const std::string base{buildBaseUrl(config_)};
    const std::string langStr{lang.view()};
    const std::string keyStr{config_.apiKey.raw()};

    HttpRequest listReq{};
    listReq.url = base + "/tv/" + urlEncode(extId.id) +
                  "/episode_groups?language=" + langStr + "&api_key=" + keyStr;
    listReq.timeoutMs = config_.timeoutMs;

    const std::string listKey{"tmdb:epgroups:" + langStr + ":" + extId.id};
    std::string listBody{};
    const ScraperError listErr{
        fetchCachedGet(http_, id_.view(), listReq, listKey, limiter_, cache_, listBody)};
    if (listErr != ScraperError::Ok) {
        return listErr;
    }

    tfm::file::JsonValue listRoot{};
    if (tfm::file::JsonLite::parse(listBody, listRoot) != tfm::file::JsonError::Ok || !listRoot.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const results{listRoot.find("results")};
    if (results == nullptr || !results->isArray()) {
        return ScraperError::ParseError;
    }

    std::size_t fetched{0U};
    for (const tfm::file::JsonValue& item : results->arrayVal) {
        if (fetched >= kMaxTmdbEpisodeGroups) {
            break;
        }
        if (!item.isObject()) {
            continue;
        }
        const std::string_view groupId{item.getString("id")};
        if (groupId.empty()) {
            continue;
        }

        HttpRequest detReq{};
        detReq.url = base + "/tv/episode_group/" + urlEncode(groupId) +
                     "?language=" + langStr + "&api_key=" + keyStr;
        detReq.timeoutMs = config_.timeoutMs;

        const std::string detKey{"tmdb:epgroup:" + langStr + ":" + std::string{groupId}};
        std::string detBody{};
        const ScraperError detErr{
            fetchCachedGet(http_, id_.view(), detReq, detKey, limiter_, cache_, detBody)};
        ++fetched;
        if (detErr == ScraperError::NotFound) {
            continue;
        }
        if (detErr != ScraperError::Ok) {
            return detErr;
        }

        tfm::file::JsonValue detRoot{};
        if (tfm::file::JsonLite::parse(detBody, detRoot) != tfm::file::JsonError::Ok || !detRoot.isObject()) {
            continue;
        }
        const tfm::file::JsonValue* const buckets{detRoot.find("groups")};
        if (buckets == nullptr || !buckets->isArray()) {
            continue;
        }

        tfm::media::EpisodeGroup group{};
        group.id = std::string{groupId};
        group.name = std::string{item.getString("name")};
        group.order = mapTmdbGroupType(item.getInt64("type", 0));

        for (const tfm::file::JsonValue& bucket : buckets->arrayVal) {
            if (!bucket.isObject()) {
                continue;
            }
            std::uint16_t targetSeason{0U};
            if (!toUint16Checked(bucket.getInt64("order", -1), targetSeason)) {
                continue;
            }
            const tfm::file::JsonValue* const eps{bucket.find("episodes")};
            if (eps == nullptr || !eps->isArray()) {
                continue;
            }
            for (const tfm::file::JsonValue& ep : eps->arrayVal) {
                if (!ep.isObject()) {
                    continue;
                }
                std::uint16_t srcS{0U};
                std::uint16_t srcE{0U};
                std::uint16_t targetE{0U};
                const std::int64_t ordRaw{ep.getInt64("order", -1)};
                if (!toUint16Checked(ep.getInt64("season_number", -1), srcS) ||
                    !toUint16Checked(ep.getInt64("episode_number", -1), srcE) ||
                    ordRaw < 0 || !toUint16Checked(ordRaw + 1, targetE)) {
                    continue;
                }
                group.entries.push_back({srcS, srcE, targetSeason, targetE});
            }
        }
        if (!group.entries.empty()) {
            outGroups.push_back(std::move(group));
        }
    }
    return ScraperError::Ok;
}

ScraperError TmdbScraper::fetchMovieSet(const tfm::media::ExternalId& extId,
                                        const ScrapeOptions& opts,
                                        MovieSetResult& outResult) {
    const LanguageCode lang{opts.language};
    outResult = MovieSetResult{};
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }
    if (extId.id.empty()) {
        return ScraperError::NotFound;
    }

    const std::string langStr{lang.view()};
    HttpRequest req{};
    req.url = buildBaseUrl(config_) + "/collection/" + urlEncode(extId.id) +
              "?language=" + langStr + "&api_key=" + std::string{config_.apiKey.raw()};
    req.timeoutMs = config_.timeoutMs;

    const std::string cacheKey{"tmdb:collection:" + langStr + ":" + extId.id};
    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, cacheKey, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    outResult.set.name = std::string{root.getString("name")};
    outResult.set.overview = std::string{root.getString("overview")};
    const std::int64_t colIdNum{root.getInt64("id", 0)};
    const std::string colIdStr{(colIdNum > 0) ? std::to_string(colIdNum) : extId.id};
    outResult.set.externalIds.push_back(
        {colIdStr, tfm::media::ExternalProvider::Tmdb, true});

    const std::string_view poster{root.getString("poster_path")};
    if (!poster.empty()) {
        outResult.set.artwork.push_back(
            {std::string{kTmdbImageBase} + std::string{poster},
             tfm::media::ArtworkKind::Poster});
    }
    const std::string_view backdrop{root.getString("backdrop_path")};
    if (!backdrop.empty()) {
        outResult.set.artwork.push_back(
            {std::string{kTmdbImageBase} + std::string{backdrop},
             tfm::media::ArtworkKind::Fanart});
    }

    const tfm::file::JsonValue* const parts{root.find("parts")};
    if (parts != nullptr && parts->isArray()) {
        for (const tfm::file::JsonValue& item : parts->arrayVal) {
            if (outResult.movies.size() >= kMaxCollectionMovies) {
                break;
            }
            if (!item.isObject()) {
                continue;
            }
            const std::string_view title{item.getString("title")};
            const std::int64_t partId{item.getInt64("id", 0)};
            if (title.empty() || partId <= 0) {
                continue;
            }
            tfm::media::Movie m{};
            m.title = std::string{title};
            m.originalTitle = std::string{item.getString("original_title")};
            m.plot = std::string{item.getString("overview")};
            m.year = parseYearPrefix(item.getString("release_date"));
            m.setName = outResult.set.name;
            m.externalIds.push_back(
                {std::to_string(partId), tfm::media::ExternalProvider::Tmdb, true});
            const std::string_view partPoster{item.getString("poster_path")};
            if (!partPoster.empty()) {
                m.artwork.push_back(
                    {std::string{kTmdbImageBase} + std::string{partPoster},
                     tfm::media::ArtworkKind::Poster});
            }
            outResult.movies.push_back(std::move(m));
        }
        std::sort(outResult.movies.begin(), outResult.movies.end(),
                  [](const tfm::media::Movie& a, const tfm::media::Movie& b) {
                      const auto ya{a.year.has_value() ? a.year->value() : 0U};
                      const auto yb{b.year.has_value() ? b.year->value() : 0U};
                      if (ya != yb) {
                          return ya < yb;
                      }
                      return tfm::file::toLowerAsciiCopy(a.title) < tfm::file::toLowerAsciiCopy(b.title);
                  });
    }
    return ScraperError::Ok;
}

} // namespace tfm::scraper
