/// @file TvMazeScraper.cpp
/// @brief Implementation of TVMaze keyless REST JSON TV show scraper.
#include "TvMazeScraper.h"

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

constexpr std::string_view kDefaultTvMazeBase{"https://api.tvmaze.com"};

std::string stripHtmlTags(std::string_view raw) {
    std::string out{};
    out.reserve(raw.size());
    bool inTag{false};
    for (char ch : raw) {
        if (ch == '<') {
            inTag = true;
            continue;
        }
        if (ch == '>') {
            inTag = false;
            continue;
        }
        if (!inTag) {
            out.push_back(ch);
        }
    }
    return out;
}

void parseShowObject(const tfm::file::JsonValue& show, tfm::media::TvShow& outShow) {
    outShow = tfm::media::TvShow{};
    outShow.title = std::string{show.getString("name")};
    outShow.status = std::string{show.getString("status")};
    outShow.plot = stripHtmlTags(show.getString("summary"));
    outShow.year = parseYearPrefix(show.getString("premiered"));

    const std::int64_t id{show.getInt64("id", 0)};
    if (id > 0) {
        outShow.externalIds.push_back(
            {std::to_string(id), tfm::media::ExternalProvider::TvMaze, true});
    }
    if (const tfm::file::JsonValue* const ext{show.find("externals")}; ext != nullptr && ext->isObject()) {
        const std::string_view imdb{ext->getString("imdb")};
        if (!imdb.empty()) {
            outShow.externalIds.push_back(
                {std::string{imdb}, tfm::media::ExternalProvider::Imdb, false});
        }
        const std::int64_t tvdb{ext->getInt64("thetvdb", 0)};
        if (tvdb > 0) {
            outShow.externalIds.push_back(
                {std::to_string(tvdb), tfm::media::ExternalProvider::Tvdb, false});
        }
    }

    if (const tfm::file::JsonValue* const rat{show.find("rating")}; rat != nullptr && rat->isObject()) {
        const double avg{rat->getNumber("average", 0.0)};
        if (avg > 0.0) {
            const auto sc{tfm::media::RatingScore::create(static_cast<float>(avg))};
            if (sc.has_value()) {
                tfm::media::RatingEntry re{};
                re.source = "tvmaze";
                re.score = sc;
                re.isDefault = true;
                outShow.ratings.push_back(std::move(re));
            }
        }
    }

    if (const tfm::file::JsonValue* const genres{show.find("genres")}; genres != nullptr && genres->isArray()) {
        for (const tfm::file::JsonValue& g : genres->arrayVal) {
            if (g.isString() && !g.stringVal.empty()) {
                outShow.genres.push_back(g.stringVal);
            }
        }
    }

    if (const tfm::file::JsonValue* const img{show.find("image")}; img != nullptr && img->isObject()) {
        const std::string_view orig{img->getString("original")};
        const std::string_view med{img->getString("medium")};
        const std::string_view url{orig.empty() ? med : orig};
        if (!url.empty()) {
            outShow.artwork.push_back({std::string{url}, tfm::media::ArtworkKind::Poster});
        }
    }

    if (const tfm::file::JsonValue* const emb{show.find("_embedded")}; emb != nullptr && emb->isObject()) {
        if (const tfm::file::JsonValue* const cast{emb->find("cast")}; cast != nullptr && cast->isArray()) {
            for (const tfm::file::JsonValue& entry : cast->arrayVal) {
                if (!entry.isObject()) {
                    continue;
                }
                const tfm::file::JsonValue* const pNode{entry.find("person")};
                const tfm::file::JsonValue* const cNode{entry.find("character")};
                if (pNode == nullptr || !pNode->isObject()) {
                    continue;
                }
                tfm::media::Person person{};
                person.name = std::string{pNode->getString("name")};
                if (cNode != nullptr && cNode->isObject()) {
                    person.role = std::string{cNode->getString("name")};
                }
                if (const tfm::file::JsonValue* const pImg{pNode->find("image")};
                    pImg != nullptr && pImg->isObject()) {
                    person.thumbUrl = std::string{pImg->getString("medium")};
                }
                if (!person.name.empty()) {
                    outShow.cast.push_back(std::move(person));
                }
            }
        }
    }
}

} // namespace

TvMazeScraper::TvMazeScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("tvmaze")} {}

ScraperCaps TvMazeScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.metadata = true;
    return caps;
}

void TvMazeScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError TvMazeScraper::search(const ScraperQuery& query,
                                   std::vector<SearchResult>& outResults) {
    outResults.clear();
    if (query.mediaKind == ScraperMediaKind::Movie) {
        return ScraperError::NotFound;
    }
    if (query.title.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultTvMazeBase} : config_.baseUrl};
    const std::string enc{urlEncode(query.title)};
    HttpRequest req{};
    req.url = base + "/search/shows?q=" + enc;
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "tvmaze:s:" + enc, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isArray()) {
        return ScraperError::ParseError;
    }

    for (const tfm::file::JsonValue& entry : root.arrayVal) {
        const tfm::file::JsonValue* const show{entry.find("show")};
        if (show == nullptr || !show->isObject()) {
            continue;
        }
        const std::string_view name{show->getString("name")};
        const std::int64_t sid{show->getInt64("id", 0)};
        if (name.empty() || sid <= 0) {
            continue;
        }
        SearchResult sr{};
        sr.title = std::string{name};
        sr.overview = stripHtmlTags(show->getString("summary"));
        sr.year = parseYearPrefix(show->getString("premiered"));
        if (const tfm::file::JsonValue* const img{show->find("image")}; img != nullptr && img->isObject()) {
            sr.posterUrl = std::string{img->getString("medium")};
        }
        sr.externalId = {std::to_string(sid), tfm::media::ExternalProvider::TvMaze, true};
        sr.score = computeMatchScore(query.title, query.year, sr.title, sr.year);
        sr.providerId = id_;
        outResults.push_back(std::move(sr));
    }
    return outResults.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

ScraperError TvMazeScraper::fetchMovie(const tfm::media::ExternalId& extId,
                                       const ScrapeOptions& opts,
                                       tfm::media::Movie& outMovie) {
    const LanguageCode lang{opts.language};
    (void)extId;
    (void)lang;
    outMovie = tfm::media::Movie{};
    return ScraperError::NotFound;
}

ScraperError TvMazeScraper::fetchTvShow(const tfm::media::ExternalId& extId,
                                        const ScrapeOptions& opts,
                                        tfm::media::TvShow& outShow) {
    const LanguageCode lang{opts.language};
    (void)lang;
    if (extId.id.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultTvMazeBase} : config_.baseUrl};
    const std::string encId{urlEncode(extId.id)};
    HttpRequest req{};
    if (extId.provider == tfm::media::ExternalProvider::Imdb) {
        req.url = base + "/lookup/shows?imdb=" + encId;
    } else if (extId.provider == tfm::media::ExternalProvider::Tvdb) {
        req.url = base + "/lookup/shows?thetvdb=" + encId;
    } else {
        req.url = base + "/shows/" + encId + "?embed=cast";
    }
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "tvmaze:t:" + encId, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    parseShowObject(root, outShow);
    return outShow.title.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

} // namespace tfm::scraper
