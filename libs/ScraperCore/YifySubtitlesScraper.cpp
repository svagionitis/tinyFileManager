/// @file YifySubtitlesScraper.cpp
/// @brief Implementation of YIFY Subtitles keyless movie scraper (zero std::regex).
#include "YifySubtitlesScraper.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ArtworkDownloader.h"
#include "AsciiUtils.h"
#include "IHttpClient.h"
#include "MediaValueObjects.h"
#include "ScraperTypes.h"
#include "ScraperUtils.h"
#include "ScraperValueObjects.h"
#include "SubtitleDownloader.h"

namespace tfm::scraper {

namespace {

constexpr std::string_view kDefaultYifyBase{"https://yifysubtitles.ch"};
constexpr std::size_t kMaxHtmlBytes{2U * 1024U * 1024U};
constexpr std::size_t kMaxRows{128U};

bool matchesHiPolicy(bool isHi, HearingImpairedPolicy policy) noexcept {
    if (policy == HearingImpairedPolicy::Exclude) {
        return !isHi;
    }
    if (policy == HearingImpairedPolicy::Only) {
        return isHi;
    }
    return true;
}

bool langAllowed(std::string_view iso, const std::vector<LanguageCode>& allowed) noexcept {
    if (allowed.empty()) {
        return true;
    }
    for (const LanguageCode& lc : allowed) {
        if (tfm::file::equalsIgnoreCase(lc.view(), iso)) {
            return true;
        }
    }
    return false;
}

std::string stripTagsAndTrim(std::string_view raw) {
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
    while (!out.empty() && (out.front() == ' ' || out.front() == '\t' || out.front() == '\r' || out.front() == '\n')) {
        out.erase(out.begin());
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '\t' || out.back() == '\r' || out.back() == '\n')) {
        out.pop_back();
    }
    return out;
}

std::string extractFirstSpanText(std::string_view row, std::string_view marker) {
    const std::size_t p{row.find(marker)};
    if (p == std::string_view::npos) {
        return std::string{};
    }
    const std::size_t gt{row.find('>', p)};
    if (gt == std::string_view::npos) {
        return std::string{};
    }
    const std::size_t close{row.find("</span>", gt + 1U)};
    if (close == std::string_view::npos) {
        return std::string{};
    }
    return stripTagsAndTrim(row.substr(gt + 1U, close - (gt + 1U)));
}

} // namespace

YifySubtitlesScraper::YifySubtitlesScraper(IHttpClient& http,
                                           RateLimiter* limiter,
                                           ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("yifysubtitles")} {}

ScraperCaps YifySubtitlesScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.subtitles = true;
    return caps;
}

void YifySubtitlesScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

std::string_view YifySubtitlesScraper::mapLanguageNameToIso(std::string_view name) noexcept {
    if (tfm::file::equalsIgnoreCase(name, "english")) {
        return "en";
    }
    if (tfm::file::equalsIgnoreCase(name, "greek")) {
        return "el";
    }
    if (tfm::file::equalsIgnoreCase(name, "french")) {
        return "fr";
    }
    if (tfm::file::equalsIgnoreCase(name, "german")) {
        return "de";
    }
    if (tfm::file::equalsIgnoreCase(name, "spanish")) {
        return "es";
    }
    if (tfm::file::equalsIgnoreCase(name, "italian")) {
        return "it";
    }
    if (tfm::file::equalsIgnoreCase(name, "portuguese") ||
        tfm::file::equalsIgnoreCase(name, "brazilian portuguese")) {
        return "pt";
    }
    if (tfm::file::equalsIgnoreCase(name, "dutch")) {
        return "nl";
    }
    if (tfm::file::equalsIgnoreCase(name, "polish")) {
        return "pl";
    }
    if (tfm::file::equalsIgnoreCase(name, "russian")) {
        return "ru";
    }
    if (tfm::file::equalsIgnoreCase(name, "japanese")) {
        return "ja";
    }
    if (tfm::file::equalsIgnoreCase(name, "korean")) {
        return "ko";
    }
    if (tfm::file::equalsIgnoreCase(name, "chinese")) {
        return "zh";
    }
    if (tfm::file::equalsIgnoreCase(name, "arabic")) {
        return "ar";
    }
    if (tfm::file::equalsIgnoreCase(name, "turkish")) {
        return "tr";
    }
    if (tfm::file::equalsIgnoreCase(name, "swedish")) {
        return "sv";
    }
    return "";
}

ScraperError YifySubtitlesScraper::searchSubtitles(const ScraperQuery& query,
                                                   std::vector<SubtitleResult>& outSubs) {
    SubtitleQuery sq{};
    sq.title = query.title;
    sq.year = query.year;
    sq.externalId = query.externalId;
    sq.languages = {query.options.language};
    return searchByQuery(sq, outSubs);
}

