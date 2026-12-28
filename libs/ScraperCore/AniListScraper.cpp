/// @file AniListScraper.cpp
/// @brief Implementation of AniList keyless GraphQL anime metadata and artwork scraper.
#include "AniListScraper.h"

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
#include "RateLimiter.h"
#include "ResponseCache.h"
#include "ScraperTypes.h"
#include "ScraperUtils.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

namespace {

constexpr std::string_view kDefaultAniListBase{"https://graphql.anilist.co"};

std::string escapeJson(std::string_view raw) {
    std::string out{};
    out.reserve(raw.size());
    for (char ch : raw) {
        if (ch == '"' || ch == '\\') {
            out.push_back('\\');
            out.push_back(ch);
        } else if (ch == '\n') {
            out.append("\\n");
        } else if (ch == '\r') {
            out.append("\\r");
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

ScraperError fetchCachedPost(IHttpClient& http,
                             std::string_view providerId,
                             const HttpRequest& req,
                             std::string_view payload,
                             std::string_view cacheKey,
                             RateLimiter* limiter,
                             ResponseCache* cache,
                             std::string& outBody) {
    if (cache != nullptr && cache->get(cacheKey, outBody)) {
        return ScraperError::Ok;
    }
    if (limiter != nullptr && !limiter->tryAcquire(providerId)) {
        return ScraperError::RateLimited;
    }
    HttpResponse resp{};
    const bool ok{http.post(req, payload, resp)};
    if (ok && resp.statusCode == 429U && limiter != nullptr) {
        const std::uint32_t cdMs{(resp.retryAfterSec > 0U) ? (resp.retryAfterSec * 1000U) : 60000U};
        limiter->notifyRateLimited(providerId, cdMs);
    }
    const ScraperError err{mapHttpStatus(ok, resp.statusCode)};
    if (err != ScraperError::Ok) {
        return err;
    }
    outBody = std::move(resp.body);
    if (cache != nullptr) {
        cache->put(std::string{cacheKey}, outBody);
    }
    return ScraperError::Ok;
}

struct AniListMedia final {
    std::string id{};
    std::string malId{};
    std::string title{};
    std::string originalTitle{};
    std::string plot{};
    std::string status{};
    std::string posterUrl{};
    std::string bannerUrl{};
    std::optional<tfm::media::ReleaseYear> year{};
    std::optional<tfm::media::RatingEntry> rating{};
    std::vector<std::string> genres{};
};

void parseMediaNode(const tfm::file::JsonValue& m, AniListMedia& out) {
    const std::int64_t id{m.getInt64("id", 0)};
    if (id > 0) {
        out.id = std::to_string(id);
    }
    const std::int64_t mal{m.getInt64("idMal", 0)};
    if (mal > 0) {
        out.malId = std::to_string(mal);
    }
    if (const tfm::file::JsonValue* const t{m.find("title")}; t != nullptr && t->isObject()) {
        const std::string_view en{t->getString("english")};
        const std::string_view rom{t->getString("romaji")};
        const std::string_view nat{t->getString("native")};
        out.title = std::string{!en.empty() ? en : rom};
        out.originalTitle = std::string{!nat.empty() ? nat : rom};
    }
    out.plot = std::string{m.getString("description")};
    out.status = std::string{m.getString("status")};

    if (const tfm::file::JsonValue* const sd{m.find("startDate")}; sd != nullptr && sd->isObject()) {
        const std::int64_t yr{sd->getInt64("year", 0)};
        if (yr >= 1888 && yr <= 2150) {
            out.year = tfm::media::ReleaseYear::create(static_cast<std::uint16_t>(yr));
        }
    }

    const double avg{m.getNumber("averageScore", 0.0)};
    if (avg > 0.0 && avg <= 100.0) {
        const auto sc{tfm::media::RatingScore::create(static_cast<float>(avg / 10.0))};
        if (sc.has_value()) {
            tfm::media::RatingEntry re{};
            re.source = "anilist";
            re.score = sc;
            re.isDefault = true;
            out.rating = std::move(re);
        }
    }

    if (const tfm::file::JsonValue* const cov{m.find("coverImage")}; cov != nullptr && cov->isObject()) {
        const std::string_view xl{cov->getString("extraLarge")};
        const std::string_view lg{cov->getString("large")};
        out.posterUrl = std::string{!xl.empty() ? xl : lg};
    }
    out.bannerUrl = std::string{m.getString("bannerImage")};

    if (const tfm::file::JsonValue* const genres{m.find("genres")}; genres != nullptr && genres->isArray()) {
        for (const tfm::file::JsonValue& g : genres->arrayVal) {
            if (g.isString() && !g.stringVal.empty()) {
                out.genres.push_back(g.stringVal);
            }
        }
    }
}

ScraperError fetchAniListMedia(IHttpClient& http,
                               const ScraperId& id,
                               const ScraperConfig& config,
                               RateLimiter* limiter,
                               ResponseCache* cache,
                               std::string_view rawId,
                               AniListMedia& out) {
    const std::string url{
        config.baseUrl.empty() ? std::string{kDefaultAniListBase} : config.baseUrl};
    HttpRequest req{};
    req.url = url;
    req.timeoutMs = config.timeoutMs;
    req.headers.emplace_back("Content-Type", "application/json");
    req.headers.emplace_back("Accept", "application/json");

    const std::string bodyReq{
        "{\"query\":\"query($id:Int){Media(id:$id,type:ANIME){id idMal title{romaji english native}"
        " startDate{year} description status averageScore genres coverImage{extraLarge large}"
        " bannerImage}}\",\"variables\":{\"id\":" +
        std::string{rawId} + "}}"};

    std::string body{};
    const ScraperError err{fetchCachedPost(
        http, id.view(), req, bodyReq, "anilist:m:" + std::string{rawId}, limiter, cache, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const data{root.find("data")};
    if (data == nullptr || !data->isObject()) {
        return ScraperError::NotFound;
    }
    const tfm::file::JsonValue* const media{data->find("Media")};
    if (media == nullptr || !media->isObject()) {
        return ScraperError::NotFound;
    }
    parseMediaNode(*media, out);
    return out.title.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

} // namespace

AniListScraper::AniListScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("anilist")} {}

ScraperCaps AniListScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.metadata = true;
    caps.artwork = true;
    return caps;
}

void AniListScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError AniListScraper::search(const ScraperQuery& query,
                                    std::vector<SearchResult>& outResults) {
    outResults.clear();
    if (query.title.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string url{
        config_.baseUrl.empty() ? std::string{kDefaultAniListBase} : config_.baseUrl};
    HttpRequest req{};
    req.url = url;
    req.timeoutMs = config_.timeoutMs;
    req.headers.emplace_back("Content-Type", "application/json");
    req.headers.emplace_back("Accept", "application/json");

    const std::string payload{
        "{\"query\":\"query($s:String){Page(perPage:10){media(search:$s,type:ANIME){id idMal"
        " title{romaji english native} startDate{year} description coverImage{large} averageScore}}}\","
        "\"variables\":{\"s\":\"" +
        escapeJson(query.title) + "\"}}"};

    std::string body{};
    const ScraperError err{fetchCachedPost(
        http_, id_.view(), req, payload, "anilist:s:" + urlEncode(query.title), limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const data{root.find("data")};
    const tfm::file::JsonValue* const page{(data != nullptr && data->isObject()) ? data->find("Page") : nullptr};
    const tfm::file::JsonValue* const arr{(page != nullptr && page->isObject()) ? page->find("media") : nullptr};
    if (arr == nullptr || !arr->isArray()) {
        return ScraperError::NotFound;
    }

    for (const tfm::file::JsonValue& item : arr->arrayVal) {
        if (!item.isObject()) {
            continue;
        }
        AniListMedia parsed{};
        parseMediaNode(item, parsed);
        if (parsed.id.empty() || parsed.title.empty()) {
            continue;
        }
        SearchResult sr{};
        sr.title = std::move(parsed.title);
        sr.originalTitle = std::move(parsed.originalTitle);
        sr.overview = std::move(parsed.plot);
        sr.posterUrl = std::move(parsed.posterUrl);
        sr.year = parsed.year;
        sr.externalId = {std::move(parsed.id), tfm::media::ExternalProvider::AniList, true};
        sr.score = computeMatchScore(query.title, query.year, sr.title, sr.year);
        sr.providerId = id_;
        outResults.push_back(std::move(sr));
    }
    return outResults.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

ScraperError AniListScraper::fetchMovie(const tfm::media::ExternalId& extId,
                                        const ScrapeOptions& opts,
                                        tfm::media::Movie& outMovie) {
    const LanguageCode lang{opts.language};
    (void)lang;
    if (extId.id.empty()) {
        return ScraperError::InvalidConfig;
    }
    AniListMedia parsed{};
    const ScraperError err{
        fetchAniListMedia(http_, id_, config_, limiter_, cache_, extId.id, parsed)};
    if (err != ScraperError::Ok) {
        return err;
    }

    outMovie = tfm::media::Movie{};
    outMovie.title = std::move(parsed.title);
    outMovie.originalTitle = std::move(parsed.originalTitle);
    outMovie.plot = std::move(parsed.plot);
    outMovie.year = parsed.year;
    outMovie.genres = std::move(parsed.genres);
    outMovie.externalIds.push_back({extId.id, tfm::media::ExternalProvider::AniList, true});
    if (!parsed.malId.empty()) {
        outMovie.externalIds.push_back(
            {std::move(parsed.malId), tfm::media::ExternalProvider::Mal, false});
    }
    if (parsed.rating.has_value()) {
        outMovie.ratings.push_back(std::move(*parsed.rating));
    }
    if (!parsed.posterUrl.empty()) {
        outMovie.artwork.push_back({std::move(parsed.posterUrl), tfm::media::ArtworkKind::Poster});
    }
    if (!parsed.bannerUrl.empty()) {
        outMovie.artwork.push_back({std::move(parsed.bannerUrl), tfm::media::ArtworkKind::Fanart});
    }
    return ScraperError::Ok;
}

ScraperError AniListScraper::fetchTvShow(const tfm::media::ExternalId& extId,
                                         const ScrapeOptions& opts,
                                         tfm::media::TvShow& outShow) {
    const LanguageCode lang{opts.language};
    (void)lang;
    if (extId.id.empty()) {
        return ScraperError::InvalidConfig;
    }
    AniListMedia parsed{};
    const ScraperError err{
        fetchAniListMedia(http_, id_, config_, limiter_, cache_, extId.id, parsed)};
    if (err != ScraperError::Ok) {
        return err;
    }

    outShow = tfm::media::TvShow{};
    outShow.title = std::move(parsed.title);
    outShow.originalTitle = std::move(parsed.originalTitle);
    outShow.plot = std::move(parsed.plot);
    outShow.status = std::move(parsed.status);
    outShow.year = parsed.year;
    outShow.genres = std::move(parsed.genres);
    outShow.externalIds.push_back({extId.id, tfm::media::ExternalProvider::AniList, true});
    if (!parsed.malId.empty()) {
        outShow.externalIds.push_back(
            {std::move(parsed.malId), tfm::media::ExternalProvider::Mal, false});
    }
    if (parsed.rating.has_value()) {
        outShow.ratings.push_back(std::move(*parsed.rating));
    }
    if (!parsed.posterUrl.empty()) {
        outShow.artwork.push_back({std::move(parsed.posterUrl), tfm::media::ArtworkKind::Poster});
    }
    if (!parsed.bannerUrl.empty()) {
        outShow.artwork.push_back({std::move(parsed.bannerUrl), tfm::media::ArtworkKind::Fanart});
    }
    return ScraperError::Ok;
}

ScraperError AniListScraper::fetchArtwork(const tfm::media::ExternalId& extId,
                                          ScraperMediaKind kind,
                                          const ScrapeOptions& opts,
                                          std::vector<tfm::media::ArtworkRef>& outArtwork) {
    const LanguageCode lang{opts.language};
    (void)kind;
    outArtwork.clear();
    tfm::media::Movie m{};
    const ScraperError err{fetchMovie(extId, opts, m)};
    if (err != ScraperError::Ok) {
        return err;
    }
    outArtwork = std::move(m.artwork);
    return outArtwork.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

} // namespace tfm::scraper
