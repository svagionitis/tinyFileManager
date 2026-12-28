/// @file GestdownScraper.cpp
/// @brief Implementation of Gestdown (Addic7ed mirror) keyless TV-episode subtitle scraper.
#include "GestdownScraper.h"

#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ArtworkDownloader.h"
#include "IHttpClient.h"
#include "JsonLite.h"
#include "MediaValueObjects.h"
#include "ScraperTypes.h"
#include "ScraperUtils.h"
#include "ScraperValueObjects.h"
#include "SubtitleDownloader.h"

namespace tfm::scraper {

namespace {

constexpr std::string_view kDefaultGestdownBase{"https://api.gestdown.info"};

bool matchesHiPolicy(bool isHi, HearingImpairedPolicy policy) noexcept {
    if (policy == HearingImpairedPolicy::Exclude) {
        return !isHi;
    }
    if (policy == HearingImpairedPolicy::Only) {
        return isHi;
    }
    return true;
}

} // namespace

GestdownScraper::GestdownScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("gestdown")} {}

ScraperCaps GestdownScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.subtitles = true;
    return caps;
}

void GestdownScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError GestdownScraper::searchSubtitles(const ScraperQuery& query,
                                              std::vector<SubtitleResult>& outSubs) {
    SubtitleQuery sq{};
    sq.title = query.title;
    sq.externalId = query.externalId;
    sq.languages = {query.options.language};
    return searchByQuery(sq, outSubs);
}

ScraperError GestdownScraper::searchByQuery(const SubtitleQuery& query,
                                            std::vector<SubtitleResult>& outSubs) {
    outSubs.clear();
    if ((query.seasonNumber == 0U) || (query.episodeNumber == 0U)) {
        return ScraperError::NotFound;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultGestdownBase} : config_.baseUrl};

    // Step 1: Resolve Gestdown show UUID via TVDb external ID or show title search.
    std::string showUrl{};
    std::string showCacheKey{};
    if (query.externalId.has_value() &&
        query.externalId->provider == tfm::media::ExternalProvider::Tvdb &&
        !query.externalId->id.empty()) {
        const std::string enc{urlEncode(query.externalId->id)};
        showUrl = base + "/shows/external/tvdb/" + enc;
        showCacheKey = "gestdown:tvdb:" + enc;
    } else if (!query.title.empty()) {
        const std::string enc{urlEncode(query.title)};
        showUrl = base + "/shows/search/" + enc;
        showCacheKey = "gestdown:show:" + enc;
    } else {
        return ScraperError::InvalidConfig;
    }

    HttpRequest sReq{};
    sReq.url = showUrl;
    sReq.timeoutMs = config_.timeoutMs;
    std::string sBody{};
    const ScraperError sErr{
        fetchCachedGet(http_, id_.view(), sReq, showCacheKey, limiter_, cache_, sBody)};
    if (sErr != ScraperError::Ok) {
        return sErr;
    }

    tfm::file::JsonValue sRoot{};
    if (tfm::file::JsonLite::parse(sBody, sRoot) != tfm::file::JsonError::Ok || !sRoot.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const shows{sRoot.find("shows")};
    if (shows == nullptr || !shows->isArray() || shows->arrayVal.empty()) {
        return ScraperError::NotFound;
    }
    const std::string_view showId{shows->arrayVal[0U].getString("id")};
    if (showId.empty()) {
        return ScraperError::NotFound;
    }

    // Step 2: Fetch episode subtitles for requested language.
    const std::string langStr{
        query.languages.empty() ? std::string{"en"} : std::string{query.languages[0U].view()}};
    const std::string epPath{
        "/subtitles/get/" + urlEncode(showId) + "/" + std::to_string(query.seasonNumber) + "/" +
        std::to_string(query.episodeNumber) + "/" + urlEncode(langStr)};
    HttpRequest eReq{};
    eReq.url = base + epPath;
    eReq.timeoutMs = config_.timeoutMs;

    std::string eBody{};
    const ScraperError eErr{
        fetchCachedGet(http_, id_.view(), eReq, "gestdown:ep:" + epPath, limiter_, cache_, eBody)};
    if (eErr != ScraperError::Ok) {
        return eErr;
    }

    tfm::file::JsonValue eRoot{};
    if (tfm::file::JsonLite::parse(eBody, eRoot) != tfm::file::JsonError::Ok || !eRoot.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const subs{eRoot.find("matchingSubtitles")};
    if (subs == nullptr || !subs->isArray()) {
        return ScraperError::NotFound;
    }

    for (const tfm::file::JsonValue& item : subs->arrayVal) {
        if (!item.isObject()) {
            continue;
        }
        const tfm::file::JsonValue* const hiNode{item.find("hearingImpaired")};
        const bool isHi{(hiNode != nullptr && hiNode->isBool()) ? hiNode->boolVal : false};
        if (!matchesHiPolicy(isHi, query.hiPolicy)) {
            continue;
        }
        const std::string_view subId{item.getString("subtitleId")};
        if (subId.empty()) {
            continue;
        }
        const std::string dlUrl{base + "/subtitles/download/" + urlEncode(subId)};
        if (!ArtworkDownloader::isSafeHttpUrl(dlUrl)) {
            continue;
        }

        SubtitleResult sub{};
        sub.downloadUrl = dlUrl;
        sub.releaseName = std::string{item.getString("version")};
        sub.hearingImpaired = isHi;
        const std::int64_t dlCnt{item.getInt64("downloadCount", 0)};
        sub.downloadCount = (dlCnt > 0) ? static_cast<std::uint32_t>(dlCnt) : 0U;
        sub.providerId = id_;
        if (!query.languages.empty()) {
            sub.language = query.languages[0U];
        }
        outSubs.push_back(std::move(sub));
    }

    return outSubs.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

ScraperError GestdownScraper::downloadSubtitle(const SubtitleResult& candidate,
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
    const ScraperError err{fetchCachedGet(
        http_, id_.view(), req, "gestdown:dl:" + candidate.downloadUrl, limiter_, nullptr, raw)};
    if (err != ScraperError::Ok) {
        return err;
    }
    if (!SubtitleDownloader::extractSubtitlePayload(raw, outPayload)) {
        return ScraperError::ParseError;
    }
    return ScraperError::Ok;
}

} // namespace tfm::scraper
