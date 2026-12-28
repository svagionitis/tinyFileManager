/// @file AniDbScraper.cpp
/// @brief Implementation of AniDB XML HTTP API scraper for anime movies and series.
#include "AniDbScraper.h"

#include <cstdint>

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "IHttpClient.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "ScraperConfigSchema.h"
#include "ScraperTypes.h"
#include "ScraperUtils.h"
#include "ScraperValueObjects.h"
#include "XmlLite.h"

namespace tfm::scraper {

namespace {

constexpr std::string_view kDefaultAniDbBase{"http://api.anidb.net:9001"};
constexpr std::string_view kAniDbImgBase{"https://cdn.anidb.net/images/main/"};

std::string_view trimWs(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.remove_prefix(1U);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.remove_suffix(1U);
    }
    return s;
}

std::uint32_t parseU32Text(std::string_view raw) noexcept {
    const std::string_view s{trimWs(raw)};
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

std::optional<float> parseFloatText(std::string_view raw) noexcept {
    const std::string_view s{trimWs(raw)};
    if (s.empty() || s.size() > 16U) {
        return std::nullopt;
    }
    try {
        std::size_t idx{0U};
        const std::string copy{s};
        const float v{std::stof(copy, &idx)};
        if (idx != copy.size()) {
            return std::nullopt;
        }
        return v;
    } catch (...) {
        return std::nullopt;
    }
}

struct AniDbParsed final {
    std::string title{};
    std::string originalTitle{};
    std::string plot{};
    std::string posterUrl{};
    std::optional<tfm::media::ReleaseYear> year{};
    std::optional<tfm::media::RatingEntry> rating{};
    std::vector<std::string> genres{};
};

ScraperError parseAnimeXml(std::string_view body,
                           AniDbParsed& out,
                           std::int64_t maxTags,
                           std::int64_t minWeight) {
    tfm::media::XmlNode root{};
    if (tfm::media::XmlLite::parse(body, root) != tfm::media::XmlError::Ok) {
        return ScraperError::ParseError;
    }
    if (root.tag == "error") {
        const std::string_view code{root.attr("code")};
        if (code == "500") {
            return ScraperError::RateLimited;
        }
        return ScraperError::NotFound;
    }
    if (root.tag != "anime") {
        return ScraperError::ParseError;
    }

    if (const tfm::media::XmlNode* const titles{root.findChild("titles")}; titles != nullptr) {
        for (const tfm::media::XmlNode& t : titles->children) {
            if (t.tag != "title") {
                continue;
            }
            const std::string_view txt{trimWs(t.text)};
            if (txt.empty()) {
                continue;
            }
            const std::string_view type{t.attr("type")};
            const std::string_view lang{t.attr("xml:lang")};
            if (type == "main") {
                out.originalTitle = std::string{txt};
                if (out.title.empty()) {
                    out.title = std::string{txt};
                }
            } else if ((type == "official") && tfm::file::equalsIgnoreCase(lang, "en")) {
                out.title = std::string{txt};
            }
        }
    }

    if (const tfm::media::XmlNode* const sd{root.findChild("startdate")}; sd != nullptr) {
        out.year = parseYearPrefix(trimWs(sd->text));
    }
    if (const tfm::media::XmlNode* const desc{root.findChild("description")}; desc != nullptr) {
        out.plot = std::string{trimWs(desc->text)};
    }
    if (const tfm::media::XmlNode* const pic{root.findChild("picture")}; pic != nullptr) {
        const std::string_view pv{trimWs(pic->text)};
        if (!pv.empty()) {
            out.posterUrl = std::string{kAniDbImgBase} + std::string{pv};
        }
    }
    if (const tfm::media::XmlNode* const ratings{root.findChild("ratings")}; ratings != nullptr) {
        const tfm::media::XmlNode* const perm{ratings->findChild("permanent")};
        if (perm != nullptr) {
            const auto v{parseFloatText(perm->text)};
            if (v.has_value()) {
                const auto score{tfm::media::RatingScore::create(*v)};
                if (score.has_value()) {
                    tfm::media::RatingEntry re{};
                    re.source = "anidb";
                    re.score = score;
                    re.votes = parseU32Text(perm->attr("count"));
                    re.isDefault = true;
                    out.rating = std::move(re);
                }
            }
        }
    }
    if (const tfm::media::XmlNode* const tags{root.findChild("tags")}; tags != nullptr) {
        const std::size_t cap{(maxTags >= 0) ? static_cast<std::size_t>(maxTags) : 0U};
        for (const tfm::media::XmlNode& tag : tags->children) {
            if (tag.tag != "tag") {
                continue;
            }
            if ((cap > 0U) && (out.genres.size() >= cap)) {
                break;
            }
            if (maxTags == 0) {
                break;
            }
            if (minWeight > 0) {
                const std::string_view weightAttr{tag.attr("weight")};
                if (!weightAttr.empty() &&
                    (static_cast<std::int64_t>(parseU32Text(weightAttr)) < minWeight)) {
                    continue;
                }
            }
            if (const tfm::media::XmlNode* const nm{tag.findChild("name")}; nm != nullptr) {
                const std::string_view nv{trimWs(nm->text)};
                if (!nv.empty()) {
                    out.genres.emplace_back(nv);
                }
            }
        }
    }
    return out.title.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

} // namespace

AniDbScraper::AniDbScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("anidb")} {}

ScraperCaps AniDbScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.metadata = true;
    return caps;
}

