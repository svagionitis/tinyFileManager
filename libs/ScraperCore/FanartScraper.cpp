/// @file FanartScraper.cpp
/// @brief Implementation of Fanart.tv v3 artwork scraper.
#include "FanartScraper.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"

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

constexpr std::string_view kDefaultFanartBase{"https://webservice.fanart.tv/v3"};

void collectUrls(const tfm::file::JsonValue& root,
                 std::string_view key,
                 tfm::media::ArtworkKind kind,
                 std::vector<tfm::media::ArtworkRef>& out) {
    const tfm::file::JsonValue* const arr{root.find(key)};
    if (arr == nullptr || !arr->isArray()) {
        return;
    }
    for (const tfm::file::JsonValue& item : arr->arrayVal) {
        const std::string_view url{item.getString("url")};
        if (!url.empty()) {
            out.push_back({std::string{url}, kind});
        }
    }
}

std::uint32_t parseLikes(const tfm::file::JsonValue& item) noexcept {
    const std::string_view s{item.getString("likes")};
    if (!s.empty()) {
        std::uint64_t acc{0U};
        for (char ch : s) {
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
    const std::int64_t n{item.getInt64("likes", 0)};
    return (n > 0) ? static_cast<std::uint32_t>(n) : 0U;
}

std::string toPreviewUrl(std::string_view url) {
    const std::size_t pos{url.find("/fanart/")};
    if (pos == std::string_view::npos) {
        return std::string{url};
    }
    std::string out{url.substr(0U, pos)};
    out.append("/preview/");
    out.append(url.substr(pos + 8U));
    return out;
}

void collectCandidates(const tfm::file::JsonValue& root,
                       std::string_view key,
                       tfm::media::ArtworkKind kind,
                       const ScraperId& providerId,
                       std::vector<ArtworkCandidate>& out) {
    const tfm::file::JsonValue* const arr{root.find(key)};
    if (arr == nullptr || !arr->isArray()) {
        return;
    }
    for (const tfm::file::JsonValue& item : arr->arrayVal) {
        const std::string_view url{item.getString("url")};
        if (url.empty()) {
            continue;
        }
        ArtworkCandidate c{};
        c.url = std::string{url};
        c.previewUrl = toPreviewUrl(url);
        c.kind = kind;
        c.language = std::string{item.getString("lang")};
        c.likes = parseLikes(item);
        c.providerId = providerId;
        out.push_back(std::move(c));
    }
}

std::string_view fanartSegment(ScraperMediaKind kind) noexcept {
    switch (kind) {
        case ScraperMediaKind::TvShow:
            return "tv";
        case ScraperMediaKind::Artist:
            return "music";
        case ScraperMediaKind::Album:
            return "music/albums";
        case ScraperMediaKind::Movie:
        case ScraperMediaKind::Episode:
        case ScraperMediaKind::Song:
            return "movies";
    }
    return "movies";
}

} // namespace

FanartScraper::FanartScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("fanart")} {}

ScraperCaps FanartScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.artwork = true;
    return caps;
}

std::vector<ScraperOptionDef> FanartScraper::configSchema() const {
    return {
        {"clientKey", "Client Key", "Personal fanart.tv client key for faster access.",
         ScraperOptionType::Secret, ScraperOptionValue::makeSecret(""), {}, 0, 0, true},
        {"fetchOldClearLogo", "Legacy ClearLogo", "Include legacy non-HD clearlogo artwork.",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(false), {}, 0, 0, true}
    };
}

void FanartScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError FanartScraper::fetchArtwork(const tfm::media::ExternalId& extId,
                                         ScraperMediaKind kind,
                                         const ScrapeOptions&,
                                         std::vector<tfm::media::ArtworkRef>& outArtwork) {
    outArtwork.clear();
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultFanartBase} : config_.baseUrl};
    const std::string seg{fanartSegment(kind)};
    HttpRequest req{};
    req.url = base + "/" + seg + "/" + urlEncode(extId.id) +
              "?api_key=" + std::string{config_.apiKey.raw()};
    const std::string_view clientKey{config_.getString("clientKey")};
    if (!clientKey.empty()) {
        req.url += "&client_key=" + urlEncode(clientKey);
    }
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{fetchCachedGet(
        http_, id_.view(), req, "fanart:" + seg + ":" + extId.id, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    const bool includeOldLogo{config_.getBool("fetchOldClearLogo", false)};
    if (kind == ScraperMediaKind::TvShow) {
        collectUrls(root, "tvposter", tfm::media::ArtworkKind::Poster, outArtwork);
        collectUrls(root, "showbackground", tfm::media::ArtworkKind::Fanart, outArtwork);
        collectUrls(root, "tvbanner", tfm::media::ArtworkKind::Banner, outArtwork);
        collectUrls(root, "hdtvlogo", tfm::media::ArtworkKind::ClearLogo, outArtwork);
        if (includeOldLogo) {
            collectUrls(root, "clearlogo", tfm::media::ArtworkKind::ClearLogo, outArtwork);
        }
    } else if (kind == ScraperMediaKind::Artist) {
        collectUrls(root, "artistthumb", tfm::media::ArtworkKind::Poster, outArtwork);
        collectUrls(root, "artistbackground", tfm::media::ArtworkKind::Fanart, outArtwork);
        collectUrls(root, "musicbanner", tfm::media::ArtworkKind::Banner, outArtwork);
        collectUrls(root, "hdmusiclogo", tfm::media::ArtworkKind::ClearLogo, outArtwork);
        if (includeOldLogo) {
            collectUrls(root, "musiclogo", tfm::media::ArtworkKind::ClearLogo, outArtwork);
        }
    } else if (kind == ScraperMediaKind::Album) {
        collectUrls(root, "albumcover", tfm::media::ArtworkKind::Poster, outArtwork);
        collectUrls(root, "cdart", tfm::media::ArtworkKind::DiscArt, outArtwork);
    } else {
        collectUrls(root, "movieposter", tfm::media::ArtworkKind::Poster, outArtwork);
        collectUrls(root, "moviebackground", tfm::media::ArtworkKind::Fanart, outArtwork);
        collectUrls(root, "moviebanner", tfm::media::ArtworkKind::Banner, outArtwork);
        collectUrls(root, "hdmovielogo", tfm::media::ArtworkKind::ClearLogo, outArtwork);
        if (includeOldLogo) {
            collectUrls(root, "movielogo", tfm::media::ArtworkKind::ClearLogo, outArtwork);
        }
        collectUrls(root, "moviedisc", tfm::media::ArtworkKind::DiscArt, outArtwork);
    }
    return ScraperError::Ok;
}

ScraperError FanartScraper::fetchArtworkCandidates(const tfm::media::ExternalId& extId,
                                                   ScraperMediaKind kind,
                                                   const ScrapeOptions&,
                                                   std::vector<ArtworkCandidate>& outCandidates) {
    outCandidates.clear();
    if (config_.apiKey.empty()) {
        return ScraperError::Unauthorized;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultFanartBase} : config_.baseUrl};
    const std::string seg{fanartSegment(kind)};
    HttpRequest req{};
    req.url = base + "/" + seg + "/" + urlEncode(extId.id) +
              "?api_key=" + std::string{config_.apiKey.raw()};
    const std::string_view clientKey{config_.getString("clientKey")};
    if (!clientKey.empty()) {
        req.url += "&client_key=" + urlEncode(clientKey);
    }
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{fetchCachedGet(
        http_, id_.view(), req, "fanart:" + seg + ":" + extId.id, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }

    const bool includeOldLogo{config_.getBool("fetchOldClearLogo", false)};
    if (kind == ScraperMediaKind::TvShow) {
        collectCandidates(root, "tvposter", tfm::media::ArtworkKind::Poster, id_, outCandidates);
        collectCandidates(root, "showbackground", tfm::media::ArtworkKind::Fanart, id_, outCandidates);
        collectCandidates(root, "tvbanner", tfm::media::ArtworkKind::Banner, id_, outCandidates);
        collectCandidates(root, "hdtvlogo", tfm::media::ArtworkKind::ClearLogo, id_, outCandidates);
        if (includeOldLogo) {
            collectCandidates(root, "clearlogo", tfm::media::ArtworkKind::ClearLogo, id_, outCandidates);
        }
        collectCandidates(root, "hdclearart", tfm::media::ArtworkKind::ClearArt, id_, outCandidates);
        collectCandidates(root, "clearart", tfm::media::ArtworkKind::ClearArt, id_, outCandidates);
        collectCandidates(root, "characterart", tfm::media::ArtworkKind::CharacterArt, id_, outCandidates);
        collectCandidates(root, "tvthumb", tfm::media::ArtworkKind::Thumb, id_, outCandidates);
        collectCandidates(root, "seasonposter", tfm::media::ArtworkKind::SeasonPoster, id_, outCandidates);
        collectCandidates(root, "seasonbanner", tfm::media::ArtworkKind::SeasonBanner, id_, outCandidates);
        collectCandidates(root, "seasonthumb", tfm::media::ArtworkKind::SeasonThumb, id_, outCandidates);
    } else if (kind == ScraperMediaKind::Artist) {
        collectCandidates(root, "artistthumb", tfm::media::ArtworkKind::Poster, id_, outCandidates);
        collectCandidates(root, "artistbackground", tfm::media::ArtworkKind::Fanart, id_, outCandidates);
        collectCandidates(root, "musicbanner", tfm::media::ArtworkKind::Banner, id_, outCandidates);
        collectCandidates(root, "hdmusiclogo", tfm::media::ArtworkKind::ClearLogo, id_, outCandidates);
        if (includeOldLogo) {
            collectCandidates(root, "musiclogo", tfm::media::ArtworkKind::ClearLogo, id_, outCandidates);
        }
    } else if (kind == ScraperMediaKind::Album) {
        // Fanart.tv /music/albums/{mbid} nests albumcover/cdart under "albums": {"<mbid>": {...}}.
        if (const tfm::file::JsonValue* const albums{root.find("albums")}; albums != nullptr && albums->isObject()) {
            for (const auto& kv : albums->objectVal) {
                collectCandidates(kv.second, "albumcover", tfm::media::ArtworkKind::Poster, id_, outCandidates);
                collectCandidates(kv.second, "cdart", tfm::media::ArtworkKind::DiscArt, id_, outCandidates);
            }
        } else {
            collectCandidates(root, "albumcover", tfm::media::ArtworkKind::Poster, id_, outCandidates);
            collectCandidates(root, "cdart", tfm::media::ArtworkKind::DiscArt, id_, outCandidates);
        }
    } else {
        collectCandidates(root, "movieposter", tfm::media::ArtworkKind::Poster, id_, outCandidates);
        collectCandidates(root, "moviebackground", tfm::media::ArtworkKind::Fanart, id_, outCandidates);
        collectCandidates(root, "moviebanner", tfm::media::ArtworkKind::Banner, id_, outCandidates);
        collectCandidates(root, "hdmovielogo", tfm::media::ArtworkKind::ClearLogo, id_, outCandidates);
        if (includeOldLogo) {
            collectCandidates(root, "movielogo", tfm::media::ArtworkKind::ClearLogo, id_, outCandidates);
        }
        collectCandidates(root, "moviedisc", tfm::media::ArtworkKind::DiscArt, id_, outCandidates);
        collectCandidates(root, "hdmovieclearart", tfm::media::ArtworkKind::ClearArt, id_, outCandidates);
        collectCandidates(root, "movieart", tfm::media::ArtworkKind::ClearArt, id_, outCandidates);
        collectCandidates(root, "moviethumb", tfm::media::ArtworkKind::Thumb, id_, outCandidates);
    }
    return ScraperError::Ok;
}

} // namespace tfm::scraper
