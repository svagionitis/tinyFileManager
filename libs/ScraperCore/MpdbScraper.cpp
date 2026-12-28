/// @file MpdbScraper.cpp
/// @brief Implementation of MPDB.tv French/European movie metadata and artwork scraper.
#include "MpdbScraper.h"

#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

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

constexpr std::string_view kDefaultMpdbBase{"https://mpdb.tv/api/v1"};

} // namespace

MpdbScraper::MpdbScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("mpdb")} {}

ScraperCaps MpdbScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.metadata = true;
    caps.artwork = true;
    return caps;
}

std::vector<ScraperOptionDef> MpdbScraper::configSchema() const {
    return {
        {"username", "Username", "MPDB.tv account username.",
         ScraperOptionType::Text, ScraperOptionValue::makeText(""), {}, 0, 0, true},
        {"aboKey", "Subscription Key", "MPDB.tv subscriber API key.",
         ScraperOptionType::Secret, ScraperOptionValue::makeSecret(""), {}, 0, 0, true}
    };
}

void MpdbScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError MpdbScraper::search(const ScraperQuery& query,
                                 std::vector<SearchResult>& outResults) {
    outResults.clear();
    if (query.mediaKind == ScraperMediaKind::TvShow) {
        return ScraperError::NotFound;
    }
    if (config_.apiKey.empty() || query.title.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultMpdbBase} : config_.baseUrl};
    const std::string enc{urlEncode(query.title)};
    HttpRequest req{};
    req.url = base + "/search?apikey=" + urlEncode(config_.apiKey.raw()) + "&q=" + enc;
    const std::string_view username{config_.getString("username")};
    if (!username.empty()) {
        req.url += "&username=" + urlEncode(username);
    }
    const std::string_view aboKey{config_.getString("aboKey")};
    if (!aboKey.empty()) {
        req.url += "&abokey=" + urlEncode(aboKey);
    }
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "mpdb:s:" + enc, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    const tfm::file::JsonValue* const arr{root.find("movies")};
    if (arr == nullptr || !arr->isArray()) {
        return ScraperError::NotFound;
    }

    for (const tfm::file::JsonValue& item : arr->arrayVal) {
        if (!item.isObject()) {
            continue;
        }
        const std::string_view title{item.getString("title")};
        const std::int64_t mid{item.getInt64("id", 0)};
        if (title.empty() || mid <= 0) {
            continue;
        }
        SearchResult sr{};
        sr.title = std::string{title};
        sr.originalTitle = std::string{item.getString("original_title")};
        sr.posterUrl = std::string{item.getString("poster")};
        sr.year = parseYearPrefix(item.getString("release_date"));
        sr.externalId = {std::to_string(mid), tfm::media::ExternalProvider::Mpdb, true};
        sr.score = computeMatchScore(query.title, query.year, sr.title, sr.year);
        sr.providerId = id_;
        outResults.push_back(std::move(sr));
    }
    return outResults.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

ScraperError MpdbScraper::fetchMovie(const tfm::media::ExternalId& extId,
                                     const ScrapeOptions& opts,
                                     tfm::media::Movie& outMovie) {
    const LanguageCode lang{opts.language};
    (void)lang;
    if (config_.apiKey.empty() || extId.id.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultMpdbBase} : config_.baseUrl};
    const std::string encId{urlEncode(extId.id)};
    HttpRequest req{};
    req.url = base + "/movie/" + encId + "?apikey=" + urlEncode(config_.apiKey.raw());
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "mpdb:m:" + encId, limiter_, cache_, body)};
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

    outMovie = tfm::media::Movie{};
    outMovie.title = std::string{title};
    outMovie.originalTitle = std::string{root.getString("original_title")};
    outMovie.plot = std::string{root.getString("synopsis")};
    outMovie.year = parseYearPrefix(root.getString("release_date"));
    const std::int64_t rt{root.getInt64("runtime", 0)};
    if (rt > 0 && rt <= 0xFFFF) {
        outMovie.runtime = tfm::media::RuntimeSeconds::fromMinutes(static_cast<std::uint16_t>(rt));
    }

    outMovie.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Mpdb, true});
    const std::string_view imdb{root.getString("imdb_id")};
    if (!imdb.empty()) {
        outMovie.externalIds.push_back({std::string{imdb}, tfm::media::ExternalProvider::Imdb, false});
    }
    const std::int64_t tmdb{root.getInt64("tmdb_id", 0)};
    if (tmdb > 0) {
        outMovie.externalIds.push_back(
            {std::to_string(tmdb), tfm::media::ExternalProvider::Tmdb, false});
    }

    const double rat{root.getNumber("rating", 0.0)};
    if (rat > 0.0) {
        const auto sc{tfm::media::RatingScore::create(static_cast<float>(rat))};
        if (sc.has_value()) {
            tfm::media::RatingEntry re{};
            re.source = "mpdb";
            re.score = sc;
            re.isDefault = true;
            outMovie.ratings.push_back(std::move(re));
        }
    }

    if (const tfm::file::JsonValue* const genres{root.find("genres")}; genres != nullptr && genres->isArray()) {
        for (const tfm::file::JsonValue& g : genres->arrayVal) {
            if (g.isString() && !g.stringVal.empty()) {
                outMovie.genres.push_back(g.stringVal);
            }
        }
    }
    if (const tfm::file::JsonValue* const dirs{root.find("directors")}; dirs != nullptr && dirs->isArray()) {
        for (const tfm::file::JsonValue& d : dirs->arrayVal) {
            if (d.isString() && !d.stringVal.empty()) {
                outMovie.directors.push_back(d.stringVal);
            }
        }
    }
    if (const tfm::file::JsonValue* const actors{root.find("actors")}; actors != nullptr && actors->isArray()) {
        for (const tfm::file::JsonValue& a : actors->arrayVal) {
            if (!a.isObject()) {
                continue;
            }
            tfm::media::Person p{};
            p.name = std::string{a.getString("name")};
            p.role = std::string{a.getString("role")};
            if (!p.name.empty()) {
                outMovie.cast.push_back(std::move(p));
            }
        }
    }

    const std::string_view poster{root.getString("poster")};
    if (!poster.empty()) {
        outMovie.artwork.push_back({std::string{poster}, tfm::media::ArtworkKind::Poster});
    }
    const std::string_view fanart{root.getString("fanart")};
    if (!fanart.empty()) {
        outMovie.artwork.push_back({std::string{fanart}, tfm::media::ArtworkKind::Fanart});
    }
    return ScraperError::Ok;
}

ScraperError MpdbScraper::fetchTvShow(const tfm::media::ExternalId& extId,
                                      const ScrapeOptions& opts,
                                      tfm::media::TvShow& outShow) {
    const LanguageCode lang{opts.language};
    (void)extId;
    (void)lang;
    outShow = tfm::media::TvShow{};
    return ScraperError::NotFound;
}

ScraperError MpdbScraper::fetchArtwork(const tfm::media::ExternalId& extId,
                                       ScraperMediaKind kind,
                                       const ScrapeOptions& opts,
                                       std::vector<tfm::media::ArtworkRef>& outArtwork) {
    const LanguageCode lang{opts.language};
    outArtwork.clear();
    if (kind != ScraperMediaKind::Movie) {
        return ScraperError::NotFound;
    }
    tfm::media::Movie m{};
    const ScraperError err{fetchMovie(extId, opts, m)};
    if (err != ScraperError::Ok) {
        return err;
    }
    outArtwork = std::move(m.artwork);
    return outArtwork.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

} // namespace tfm::scraper