std::vector<ScraperOptionDef> AniDbScraper::configSchema() const {
    return {
        {"numberOfTags", "Number of Tags", "Maximum number of AniDB tags to keep.",
         ScraperOptionType::Int, ScraperOptionValue::makeInt(15), {}, 0, 100, true},
        {"minimumTagsWeight", "Minimum Tag Weight", "Ignore tags below this AniDB weight threshold.",
         ScraperOptionType::Int, ScraperOptionValue::makeInt(200), {}, 0, 1000, true},
        {"characterImage", "Character Images", "Fetch character thumbnail URLs for anime series.",
         ScraperOptionType::Bool, ScraperOptionValue::makeBool(false), {}, 0, 0, true}
    };
}

void AniDbScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError AniDbScraper::search(const ScraperQuery& query,
                                  std::vector<SearchResult>& outResults) {
    outResults.clear();
    if (config_.apiKey.empty()) {
        return ScraperError::InvalidConfig;
    }
    if (query.title.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultAniDbBase} : config_.baseUrl};
    const std::string enc{urlEncode(query.title)};
    HttpRequest req{};
    req.url = base + "/search?q=" + enc;
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "anidb:s:" + enc, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::media::XmlNode root{};
    if (tfm::media::XmlLite::parse(body, root) != tfm::media::XmlError::Ok) {
        return ScraperError::ParseError;
    }

    for (const tfm::media::XmlNode& node : root.children) {
        if (node.tag != "anime") {
            continue;
        }
        const std::string_view aid{node.attr("aid")};
        const tfm::media::XmlNode* const tNode{node.findChild("title")};
        if (aid.empty() || tNode == nullptr) {
            continue;
        }
        SearchResult sr{};
        sr.title = std::string{trimWs(tNode->text)};
        if (const tfm::media::XmlNode* const yNode{node.findChild("year")}; yNode != nullptr) {
            sr.year = parseYearPrefix(trimWs(yNode->text));
        }
        sr.externalId = {std::string{aid}, tfm::media::ExternalProvider::AniDb, true};
        sr.score = computeMatchScore(query.title, query.year, sr.title, sr.year);
        sr.providerId = id_;
        outResults.push_back(std::move(sr));
    }
    return outResults.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

ScraperError AniDbScraper::fetchMovie(const tfm::media::ExternalId& extId,
                                      const ScrapeOptions& opts,
                                      tfm::media::Movie& outMovie) {
    const LanguageCode lang{opts.language};
    (void)lang;
    if (config_.apiKey.empty() || extId.id.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultAniDbBase} : config_.baseUrl};
    const std::string encId{urlEncode(extId.id)};
    HttpRequest req{};
    req.url = base + "/httpapi?request=anime&client=" + urlEncode(config_.apiKey.raw()) +
              "&clientver=1&protover=1&aid=" + encId;
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "anidb:a:" + encId, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    AniDbParsed parsed{};
    const std::int64_t maxTags{config_.getInt("numberOfTags", 15)};
    const std::int64_t minWeight{config_.getInt("minimumTagsWeight", 0)};
    const ScraperError pErr{parseAnimeXml(body, parsed, maxTags, minWeight)};
    if (pErr != ScraperError::Ok) {
        return pErr;
    }

    outMovie = tfm::media::Movie{};
    outMovie.title = std::move(parsed.title);
    outMovie.originalTitle = std::move(parsed.originalTitle);
    outMovie.plot = std::move(parsed.plot);
    outMovie.year = parsed.year;
    outMovie.genres = std::move(parsed.genres);
    outMovie.externalIds.push_back({extId.id, tfm::media::ExternalProvider::AniDb, true});
    if (parsed.rating.has_value()) {
        outMovie.ratings.push_back(std::move(*parsed.rating));
    }
    if (!parsed.posterUrl.empty()) {
        outMovie.artwork.push_back({std::move(parsed.posterUrl), tfm::media::ArtworkKind::Poster});
    }
    return ScraperError::Ok;
}

ScraperError AniDbScraper::fetchTvShow(const tfm::media::ExternalId& extId,
                                       const ScrapeOptions& opts,
                                       tfm::media::TvShow& outShow) {
    const LanguageCode lang{opts.language};
    (void)lang;
    if (config_.apiKey.empty() || extId.id.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultAniDbBase} : config_.baseUrl};
    const std::string encId{urlEncode(extId.id)};
    HttpRequest req{};
    req.url = base + "/httpapi?request=anime&client=" + urlEncode(config_.apiKey.raw()) +
              "&clientver=1&protover=1&aid=" + encId;
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "anidb:a:" + encId, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    AniDbParsed parsed{};
    const std::int64_t maxTags{config_.getInt("numberOfTags", 15)};
    const std::int64_t minWeight{config_.getInt("minimumTagsWeight", 0)};
    const ScraperError pErr{parseAnimeXml(body, parsed, maxTags, minWeight)};
    if (pErr != ScraperError::Ok) {
        return pErr;
    }

    outShow = tfm::media::TvShow{};
    outShow.title = std::move(parsed.title);
    outShow.originalTitle = std::move(parsed.originalTitle);
    outShow.plot = std::move(parsed.plot);
    outShow.year = parsed.year;
    outShow.genres = std::move(parsed.genres);
    outShow.externalIds.push_back({extId.id, tfm::media::ExternalProvider::AniDb, true});
    if (parsed.rating.has_value()) {
        outShow.ratings.push_back(std::move(*parsed.rating));
    }
    if (!parsed.posterUrl.empty()) {
        outShow.artwork.push_back({std::move(parsed.posterUrl), tfm::media::ArtworkKind::Poster});
    }
    return ScraperError::Ok;
}

} // namespace tfm::scraper
