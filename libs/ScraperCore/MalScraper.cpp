/// @file MalScraper.cpp
/// @brief Implementation of MyAnimeList API v2 scraper with keyless Jikan v4 fallback.
#include "MalScraper.h"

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

constexpr std::string_view kMalApiBase{"https://api.myanimelist.net/v2"};
constexpr std::string_view kJikanApiBase{"https://api.jikan.moe/v4"};

struct MalParsed final {
    std::string id{};
    std::string title{};
    std::string originalTitle{};
    std::string plot{};
    std::string status{};
    std::string posterUrl{};
    std::optional<tfm::media::ReleaseYear> year{};
    std::optional<tfm::media::RatingEntry> rating{};
    std::vector<std::string> genres{};
};

void parseMalNode(const tfm::file::JsonValue& node, MalParsed& out) {
    const std::int64_t malId{node.getInt64("mal_id", node.getInt64("id", 0))};
    if (malId > 0) {
        out.id = std::to_string(malId);
    }

    const std::string_view title{node.getString("title")};
    out.title = std::string{title};

    const std::string_view titleEn{node.getString("title_english")};
    const std::string_view titleJa{node.getString("title_japanese")};
    if (!titleEn.empty()) {
        out.title = std::string{titleEn};
    }
    if (!titleJa.empty()) {
        out.originalTitle = std::string{titleJa};
    }
    if (const tfm::file::JsonValue* const alt{node.find("alternative_titles")}; alt != nullptr && alt->isObject()) {
        const std::string_view en{alt->getString("en")};
        const std::string_view ja{alt->getString("ja")};
        if (!en.empty()) {
            out.title = std::string{en};
        }
        if (!ja.empty()) {
            out.originalTitle = std::string{ja};
        }
    }

    out.plot = std::string{node.getString("synopsis")};
    out.status = std::string{node.getString("status")};

    const std::int64_t yrNum{node.getInt64("year", 0)};
    if (yrNum >= 1888 && yrNum <= 2150) {
        out.year = tfm::media::ReleaseYear::create(static_cast<std::uint16_t>(yrNum));
    } else {
        out.year = parseYearPrefix(node.getString("start_date"));
    }

    const double mean{node.getNumber("mean", node.getNumber("score", 0.0))};
    if (mean > 0.0) {
        const auto sc{tfm::media::RatingScore::create(static_cast<float>(mean))};
        if (sc.has_value()) {
            tfm::media::RatingEntry re{};
            re.source = "mal";
            re.score = sc;
            const std::int64_t votes{node.getInt64("num_scoring_users", node.getInt64("scored_by", 0))};
            re.votes = (votes > 0) ? static_cast<std::uint32_t>(votes) : 0U;
            re.isDefault = true;
            out.rating = std::move(re);
        }
    }

    if (const tfm::file::JsonValue* const mp{node.find("main_picture")}; mp != nullptr && mp->isObject()) {
        const std::string_view large{mp->getString("large")};
        out.posterUrl = std::string{large.empty() ? mp->getString("medium") : large};
    } else if (const tfm::file::JsonValue* const imgs{node.find("images")}; imgs != nullptr && imgs->isObject()) {
        if (const tfm::file::JsonValue* const jpg{imgs->find("jpg")}; jpg != nullptr && jpg->isObject()) {
            const std::string_view large{jpg->getString("large_image_url")};
            out.posterUrl = std::string{large.empty() ? jpg->getString("image_url") : large};
        }
    }

    if (const tfm::file::JsonValue* const genres{node.find("genres")}; genres != nullptr && genres->isArray()) {
        for (const tfm::file::JsonValue& g : genres->arrayVal) {
            const std::string_view name{g.getString("name")};
            if (!name.empty()) {
                out.genres.emplace_back(name);
            }
        }
    }
}

} // namespace

MalScraper::MalScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("mal")} {}

ScraperCaps MalScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.metadata = true;
    return caps;
}

void MalScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError MalScraper::search(const ScraperQuery& query,
                                std::vector<SearchResult>& outResults) {
    outResults.clear();
    if (query.title.empty()) {
        return ScraperError::InvalidConfig;
    }

    const bool useOfficial{!config_.apiKey.empty()};
    const std::string base{
        !config_.baseUrl.empty()
            ? config_.baseUrl
            : std::string{useOfficial ? kMalApiBase : kJikanApiBase}};
    const std::string enc{urlEncode(query.title)};

    HttpRequest req{};
    req.url = base + "/anime?q=" + enc + "&limit=10";
    req.timeoutMs = config_.timeoutMs;
    if (useOfficial) {
        req.headers.emplace_back("X-MAL-CLIENT-ID", std::string{config_.apiKey.raw()});
    }

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "mal:s:" + enc, limiter_, cache_, body)};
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

    for (const tfm::file::JsonValue& entry : arr->arrayVal) {
        const tfm::file::JsonValue* const item{entry.find("node") != nullptr ? entry.find("node") : &entry};
        if (item == nullptr || !item->isObject()) {
            continue;
        }
        MalParsed parsed{};
        parseMalNode(*item, parsed);
        if (parsed.id.empty() || parsed.title.empty()) {
            continue;
        }
        SearchResult sr{};
        sr.title = std::move(parsed.title);
        sr.originalTitle = std::move(parsed.originalTitle);
        sr.overview = std::move(parsed.plot);
        sr.posterUrl = std::move(parsed.posterUrl);
        sr.year = parsed.year;
        sr.externalId = {std::move(parsed.id), tfm::media::ExternalProvider::Mal, true};
        sr.score = computeMatchScore(query.title, query.year, sr.title, sr.year);
        sr.providerId = id_;
        outResults.push_back(std::move(sr));
    }
    return outResults.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

