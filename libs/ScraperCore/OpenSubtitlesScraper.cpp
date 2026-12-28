/// @file OpenSubtitlesScraper.cpp
/// @brief Implementation of OpenSubtitles REST API v1 subtitle scraper.
#include "OpenSubtitlesScraper.h"

#include <cstddef>
#include <cstdint>

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "IHttpClient.h"
#include "JsonLite.h"
#include "MediaValueObjects.h"
#include "RateLimiter.h"
#include "ResponseCache.h"
#include "ScraperConfigSchema.h"
#include "ScraperTypes.h"
#include "ScraperUtils.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

namespace {

[[nodiscard]] std::string_view hiParamValue(HearingImpairedPolicy policy) noexcept {
    switch (policy) {
        case HearingImpairedPolicy::Include:
            return "include";
        case HearingImpairedPolicy::Exclude:
            return "exclude";
        case HearingImpairedPolicy::Only:
            return "only";
    }
    return "include";
}

[[nodiscard]] std::string joinLanguagesCsv(const std::vector<LanguageCode>& langs) {
    std::string out{};
    for (const LanguageCode& lang : langs) {
        if (!out.empty()) {
            out.push_back(',');
        }
        out.append(lang.view());
    }
    if (out.empty()) {
        out = "en";
    }
    return out;
}

[[nodiscard]] bool isValidHttpUrl(std::string_view url) noexcept {
    if (url.size() < 9U) {
        return false;
    }
    const bool https{url.substr(0U, 8U) == "https://"};
    const bool http{url.substr(0U, 7U) == "http://"};
    if (!https && !http) {
        return false;
    }
    for (const char ch : url) {
        const unsigned char u{static_cast<unsigned char>(ch)};
        if (u < 0x21U || u == 0x7FU) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool isValidHex16(std::string_view hash) noexcept {
    if (hash.size() != 16U) {
        return false;
    }
    for (const char ch : hash) {
        const bool ok{(ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') ||
                      (ch >= 'A' && ch <= 'F')};
        if (!ok) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool hasNulByte(std::string_view text) noexcept {
    return text.find('\0') != std::string_view::npos;
}

[[nodiscard]] bool getBoolField(const tfm::file::JsonValue& obj, std::string_view key) noexcept {
    const tfm::file::JsonValue* const v{obj.find(key)};
    return (v != nullptr && v->isBool()) ? v->boolVal : false;
}

[[nodiscard]] std::string extractExtension(std::string_view fileName) {
    const std::size_t dot{fileName.find_last_of('.')};
    if (dot == std::string_view::npos || (dot + 1U) >= fileName.size()) {
        return "srt";
    }
    std::string ext{};
    for (std::size_t i{dot + 1U}; i < fileName.size() && ext.size() < 8U; ++i) {
        const char ch{tfm::file::toLowerAscii(fileName[i])};
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) {
            ext.push_back(ch);
        }
    }
    return ext.empty() ? std::string{"srt"} : ext;
}

} // namespace

OpenSubtitlesScraper::OpenSubtitlesScraper(IHttpClient& http,
                                           RateLimiter* limiter,
                                           ResponseCache* cache)
    : http_{http},
      limiter_{limiter},
      cache_{cache},
      id_{*ScraperId::create("opensubtitles")} {}

ScraperCaps OpenSubtitlesScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.subtitles = true;
    return caps;
}

std::vector<ScraperOptionDef> OpenSubtitlesScraper::configSchema() const {
    return {
        {"username", "Username", "OpenSubtitles.com username (not email).",
         ScraperOptionType::Text, ScraperOptionValue::makeText(""), {}, 0, 0, true},
        {"password", "Password", "OpenSubtitles.com account password.",
         ScraperOptionType::Secret, ScraperOptionValue::makeSecret(""), {}, 0, 0, true},
        {"trustedSources", "Trusted Sources Only", "Only return subtitles from trusted uploaders.",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(false), {}, 0, 0, true},
        {"aiTranslated", "Include AI Translated", "Include AI-translated subtitles.",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(false), {}, 0, 0, true},
        {"machineTranslated", "Include Machine Translated", "Include machine-translated subtitles.",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(false), {}, 0, 0, true},
        {"subtitleFormat", "Subtitle Format", "Preferred subtitle file format.",
         ScraperOptionType::Select, ScraperOptionValue::makeSelect("srt"),
         {"srt", "sub"}, 0, 0, true}
    };
}

void OpenSubtitlesScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

std::string OpenSubtitlesScraper::activeBaseUrl() const {
    if (!config_.baseUrl.empty()) {
        std::string b{config_.baseUrl};
        while (!b.empty() && b.back() == '/') {
            b.pop_back();
        }
        return b;
    }
    return std::string{kDefaultBaseUrl};
}

HttpRequest OpenSubtitlesScraper::makeRequest(std::string url, bool isJsonPost) const {
    HttpRequest req{};
    req.url = std::move(url);
    req.timeoutMs = config_.timeoutMs;
    req.maxBodyBytes = kMaxSubtitleBytes;
    req.headers.emplace_back("Api-Key", std::string{config_.apiKey.raw()});
    req.headers.emplace_back("User-Agent", "tinyFileManager v0.1");
    req.headers.emplace_back("Accept", "application/json");
    if (isJsonPost) {
        req.headers.emplace_back("Content-Type", "application/json");
    }
    return req;
}

ScraperError OpenSubtitlesScraper::searchSubtitles(const ScraperQuery& query,
                                                   std::vector<SubtitleResult>& outSubs) {
    SubtitleQuery subQuery{};
    subQuery.title = query.title;
    subQuery.year = query.year;
    subQuery.externalId = query.externalId;
    subQuery.languages = {query.options.language};
    subQuery.searchMode = SubtitleSearchMode::NameOnly;
    return searchByQuery(subQuery, outSubs);
}

ScraperError OpenSubtitlesScraper::executeSearch(std::string_view queryParams,
                                                 std::string_view cacheKey,
                                                 std::vector<SubtitleResult>& outSubs) {
    outSubs.clear();
    const std::string url{activeBaseUrl() + "/subtitles?" + std::string{queryParams}};
    const HttpRequest req{makeRequest(url, false)};

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, cacheKey, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    const tfm::file::JsonValue* const dataArr{root.find("data")};
    if (dataArr == nullptr || !dataArr->isArray()) {
        return ScraperError::ParseError;
    }

    for (const tfm::file::JsonValue& item : dataArr->arrayVal) {
        if (!item.isObject()) {
            continue;
        }
        const tfm::file::JsonValue* const attrs{item.find("attributes")};
        if (attrs == nullptr || !attrs->isObject()) {
            continue;
        }

        const tfm::file::JsonValue* const filesArr{attrs->find("files")};
        if (filesArr == nullptr || !filesArr->isArray() || filesArr->arrayVal.empty()) {
            continue;
        }
        const tfm::file::JsonValue& firstFile{filesArr->arrayVal[0U]};
        if (!firstFile.isObject()) {
            continue;
        }
        const std::int64_t rawFileId{firstFile.getInt64("file_id", 0)};
        if (rawFileId <= 0) {
            continue;
        }

        SubtitleResult sub{};
        sub.fileId = static_cast<std::uint64_t>(rawFileId);
        sub.fileName = std::string{firstFile.getString("file_name")};
        sub.releaseName = std::string{attrs->getString("release")};
        if (sub.releaseName.empty()) {
            sub.releaseName = sub.fileName;
        }
        sub.format = extractExtension(sub.fileName);

        const std::string_view langStr{attrs->getString("language")};
        const auto parsedLang{LanguageCode::create(langStr)};
        sub.language = parsedLang.has_value() ? *parsedLang : LanguageCode::english();

        const std::int64_t dlCount{attrs->getInt64("download_count", 0)};
        sub.downloadCount = (dlCount > 0) ? static_cast<std::uint32_t>(dlCount) : 0U;
        sub.fps = static_cast<float>(attrs->getNumber("fps", 0.0));
        sub.rating = static_cast<float>(attrs->getNumber("ratings", 0.0));
        sub.hashMatched = getBoolField(*attrs, "moviehash_match");
        sub.hearingImpaired = getBoolField(*attrs, "hearing_impaired");
        sub.aiTranslated = getBoolField(*attrs, "ai_translated");
        sub.trustedUploader = getBoolField(*attrs, "from_trusted");
        sub.providerId = id_;

        outSubs.push_back(std::move(sub));
    }

    return outSubs.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

ScraperError OpenSubtitlesScraper::searchByQuery(const SubtitleQuery& query,
                                                 std::vector<SubtitleResult>& outSubs) {
    outSubs.clear();
    if (config_.apiKey.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string langsCsv{joinLanguagesCsv(query.languages)};
    const std::string_view hiParam{hiParamValue(query.hiPolicy)};

    // Step 1: VLsub hash-first lookup when hash is provided and mode allows hash search.
    const bool tryHash{(query.searchMode != SubtitleSearchMode::NameOnly) &&
                       isValidHex16(query.movieHash)};
    if (tryHash) {
        std::string lowerHash{};
        lowerHash.reserve(16U);
        for (const char ch : query.movieHash) {
            lowerHash.push_back(tfm::file::toLowerAscii(ch));
        }
        const std::string params{"moviehash=" + lowerHash + "&languages=" + urlEncode(langsCsv) +
                                 "&hearing_impaired=" + std::string{hiParam}};
        const std::string cacheKey{"osub:hash:" + params};
        const ScraperError hashErr{executeSearch(params, cacheKey, outSubs)};
        if (hashErr == ScraperError::Ok) {
            return ScraperError::Ok;
        }
        if (query.searchMode == SubtitleSearchMode::HashOnly ||
            (hashErr != ScraperError::NotFound)) {
            return hashErr;
        }
    } else if (query.searchMode == SubtitleSearchMode::HashOnly) {
        return ScraperError::InvalidConfig;
    }

    // Step 2: Name / ExternalId / Season+Episode lookup.
    std::string params{};
    const auto appendParam = [&params](std::string_view k, std::string_view v) {
        if (!params.empty()) {
            params.push_back('&');
        }
        params.append(k);
        params.push_back('=');
        params.append(v);
    };

    bool hasSelector{false};
    if (query.externalId.has_value() && !query.externalId->id.empty()) {
        if (query.externalId->provider == tfm::media::ExternalProvider::Imdb) {
            appendParam("imdb_id", urlEncode(query.externalId->id));
            hasSelector = true;
        } else if (query.externalId->provider == tfm::media::ExternalProvider::Tmdb) {
            appendParam("tmdb_id", urlEncode(query.externalId->id));
            hasSelector = true;
        }
    }
    if (!query.title.empty()) {
        appendParam("query", urlEncode(query.title));
        hasSelector = true;
    }
    if (!hasSelector) {
        return ScraperError::InvalidConfig;
    }
    if (query.year.has_value()) {
        appendParam("year", std::to_string(query.year->value()));
    }
    if (query.seasonNumber > 0U) {
        appendParam("season_number", std::to_string(query.seasonNumber));
    }
    if (query.episodeNumber > 0U) {
        appendParam("episode_number", std::to_string(query.episodeNumber));
    }
    appendParam("languages", urlEncode(langsCsv));
    appendParam("hearing_impaired", hiParam);
    if (config_.getBool("trustedSources", false)) {
        appendParam("trusted_sources", "only");
    }
    if (config_.getBool("aiTranslated", false)) {
        appendParam("ai_translated", "include");
    }
    if (config_.getBool("machineTranslated", false)) {
        appendParam("machine_translated", "include");
    }

    return executeSearch(params, "osub:name:" + params, outSubs);
}

ScraperError OpenSubtitlesScraper::downloadSubtitle(const SubtitleResult& candidate,
                                                    std::string& outPayload,
                                                    SubtitleQuotaInfo* outQuota) {
    outPayload.clear();
    if (config_.apiKey.empty()) {
        return ScraperError::InvalidConfig;
    }

    std::string link{candidate.downloadUrl};
    if (link.empty()) {
        if (candidate.fileId == 0U) {
            return ScraperError::InvalidConfig;
        }
        if (limiter_ != nullptr && !limiter_->tryAcquire(id_.view())) {
            return ScraperError::RateLimited;
        }

        const HttpRequest postReq{makeRequest(activeBaseUrl() + "/download", true)};
        const std::string jsonBody{"{\"file_id\":" + std::to_string(candidate.fileId) + "}"};
        HttpResponse postResp{};
        const bool ok{http_.post(postReq, jsonBody, postResp)};
        const ScraperError postErr{mapHttpStatus(ok, postResp.statusCode)};
        if (postErr != ScraperError::Ok) {
            return postErr;
        }

        tfm::file::JsonValue parsed{};
        if (tfm::file::JsonLite::parse(postResp.body, parsed) != tfm::file::JsonError::Ok || !parsed.isObject()) {
            return ScraperError::ParseError;
        }
        link = std::string{parsed.getString("link")};
        if (outQuota != nullptr) {
            const std::int64_t rem{parsed.getInt64("remaining", 0)};
            outQuota->remaining = (rem > 0) ? static_cast<std::uint32_t>(rem) : 0U;
            outQuota->resetTimeUtc = std::string{parsed.getString("reset_time_utc")};
        }
    }

    if (!isValidHttpUrl(link)) {
        return ScraperError::ParseError;
    }

    HttpRequest dlReq{};
    dlReq.url = std::move(link);
    dlReq.timeoutMs = config_.timeoutMs;
    dlReq.maxBodyBytes = kMaxSubtitleBytes;
    dlReq.headers.emplace_back("User-Agent", "tinyFileManager v0.1");

    HttpResponse dlResp{};
    const bool dlOk{http_.get(dlReq, dlResp)};
    const ScraperError dlErr{mapHttpStatus(dlOk, dlResp.statusCode)};
    if (dlErr != ScraperError::Ok) {
        return dlErr;
    }
    if (dlResp.body.empty() || dlResp.body.size() > kMaxSubtitleBytes ||
        hasNulByte(dlResp.body)) {
        return ScraperError::ParseError;
    }

    outPayload = std::move(dlResp.body);
    return ScraperError::Ok;
}

} // namespace tfm::scraper
