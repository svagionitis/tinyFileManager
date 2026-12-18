/// @file BsPlayerScraper.cpp
/// @brief Implementation of BSPlayer keyless XML/SOAP 64-bit hash subtitle scraper.
#include "BsPlayerScraper.h"

#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ArtworkDownloader.h"
#include "IHttpClient.h"
#include "RateLimiter.h"
#include "ResponseCache.h"
#include "ScraperTypes.h"
#include "ScraperUtils.h"
#include "ScraperValueObjects.h"
#include "SubtitleDownloader.h"
#include "XmlLite.h"

namespace tfm::scraper {

namespace {

constexpr std::string_view kDefaultBsPlayerBase{"http://api.bsplayer-subtitles.com/v1.php"};

std::string_view trimWs(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.remove_prefix(1U);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.remove_suffix(1U);
    }
    return s;
}

std::string childText(const tfm::media::XmlNode& node, std::string_view tag) {
    const tfm::media::XmlNode* const ch{node.findChild(tag)};
    return (ch == nullptr) ? std::string{} : std::string{trimWs(ch->text)};
}

void collectItems(const tfm::media::XmlNode& node,
                  std::vector<const tfm::media::XmlNode*>& out,
                  std::size_t depth) {
    if (depth > 16U) {
        return;
    }
    if (node.tag == "item") {
        out.push_back(&node);
        return;
    }
    for (const tfm::media::XmlNode& ch : node.children) {
        collectItems(ch, out, depth + 1U);
    }
}

} // namespace

BsPlayerScraper::BsPlayerScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("bsplayer")} {}

ScraperCaps BsPlayerScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.subtitles = true;
    return caps;
}

void BsPlayerScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError BsPlayerScraper::searchSubtitles(const ScraperQuery& query,
                                              std::vector<SubtitleResult>& outSubs) {
    (void)query;
    outSubs.clear();
    return ScraperError::NotFound;
}

ScraperError BsPlayerScraper::searchByQuery(const SubtitleQuery& query,
                                            std::vector<SubtitleResult>& outSubs) {
    outSubs.clear();
    if (query.searchMode == SubtitleSearchMode::NameOnly || query.movieHash.empty()) {
        return ScraperError::NotFound;
    }

    const std::string url{
        config_.baseUrl.empty() ? std::string{kDefaultBsPlayerBase} : config_.baseUrl};
    const std::string langCode{
        query.languages.empty() ? std::string{"eng"} : std::string{query.languages[0U].view()}};
    const std::string cacheKey{"bsplayer:h:" + query.movieHash + ":" + langCode};

    std::string body{};
    if (cache_ == nullptr || !cache_->get(cacheKey, body)) {
        if (limiter_ != nullptr && !limiter_->tryAcquire(id_.view())) {
            return ScraperError::RateLimited;
        }
        HttpRequest req{};
        req.url = url;
        req.timeoutMs = config_.timeoutMs;
        req.headers.emplace_back("Content-Type", "text/xml; charset=utf-8");
        req.headers.emplace_back("SOAPAction", "\"http://api.bsplayer-subtitles.com/v1.php#searchSubtitles\"");

        const std::string soapBody{
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
            "<SOAP-ENV:Envelope xmlns:SOAP-ENV=\"http://schemas.xmlsoap.org/soap/envelope/\">"
            "<SOAP-ENV:Body><searchSubtitles>"
            "<movieHash>" + query.movieHash + "</movieHash>"
            "<movieSize>" + std::to_string(query.movieByteSize) + "</movieSize>"
            "<languageId>" + langCode + "</languageId>"
            "</searchSubtitles></SOAP-ENV:Body></SOAP-ENV:Envelope>"};

        HttpResponse resp{};
        const bool ok{http_.post(req, soapBody, resp)};
        const ScraperError err{mapHttpStatus(ok, resp.statusCode)};
        if (err != ScraperError::Ok) {
            return err;
        }
        body = std::move(resp.body);
        if (cache_ != nullptr) {
            cache_->put(cacheKey, body);
        }
    }

    tfm::media::XmlNode root{};
    if (tfm::media::XmlLite::parse(body, root) != tfm::media::XmlError::Ok) {
        return ScraperError::ParseError;
    }

    std::vector<const tfm::media::XmlNode*> items{};
    collectItems(root, items, 0U);
    for (const tfm::media::XmlNode* item : items) {
        const std::string dlUrl{childText(*item, "subDownloadLink")};
        if (!ArtworkDownloader::isSafeHttpUrl(dlUrl)) {
            continue;
        }
        SubtitleResult sub{};
        sub.downloadUrl = dlUrl;
        sub.releaseName = childText(*item, "subName");
        sub.fileName = sub.releaseName;
        const std::string fmt{childText(*item, "subFormat")};
        if (!fmt.empty()) {
            sub.format = fmt;
        }
        sub.hashMatched = true;
        sub.providerId = id_;
        if (!query.languages.empty()) {
            sub.language = query.languages[0U];
        }
        outSubs.push_back(std::move(sub));
    }
    return outSubs.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

ScraperError BsPlayerScraper::downloadSubtitle(const SubtitleResult& candidate,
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
        http_, id_.view(), req, "bsplayer:dl:" + candidate.downloadUrl, limiter_, nullptr, raw)};
    if (err != ScraperError::Ok) {
        return err;
    }
    if (!SubtitleDownloader::extractSubtitlePayload(raw, outPayload)) {
        return ScraperError::ParseError;
    }
    return ScraperError::Ok;
}

} // namespace tfm::scraper