ScraperError MalScraper::fetchMovie(const tfm::media::ExternalId& extId,
                                    const ScrapeOptions& opts,
                                    tfm::media::Movie& outMovie) {
    const LanguageCode lang{opts.language};
    (void)lang;
    if (extId.id.empty()) {
        return ScraperError::InvalidConfig;
    }

    const bool useOfficial{!config_.apiKey.empty()};
    const std::string base{
        !config_.baseUrl.empty()
            ? config_.baseUrl
            : std::string{useOfficial ? kMalApiBase : kJikanApiBase}};
    const std::string encId{urlEncode(extId.id)};

    HttpRequest req{};
    req.url = base + "/anime/" + encId;
    req.timeoutMs = config_.timeoutMs;
    if (useOfficial) {
        req.headers.emplace_back("X-MAL-CLIENT-ID", std::string{config_.apiKey.raw()});
    }

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "mal:a:" + encId, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    const tfm::file::JsonValue* const node{root.find("data") != nullptr ? root.find("data") : &root};
    if (node == nullptr || !node->isObject()) {
        return ScraperError::NotFound;
    }

    MalParsed parsed{};
    parseMalNode(*node, parsed);
    if (parsed.title.empty()) {
        return ScraperError::NotFound;
    }

    outMovie = tfm::media::Movie{};
    outMovie.title = std::move(parsed.title);
    outMovie.originalTitle = std::move(parsed.originalTitle);
    outMovie.plot = std::move(parsed.plot);
    outMovie.year = parsed.year;
    outMovie.genres = std::move(parsed.genres);
    outMovie.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Mal, true});
    if (parsed.rating.has_value()) {
        outMovie.ratings.push_back(std::move(*parsed.rating));
    }
    if (!parsed.posterUrl.empty()) {
        outMovie.artwork.push_back({std::move(parsed.posterUrl), tfm::media::ArtworkKind::Poster});
    }
    return ScraperError::Ok;
}

ScraperError MalScraper::fetchTvShow(const tfm::media::ExternalId& extId,
                                     const ScrapeOptions& opts,
                                     tfm::media::TvShow& outShow) {
    const LanguageCode lang{opts.language};
    (void)lang;
    if (extId.id.empty()) {
        return ScraperError::InvalidConfig;
    }

    const bool useOfficial{!config_.apiKey.empty()};
    const std::string base{
        !config_.baseUrl.empty()
            ? config_.baseUrl
            : std::string{useOfficial ? kMalApiBase : kJikanApiBase}};
    const std::string encId{urlEncode(extId.id)};

    HttpRequest req{};
    req.url = base + "/anime/" + encId;
    req.timeoutMs = config_.timeoutMs;
    if (useOfficial) {
        req.headers.emplace_back("X-MAL-CLIENT-ID", std::string{config_.apiKey.raw()});
    }

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "mal:a:" + encId, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    const tfm::file::JsonValue* const node{root.find("data") != nullptr ? root.find("data") : &root};
    if (node == nullptr || !node->isObject()) {
        return ScraperError::NotFound;
    }

    MalParsed parsed{};
    parseMalNode(*node, parsed);
    if (parsed.title.empty()) {
        return ScraperError::NotFound;
    }

    outShow = tfm::media::TvShow{};
    outShow.title = std::move(parsed.title);
    outShow.originalTitle = std::move(parsed.originalTitle);
    outShow.plot = std::move(parsed.plot);
    outShow.status = std::move(parsed.status);
    outShow.year = parsed.year;
    outShow.genres = std::move(parsed.genres);
    outShow.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Mal, true});
    if (parsed.rating.has_value()) {
        outShow.ratings.push_back(std::move(*parsed.rating));
    }
    if (!parsed.posterUrl.empty()) {
        outShow.artwork.push_back({std::move(parsed.posterUrl), tfm::media::ArtworkKind::Poster});
    }
    return ScraperError::Ok;
}

} // namespace tfm::scraper
