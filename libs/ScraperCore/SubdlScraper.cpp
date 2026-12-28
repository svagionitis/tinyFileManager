/// @file SubdlScraper.cpp
/// @brief Implementation of Subdl REST API v1 subtitle provider.
#include "SubdlScraper.h"

#include <cstdint>

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ArtworkDownloader.h"
#include "AsciiUtils.h"
#include "IHttpClient.h"
#include "JsonLite.h"
#include "MediaValueObjects.h"
#include "ScraperTypes.h"
#include "ScraperUtils.h"
#include "ScraperValueObjects.h"
#include "SubtitleDownloader.h"

namespace tfm::scraper {

namespace {

constexpr std::string_view kDefaultSubdlBase{"https://api.subdl.com/api/v1"};
constexpr std::string_view kDefaultSubdlDlBase{"https://dl.subdl.com"};

bool matchesHiPolicy(bool isHi, HearingImpairedPolicy policy) noexcept {
    if (policy == HearingImpairedPolicy::Exclude) {
        return !isHi;
    }
    if (policy == HearingImpairedPolicy::Only) {
        return isHi;
    }
    return true;
}

std::string toUpperAsciiStr(std::string_view s) {
    std::string out{};
    out.reserve(s.size());
    for (char ch : s) {
        out.push_back(tfm::file::toUpperAscii(ch));
    }
    return out;
}

} // namespace

SubdlScraper::SubdlScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("subdl")} {}

ScraperCaps SubdlScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.subtitles = true;
    return caps;
}

void SubdlScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError SubdlScraper::searchSubtitles(const ScraperQuery& query,
                                           std::vector<SubtitleResult>& outSubs) {
    SubtitleQuery sq{};
    sq.title = query.title;
    sq.year = query.year;
    sq.externalId = query.externalId;
    sq.languages = {query.options.language};
    return searchByQuery(sq, outSubs);
}

ScraperError SubdlScraper::searchByQuery(const SubtitleQuery& query,
                                         std::vector<SubtitleResult>& outSubs) {
    outSubs.clear();
    if (config_.apiKey.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultSubdlBase} : config_.baseUrl};
    std::string params{};
    if (query.externalId.has_value() && !query.externalId->id.empty()) {
        if (query.externalId->provider == tfm::media::ExternalProvider::Imdb) {
            params.append("&imdb_id=" + urlEncode(query.externalId->id));
        } else if (query.externalId->provider == tfm::media::ExternalProvider::Tmdb) {
            params.append("&tmdb_id=" + urlEncode(query.externalId->id));
        }
    }
    if (!query.title.empty()) {
        params.append("&film_name=" + urlEncode(query.title));
    }
    if (query.year.has_value()) {
        params.append("&year=" + std::to_string(query.year->value()));
    }
    if (query.seasonNumber > 0U) {
        params.append("&type=tv&season_number=" + std::to_string(query.seasonNumber));
        if (query.episodeNumber > 0U) {
            params.append("&episode_number=" + std::to_string(query.episodeNumber));
        }
    } else {
        params.append("&type=movie");
    }
    if (!query.languages.empty()) {
        std::string langs{};
        for (std::size_t i{0U}; i < query.languages.size(); ++i) {
            if (i > 0U) {
                langs.push_back(',');
            }
            langs.append(toUpperAsciiStr(query.languages[i].view()));
        }
        params.append("&languages=" + langs);
    }
    if (params.empty()) {
        return ScraperError::InvalidConfig;
    }

    HttpRequest req{};
    req.url = base + "/subtitles?api_key=" + urlEncode(config_.apiKey.raw()) + params;
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "subdl:s:" + params, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const arr{root.find("subtitles")};
    if (arr == nullptr || !arr->isArray()) {
        return ScraperError::NotFound;
    }

    for (const tfm::file::JsonValue& item : arr->arrayVal) {
        if (!item.isObject()) {
            continue;
        }
        const tfm::file::JsonValue* const hiNode{item.find("hi")};
        const bool isHi{(hiNode != nullptr && hiNode->isBool()) ? hiNode->boolVal : false};
        if (!matchesHiPolicy(isHi, query.hiPolicy)) {
            continue;
        }

        const std::string_view rawUrl{item.getString("url")};
        if (rawUrl.empty()) {
            continue;
        }
        const std::string fullUrl{
            (rawUrl.front() == '/') ? (std::string{kDefaultSubdlDlBase} + std::string{rawUrl})
                                    : std::string{rawUrl}};
        if (!ArtworkDownloader::isSafeHttpUrl(fullUrl)) {
            continue;
        }

        SubtitleResult sub{};
        sub.downloadUrl = fullUrl;
        const std::string_view rel{item.getString("release_name")};
        const std::string_view name{item.getString("name")};
        sub.releaseName = std::string{!rel.empty() ? rel : name};
        sub.fileName = std::string{name};
        sub.hearingImpaired = isHi;
        sub.providerId = id_;

        const std::string_view langStr{item.getString("lang")};
        if (const auto parsedLang{LanguageCode::create(langStr)}; parsedLang.has_value()) {
            sub.language = *parsedLang;
        } else if (!query.languages.empty()) {
            sub.language = query.languages[0U];
        }
        outSubs.push_back(std::move(sub));
    }

    return outSubs.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

ScraperError SubdlScraper::downloadSubtitle(const SubtitleResult& candidate,
                                            std::string& outPayload,
                                            SubtitleQuotaInfo* outQuota) {
    (void)outQuota;
    outPayload.clear();
    if (!ArtworkDownloader::isSafeHttpUrl(candidate.downloadUrl)) {
        return ScraperError::InvalidConfig;
    }

    HttpRequest req{};
    req.url = candidate.downloadUrl;
    req.maxBodyBytes = SubtitleDownloader::kMaxPayloadBytes;
    req.timeoutMs = config_.timeoutMs;

    std::string raw{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "subdl:dl:" + candidate.downloadUrl, limiter_, nullptr, raw)};
    if (err != ScraperError::Ok) {
        return err;
    }
    if (!SubtitleDownloader::extractSubtitlePayload(raw, outPayload)) {
        return ScraperError::ParseError;
    }
    return ScraperError::Ok;
}

} // namespace tfm::scraper
