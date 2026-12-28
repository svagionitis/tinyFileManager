/// @file PodnapisiScraper.cpp
/// @brief Implementation of Podnapisi.net keyless XML subtitle scraper.
#include "PodnapisiScraper.h"

#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ArtworkDownloader.h"
#include "AsciiUtils.h"
#include "IHttpClient.h"
#include "ScraperTypes.h"
#include "ScraperUtils.h"
#include "ScraperValueObjects.h"
#include "SubtitleDownloader.h"
#include "XmlLite.h"

namespace tfm::scraper {

namespace {

constexpr std::string_view kDefaultPodnapisiBase{"https://www.podnapisi.net"};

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

std::uint32_t parseU32(std::string_view s) noexcept {
    std::uint64_t acc{0U};
    for (char ch : trimWs(s)) {
        if (!tfm::file::isAsciiDigit(ch)) {
            return 0U;
        }
        acc = (acc * 10U) + static_cast<std::uint64_t>(ch - '0');
        if (acc > 0xFFFFFFFFULL) {
            return 0xFFFFFFFFU;
        }
    }
    return static_cast<std::uint32_t>(acc);
}

std::string_view isoToPodnapisiLangId(std::string_view iso) noexcept {
    if (tfm::file::equalsIgnoreCase(iso, "en")) {
        return "2";
    }
    if (tfm::file::equalsIgnoreCase(iso, "el")) {
        return "16";
    }
    if (tfm::file::equalsIgnoreCase(iso, "de")) {
        return "5";
    }
    if (tfm::file::equalsIgnoreCase(iso, "fr")) {
        return "8";
    }
    if (tfm::file::equalsIgnoreCase(iso, "es")) {
        return "28";
    }
    if (tfm::file::equalsIgnoreCase(iso, "it")) {
        return "9";
    }
    return "0";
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

PodnapisiScraper::PodnapisiScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("podnapisi")} {}

ScraperCaps PodnapisiScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.subtitles = true;
    return caps;
}

void PodnapisiScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError PodnapisiScraper::searchSubtitles(const ScraperQuery& query,
                                               std::vector<SubtitleResult>& outSubs) {
    SubtitleQuery sq{};
    sq.title = query.title;
    sq.year = query.year;
    sq.languages = {query.options.language};
    return searchByQuery(sq, outSubs);
}

ScraperError PodnapisiScraper::searchByQuery(const SubtitleQuery& query,
                                             std::vector<SubtitleResult>& outSubs) {
    outSubs.clear();
    if (query.title.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultPodnapisiBase} : config_.baseUrl};
    std::string params{"sXML=1&sK=" + urlEncode(query.title)};
    if (query.year.has_value()) {
        params.append("&sY=" + std::to_string(query.year->value()));
    }
    if (query.seasonNumber > 0U) {
        params.append("&sTS=" + std::to_string(query.seasonNumber));
        if (query.episodeNumber > 0U) {
            params.append("&sTE=" + std::to_string(query.episodeNumber));
        }
    }
    if (!query.languages.empty()) {
        const std::string_view langId{isoToPodnapisiLangId(query.languages[0U].view())};
        if (langId != "0") {
            params.append("&sJ=" + std::string{langId});
        }
    }

    HttpRequest req{};
    req.url = base + "/subtitles/search/old?" + params;
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "podnapisi:s:" + params, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::media::XmlNode root{};
    if (tfm::media::XmlLite::parse(body, root) != tfm::media::XmlError::Ok) {
        return ScraperError::ParseError;
    }

    for (const tfm::media::XmlNode& node : root.children) {
        if (node.tag != "subtitle") {
            continue;
        }
        const std::string pid{childText(node, "pid")};
        const std::string flags{childText(node, "flags")};
        const bool isHi{flags.find('n') != std::string::npos || flags.find('h') != std::string::npos};
        if (!matchesHiPolicy(isHi, query.hiPolicy)) {
            continue;
        }
        std::string dlUrl{childText(node, "url")};
        if (dlUrl.empty() && !pid.empty()) {
            dlUrl = base + "/subtitles/" + pid + "/download";
        }
        if (!ArtworkDownloader::isSafeHttpUrl(dlUrl)) {
            continue;
        }

        SubtitleResult sub{};
        sub.downloadUrl = std::move(dlUrl);
        sub.releaseName = childText(node, "release");
        if (sub.releaseName.empty()) {
            sub.releaseName = childText(node, "title");
        }
        sub.downloadCount = parseU32(childText(node, "downloads"));
        sub.hearingImpaired = isHi;
        sub.providerId = id_;
        if (!query.languages.empty()) {
            sub.language = query.languages[0U];
        }
        outSubs.push_back(std::move(sub));
    }

    return outSubs.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

ScraperError PodnapisiScraper::downloadSubtitle(const SubtitleResult& candidate,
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
        http_, id_.view(), req, "podnapisi:dl:" + candidate.downloadUrl, limiter_, nullptr, raw)};
    if (err != ScraperError::Ok) {
        return err;
    }
    if (!SubtitleDownloader::extractSubtitlePayload(raw, outPayload)) {
        return ScraperError::ParseError;
    }
    return ScraperError::Ok;
}

} // namespace tfm::scraper