ScraperError YifySubtitlesScraper::searchByQuery(const SubtitleQuery& query,
                                                 std::vector<SubtitleResult>& outSubs) {
    outSubs.clear();
    if (query.seasonNumber > 0U) {
        return ScraperError::NotFound;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultYifyBase} : config_.baseUrl};
    std::string moviePath{};
    if (query.externalId.has_value() &&
        query.externalId->provider == tfm::media::ExternalProvider::Imdb &&
        !query.externalId->id.empty()) {
        moviePath = "/movie-imdb/" + urlEncode(query.externalId->id);
    } else if (!query.title.empty()) {
        const std::string enc{urlEncode(query.title)};
        HttpRequest sReq{};
        sReq.url = base + "/search?q=" + enc;
        sReq.timeoutMs = config_.timeoutMs;
        std::string sBody{};
        const ScraperError sErr{
            fetchCachedGet(http_, id_.view(), sReq, "yify:s:" + enc, limiter_, cache_, sBody)};
        if (sErr != ScraperError::Ok) {
            return sErr;
        }
        const std::size_t idx{sBody.find("/movie-imdb/tt")};
        if (idx == std::string::npos) {
            return ScraperError::NotFound;
        }
        const std::size_t end{sBody.find('"', idx)};
        if (end == std::string::npos || end <= idx) {
            return ScraperError::NotFound;
        }
        moviePath = sBody.substr(idx, end - idx);
    } else {
        return ScraperError::InvalidConfig;
    }

    HttpRequest req{};
    req.url = base + moviePath;
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "yify:m:" + moviePath, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    const std::string_view html{
        body.data(), (body.size() > kMaxHtmlBytes) ? kMaxHtmlBytes : body.size()};
    std::size_t pos{0U};
    std::size_t scanned{0U};
    while ((pos < html.size()) && (scanned < kMaxRows)) {
        const std::size_t trStart{html.find("<tr data-id=\"", pos)};
        if (trStart == std::string_view::npos) {
            break;
        }
        const std::size_t trEnd{html.find("</tr>", trStart)};
        if (trEnd == std::string_view::npos) {
            break;
        }
        const std::string_view row{html.substr(trStart, trEnd - trStart)};
        pos = trEnd + 5U;
        ++scanned;

        const std::string langName{extractFirstSpanText(row, "sub-lang")};
        const std::string_view iso{mapLanguageNameToIso(langName)};
        if (iso.empty() || !langAllowed(iso, query.languages)) {
            continue;
        }

        const bool isHi{row.find("hi-subtitle") != std::string_view::npos};
        if (!matchesHiPolicy(isHi, query.hiPolicy)) {
            continue;
        }

        const std::size_t hrefPos{row.find("href=\"/subtitles/")};
        if (hrefPos == std::string_view::npos) {
            continue;
        }
        const std::size_t uStart{hrefPos + 6U};
        const std::size_t uEnd{row.find('"', uStart)};
        if (uEnd == std::string_view::npos) {
            continue;
        }
        const std::string_view relHref{row.substr(uStart, uEnd - uStart)};
        const std::string slug{relHref.substr(11U)};
        const std::string dlUrl{base + "/subtitle/" + slug + ".zip"};
        if (!ArtworkDownloader::isSafeHttpUrl(dlUrl)) {
            continue;
        }

        const std::size_t aGt{row.find('>', uEnd)};
        const std::size_t aClose{(aGt != std::string_view::npos) ? row.find("</a>", aGt)
                                                                 : std::string_view::npos};
        std::string releaseName{slug};
        if (aGt != std::string_view::npos && aClose != std::string_view::npos) {
            const std::string parsed{stripTagsAndTrim(row.substr(aGt + 1U, aClose - (aGt + 1U)))};
            if (!parsed.empty()) {
                releaseName = parsed;
            }
        }

        SubtitleResult sub{};
        sub.downloadUrl = dlUrl;
        sub.releaseName = std::move(releaseName);
        sub.hearingImpaired = isHi;
        sub.providerId = id_;
        if (const auto lc{LanguageCode::create(iso)}; lc.has_value()) {
            sub.language = *lc;
        }
        outSubs.push_back(std::move(sub));
    }

    return outSubs.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

ScraperError YifySubtitlesScraper::downloadSubtitle(const SubtitleResult& candidate,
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
        http_, id_.view(), req, "yify:dl:" + candidate.downloadUrl, limiter_, nullptr, raw)};
    if (err != ScraperError::Ok) {
        return err;
    }
    if (!SubtitleDownloader::extractSubtitlePayload(raw, outPayload)) {
        return ScraperError::ParseError;
    }
    return ScraperError::Ok;
}

} // namespace tfm::scraper
