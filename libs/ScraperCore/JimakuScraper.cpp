/// @file JimakuScraper.cpp
/// @brief Implementation of Jimaku official REST JSON anime subtitle scraper.
#include "JimakuScraper.h"

#include <cstddef>
#include <cstdint>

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

constexpr std::string_view kDefaultJimakuBase{"https://jimaku.cc/api"};

std::string extractExt(std::string_view name) {
    const std::size_t dot{name.rfind('.')};
    if (dot == std::string_view::npos || dot + 1U >= name.size()) {
        return std::string{};
    }
    std::string ext{};
    for (char ch : name.substr(dot + 1U)) {
        ext.push_back(tfm::file::toLowerAscii(ch));
    }
    return ext;
}

bool isSubtitleExt(std::string_view ext) noexcept {
    return (ext == "srt") || (ext == "ass") || (ext == "vtt") || (ext == "sub");
}

} // namespace

JimakuScraper::JimakuScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("jimaku")} {}

ScraperCaps JimakuScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.subtitles = true;
    return caps;
}

void JimakuScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError JimakuScraper::searchSubtitles(const ScraperQuery& query,
                                            std::vector<SubtitleResult>& outSubs) {
    SubtitleQuery sq{};
    sq.title = query.title;
    sq.externalId = query.externalId;
    sq.languages = {query.options.language};
    return searchByQuery(sq, outSubs);
}

ScraperError JimakuScraper::searchByQuery(const SubtitleQuery& query,
                                          std::vector<SubtitleResult>& outSubs) {
    outSubs.clear();
    if (config_.apiKey.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{
        config_.baseUrl.empty() ? std::string{kDefaultJimakuBase} : config_.baseUrl};
    std::string params{};
    if (query.externalId.has_value() && !query.externalId->id.empty()) {
        if (query.externalId->provider == tfm::media::ExternalProvider::AniList) {
            params = "anilist_id=" + urlEncode(query.externalId->id);
        } else if (query.externalId->provider == tfm::media::ExternalProvider::Mal) {
            params = "mal_id=" + urlEncode(query.externalId->id);
        } else if (query.externalId->provider == tfm::media::ExternalProvider::AniDb) {
            params = "anidb_id=" + urlEncode(query.externalId->id);
        }
    }
    if (params.empty()) {
        if (query.title.empty()) {
            return ScraperError::InvalidConfig;
        }
        params = "query=" + urlEncode(query.title);
    }

    HttpRequest sReq{};
    sReq.url = base + "/entries/search?" + params;
    sReq.timeoutMs = config_.timeoutMs;
    sReq.headers.emplace_back("Authorization", std::string{config_.apiKey.raw()});

    std::string sBody{};
    const ScraperError sErr{
        fetchCachedGet(http_, id_.view(), sReq, "jimaku:s:" + params, limiter_, cache_, sBody)};
    if (sErr != ScraperError::Ok) {
        return sErr;
    }

    tfm::file::JsonValue sRoot{};
    if (tfm::file::JsonLite::parse(sBody, sRoot) != tfm::file::JsonError::Ok || !sRoot.isArray() || sRoot.arrayVal.empty()) {
        return sRoot.isArray() ? ScraperError::NotFound : ScraperError::ParseError;
    }

    const std::int64_t entryId{sRoot.arrayVal[0U].getInt64("id", 0)};
    if (entryId <= 0) {
        return ScraperError::NotFound;
    }

    std::string fPath{"/entries/" + std::to_string(entryId) + "/files"};
    if (query.episodeNumber > 0U) {
        fPath.append("?episode=" + std::to_string(query.episodeNumber));
    }

    HttpRequest fReq{};
    fReq.url = base + fPath;
    fReq.timeoutMs = config_.timeoutMs;
    fReq.headers.emplace_back("Authorization", std::string{config_.apiKey.raw()});

    std::string fBody{};
    const ScraperError fErr{
        fetchCachedGet(http_, id_.view(), fReq, "jimaku:f:" + fPath, limiter_, cache_, fBody)};
    if (fErr != ScraperError::Ok) {
        return fErr;
    }

    tfm::file::JsonValue fRoot{};
    if (tfm::file::JsonLite::parse(fBody, fRoot) != tfm::file::JsonError::Ok || !fRoot.isArray()) {
        return ScraperError::ParseError;
    }

    for (const tfm::file::JsonValue& item : fRoot.arrayVal) {
        if (!item.isObject()) {
            continue;
        }
        const std::string_view url{item.getString("url")};
        const std::string_view name{item.getString("name")};
        const std::string ext{extractExt(name)};
        if (!ArtworkDownloader::isSafeHttpUrl(url) || !isSubtitleExt(ext)) {
            continue;
        }

        SubtitleResult sub{};
        sub.downloadUrl = std::string{url};
        sub.releaseName = std::string{name};
        sub.fileName = std::string{name};
        sub.format = ext;
        sub.providerId = id_;
        if (!query.languages.empty()) {
            sub.language = query.languages[0U];
        } else if (const auto ja{LanguageCode::create("ja")}; ja.has_value()) {
            sub.language = *ja;
        }
        outSubs.push_back(std::move(sub));
    }

    return outSubs.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

ScraperError JimakuScraper::downloadSubtitle(const SubtitleResult& candidate,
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
        http_, id_.view(), req, "jimaku:dl:" + candidate.downloadUrl, limiter_, nullptr, raw)};
    if (err != ScraperError::Ok) {
        return err;
    }
    if (!SubtitleDownloader::extractSubtitlePayload(raw, outPayload)) {
        return ScraperError::ParseError;
    }
    return ScraperError::Ok;
}

} // namespace tfm::scraper
