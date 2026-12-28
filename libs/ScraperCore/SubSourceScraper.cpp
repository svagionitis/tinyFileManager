/// @file SubSourceScraper.cpp
/// @brief Implementation of SubSource REST JSON subtitle provider.
#include "SubSourceScraper.h"

#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ArtworkDownloader.h"
#include "IHttpClient.h"
#include "JsonLite.h"
#include "RateLimiter.h"
#include "ResponseCache.h"
#include "ScraperTypes.h"
#include "ScraperUtils.h"
#include "ScraperValueObjects.h"
#include "SubtitleDownloader.h"

namespace tfm::scraper {

namespace {

constexpr std::string_view kDefaultSubSourceBase{"https://api.subsource.net/api"};

std::string escapeJson(std::string_view raw) {
    std::string out{};
    out.reserve(raw.size());
    for (char ch : raw) {
        if (ch == '"' || ch == '\\') {
            out.push_back('\\');
        }
        out.push_back(ch);
    }
    return out;
}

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

SubSourceScraper::SubSourceScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("subsource")} {}

ScraperCaps SubSourceScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.subtitles = true;
    return caps;
}

void SubSourceScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError SubSourceScraper::searchSubtitles(const ScraperQuery& query,
                                               std::vector<SubtitleResult>& outSubs) {
    SubtitleQuery sq{};
    sq.title = query.title;
    sq.year = query.year;
    sq.externalId = query.externalId;
    sq.languages = {query.language};
    return searchByQuery(sq, outSubs);
}

ScraperError SubSourceScraper::searchByQuery(const SubtitleQuery& query,
                                             std::vector<SubtitleResult>& outSubs) {
    outSubs.clear();
    if (config_.apiKey.empty() || query.title.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultSubSourceBase} : config_.baseUrl};

    // Step 1: Resolve movie/show linkName via POST /searchMovie.
    if (limiter_ != nullptr && !limiter_->tryAcquire(id_.view())) {
        return ScraperError::RateLimited;
    }
    HttpRequest sReq{};
    sReq.url = base + "/searchMovie";
    sReq.timeoutMs = config_.timeoutMs;
    sReq.headers.emplace_back("Content-Type", "application/json");
    sReq.headers.emplace_back("X-API-Key", std::string{config_.apiKey.raw()});

    HttpResponse sResp{};
    const std::string sPayload{"{\"query\":\"" + escapeJson(query.title) + "\"}"};
    const bool sOk{http_.post(sReq, sPayload, sResp)};
    const ScraperError sErr{mapHttpStatus(sOk, sResp.statusCode)};
    if (sErr != ScraperError::Ok) {
        return sErr;
    }

    tfm::file::JsonValue sRoot{};
    if (tfm::file::JsonLite::parse(sResp.body, sRoot) != tfm::file::JsonError::Ok || !sRoot.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const found{sRoot.find("found")};
    if (found == nullptr || !found->isArray() || found->arrayVal.empty()) {
        return ScraperError::NotFound;
    }
    const std::string_view linkName{found->arrayVal[0U].getString("linkName")};
    if (linkName.empty()) {
        return ScraperError::NotFound;
    }

    // Step 2: Fetch subtitle list via POST /getMovie.
    if (limiter_ != nullptr && !limiter_->tryAcquire(id_.view())) {
        return ScraperError::RateLimited;
    }
    HttpRequest gReq{};
    gReq.url = base + "/getMovie";
    gReq.timeoutMs = config_.timeoutMs;
    gReq.headers.emplace_back("Content-Type", "application/json");
    gReq.headers.emplace_back("X-API-Key", std::string{config_.apiKey.raw()});

    HttpResponse gResp{};
    const std::string gPayload{"{\"movieName\":\"" + escapeJson(linkName) + "\"}"};
    const bool gOk{http_.post(gReq, gPayload, gResp)};
    const ScraperError gErr{mapHttpStatus(gOk, gResp.statusCode)};
    if (gErr != ScraperError::Ok) {
        return gErr;
    }

    tfm::file::JsonValue gRoot{};
    if (tfm::file::JsonLite::parse(gResp.body, gRoot) != tfm::file::JsonError::Ok || !gRoot.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const subs{gRoot.find("subs")};
    if (subs == nullptr || !subs->isArray()) {
        return ScraperError::NotFound;
    }

    for (const tfm::file::JsonValue& item : subs->arrayVal) {
        if (!item.isObject()) {
            continue;
        }
        const tfm::file::JsonValue* const hiNode{item.find("hi")};
        const bool isHi{(hiNode != nullptr && hiNode->isBool()) ? hiNode->boolVal : false};
        if (!matchesHiPolicy(isHi, query.hiPolicy)) {
            continue;
        }
        const std::string_view link{item.getString("link")};
        const std::string dlUrl{
            (!link.empty() && link.front() == '/') ? (base + std::string{link}) : std::string{link}};
        if (!ArtworkDownloader::isSafeHttpUrl(dlUrl)) {
            continue;
        }

        SubtitleResult sub{};
        sub.downloadUrl = dlUrl;
        sub.releaseName = std::string{item.getString("releaseName")};
        sub.hearingImpaired = isHi;
        const std::int64_t subId{item.getInt64("subId", 0)};
        sub.fileId = (subId > 0) ? static_cast<std::uint64_t>(subId) : 0U;
        sub.providerId = id_;
        if (!query.languages.empty()) {
            sub.language = query.languages[0U];
        }
        outSubs.push_back(std::move(sub));
    }

    return outSubs.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

ScraperError SubSourceScraper::downloadSubtitle(const SubtitleResult& candidate,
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
    if (!config_.apiKey.empty()) {
        req.headers.emplace_back("X-API-Key", std::string{config_.apiKey.raw()});
    }

    std::string raw{};
    const ScraperError err{fetchCachedGet(
        http_, id_.view(), req, "subsource:dl:" + candidate.downloadUrl, limiter_, nullptr, raw)};
    if (err != ScraperError::Ok) {
        return err;
    }
    if (!SubtitleDownloader::extractSubtitlePayload(raw, outPayload)) {
        return ScraperError::ParseError;
    }
    return ScraperError::Ok;
}

} // namespace tfm::scraper
