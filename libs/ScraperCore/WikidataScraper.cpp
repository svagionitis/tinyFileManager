/// @file WikidataScraper.cpp
/// @brief Implementation of Wikidata Action JSON API metadata and music scraper.
#include "WikidataScraper.h"

#include <cstddef>
#include <cstdint>

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "IHttpClient.h"
#include "JsonLite.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "ScraperTypes.h"
#include "ScraperUtils.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

namespace {

constexpr std::size_t kMaxBatchQids{25U};
constexpr std::string_view kDefaultWikidataBase{"https://www.wikidata.org"};
constexpr std::string_view kUserAgent{"tinyFileManager/1.0"};

std::string wikidataBaseUrl(const ScraperConfig& cfg) {
    if (!cfg.baseUrl.empty()) {
        return cfg.baseUrl;
    }
    return std::string{kDefaultWikidataBase};
}

std::string normalizeQid(std::string_view raw) {
    constexpr std::string_view kPrefix{"wikidata:"};
    if (raw.size() > kPrefix.size() &&
        tfm::file::equalsIgnoreCase(raw.substr(0U, kPrefix.size()), kPrefix)) {
        raw.remove_prefix(kPrefix.size());
    }
    if (!WikidataScraper::isValidQid(raw)) {
        return std::string{};
    }
    std::string out{raw};
    out[0U] = 'Q';
    return out;
}

std::optional<tfm::media::ReleaseYear> findYearInText(std::string_view text) noexcept {
    if (text.size() < 4U) {
        return std::nullopt;
    }
    const std::size_t limit{text.size() - 4U};
    for (std::size_t idx{0U}; idx <= limit; ++idx) {
        if (!tfm::file::isAsciiDigit(text[idx])) {
            continue;
        }
        if (idx > 0U && tfm::file::isAsciiDigit(text[idx - 1U])) {
            continue;
        }
        if ((idx + 4U) < text.size() && tfm::file::isAsciiDigit(text[idx + 4U])) {
            continue;
        }
        const auto yr{parseYearPrefix(text.substr(idx, 4U))};
        if (yr.has_value()) {
            return yr;
        }
    }
    return std::nullopt;
}

std::string extractLangText(const tfm::file::JsonValue& entityObj,
                            std::string_view fieldName,
                            LanguageCode lang) {
    const tfm::file::JsonValue* const mapObj{entityObj.find(fieldName)};
    if (mapObj == nullptr || !mapObj->isObject()) {
        return std::string{};
    }
    const tfm::file::JsonValue* entry{mapObj->find(lang.view())};
    if (entry == nullptr || !entry->isObject()) {
        entry = mapObj->find("en");
    }
    if (entry == nullptr || !entry->isObject()) {
        return std::string{};
    }
    return std::string{entry->getString("value")};
}

const tfm::file::JsonValue* firstClaimDatavalue(const tfm::file::JsonValue& claimsObj, std::string_view prop) {
    const tfm::file::JsonValue* const arr{claimsObj.find(prop)};
    if (arr == nullptr || !arr->isArray() || arr->arrayVal.empty()) {
        return nullptr;
    }
    const tfm::file::JsonValue* const snak{arr->arrayVal[0U].find("mainsnak")};
    if (snak == nullptr || !snak->isObject()) {
        return nullptr;
    }
    const tfm::file::JsonValue* const dv{snak->find("datavalue")};
    if (dv == nullptr || !dv->isObject()) {
        return nullptr;
    }
    return dv->find("value");
}

std::string extractClaimString(const tfm::file::JsonValue& claimsObj, std::string_view prop) {
    const tfm::file::JsonValue* const val{firstClaimDatavalue(claimsObj, prop)};
    if (val == nullptr || !val->isString()) {
        return std::string{};
    }
    return val->stringVal;
}

std::string extractMonoText(const tfm::file::JsonValue& claimsObj, std::string_view prop) {
    const tfm::file::JsonValue* const val{firstClaimDatavalue(claimsObj, prop)};
    if (val == nullptr || !val->isObject()) {
        return std::string{};
    }
    return std::string{val->getString("text")};
}

std::optional<tfm::media::ReleaseYear> extractClaimYear(const tfm::file::JsonValue& claimsObj,
                                                        std::string_view prop) noexcept {
    const tfm::file::JsonValue* const val{firstClaimDatavalue(claimsObj, prop)};
    if (val == nullptr || !val->isObject()) {
        return std::nullopt;
    }
    std::string_view t{val->getString("time")};
    if (!t.empty() && (t.front() == '+' || t.front() == '-')) {
        if (t.front() == '-') {
            return std::nullopt;
        }
        t.remove_prefix(1U);
    }
    return parseYearPrefix(t);
}

std::uint32_t parsePositiveUint(std::string_view sv) noexcept {
    if (!sv.empty() && sv.front() == '+') {
        sv.remove_prefix(1U);
    }
    std::uint64_t acc{0U};
    std::size_t digits{0U};
    for (char ch : sv) {
        if (ch == '.') {
            break;
        }
        if (!tfm::file::isAsciiDigit(ch)) {
            return 0U;
        }
        acc = (acc * 10U) + static_cast<std::uint64_t>(ch - '0');
        ++digits;
        if (acc > 1000000ULL) {
            return 0U;
        }
    }
    return (digits > 0U) ? static_cast<std::uint32_t>(acc) : 0U;
}

std::uint32_t extractDurationSec(const tfm::file::JsonValue& claimsObj) noexcept {
    const tfm::file::JsonValue* const val{firstClaimDatavalue(claimsObj, "P2047")};
    if (val == nullptr || !val->isObject()) {
        return 0U;
    }
    const std::uint32_t amount{parsePositiveUint(val->getString("amount"))};
    if (amount == 0U) {
        return 0U;
    }
    const std::string_view unit{val->getString("unit")};
    if (unit.find("Q11574") != std::string_view::npos) {
        return amount;
    }
    // Default Wikidata film duration unit is minutes (Q7727).
    return amount * 60U;
}

void extractClaimQids(const tfm::file::JsonValue& claimsObj,
                      std::string_view prop,
                      std::vector<std::string>& outQids) {
    const tfm::file::JsonValue* const arr{claimsObj.find(prop)};
    if (arr == nullptr || !arr->isArray()) {
        return;
    }
    for (const tfm::file::JsonValue& stmt : arr->arrayVal) {
        const tfm::file::JsonValue* const snak{stmt.find("mainsnak")};
        if (snak == nullptr || !snak->isObject()) {
            continue;
        }
        const tfm::file::JsonValue* const dv{snak->find("datavalue")};
        if (dv == nullptr || !dv->isObject()) {
            continue;
        }
        const tfm::file::JsonValue* const val{dv->find("value")};
        if (val == nullptr || !val->isObject()) {
            continue;
        }
        const std::string_view qid{val->getString("id")};
        if (WikidataScraper::isValidQid(qid)) {
            outQids.emplace_back(qid);
        }
    }
}

std::string commonsImageUrl(std::string_view fileName) {
    return "https://commons.wikimedia.org/wiki/Special:FilePath/" + urlEncode(fileName);
}

void addExtIdIfPresent(const tfm::file::JsonValue& claimsObj,
                       std::string_view prop,
                       tfm::media::ExternalProvider provider,
                       std::vector<tfm::media::ExternalId>& outIds) {
    const std::string val{extractClaimString(claimsObj, prop)};
    if (!val.empty()) {
        outIds.push_back(tfm::media::ExternalId{val, provider, false});
    }
}

void parseExternalIds(const tfm::file::JsonValue& claimsObj,
                      std::string_view qid,
                      std::vector<tfm::media::ExternalId>& outIds) {
    outIds.push_back(tfm::media::ExternalId{
        "wikidata:" + std::string{qid}, tfm::media::ExternalProvider::Custom, false});
    addExtIdIfPresent(claimsObj, "P345", tfm::media::ExternalProvider::Imdb, outIds);
    addExtIdIfPresent(claimsObj, "P4947", tfm::media::ExternalProvider::Tmdb, outIds);
    addExtIdIfPresent(claimsObj, "P4983", tfm::media::ExternalProvider::Tmdb, outIds);
    addExtIdIfPresent(claimsObj, "P4835", tfm::media::ExternalProvider::Tvdb, outIds);
    addExtIdIfPresent(claimsObj, "P434", tfm::media::ExternalProvider::MusicBrainz, outIds);
    addExtIdIfPresent(claimsObj, "P436", tfm::media::ExternalProvider::MusicBrainz, outIds);
    addExtIdIfPresent(claimsObj, "P4404", tfm::media::ExternalProvider::MusicBrainz, outIds);
    addExtIdIfPresent(claimsObj, "P1953", tfm::media::ExternalProvider::Discogs, outIds);
    addExtIdIfPresent(claimsObj, "P1954", tfm::media::ExternalProvider::Discogs, outIds);
}

ScraperError fetchEntityJson(IHttpClient& http,
                             std::string_view providerId,
                             const ScraperConfig& cfg,
                             RateLimiter* limiter,
                             ResponseCache* cache,
                             std::string_view qid,
                             LanguageCode lang,
                             tfm::file::JsonValue& outRoot) {
    const std::string base{wikidataBaseUrl(cfg)};
    const std::string langParam{std::string{lang.view()} + "|en"};
    HttpRequest req{};
    req.url = base + "/w/api.php?action=wbgetentities&ids=" + std::string{qid} +
              "&languages=" + urlEncode(langParam) +
              "&props=labels|descriptions|claims&format=json";
    req.headers.emplace_back("User-Agent", std::string{kUserAgent});
    req.timeoutMs = cfg.timeoutMs;

    const std::string cacheKey{
        "wd:entity:" + std::string{lang.view()} + ":" + std::string{qid}};
    std::string body{};
    const ScraperError err{fetchCachedGet(http, providerId, req, cacheKey, limiter, cache, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    if (tfm::file::JsonLite::parse(body, outRoot) != tfm::file::JsonError::Ok || !outRoot.isObject()) {
        return ScraperError::ParseError;
    }
    return ScraperError::Ok;
}

std::map<std::string, std::string, std::less<>> resolveQidLabels(
    IHttpClient& http,
    std::string_view providerId,
    const ScraperConfig& cfg,
    RateLimiter* limiter,
    ResponseCache* cache,
    const std::vector<std::string>& qids,
    LanguageCode lang) {
    std::map<std::string, std::string, std::less<>> labels{};
    if (qids.empty()) {
        return labels;
    }

    std::string joined{};
    std::size_t count{0U};
    for (const std::string& q : qids) {
        if (count >= kMaxBatchQids) {
            break;
        }
        if (labels.find(q) != labels.end()) {
            continue;
        }
        labels[q] = std::string{};
        if (!joined.empty()) {
            joined.push_back('|');
        }
        joined.append(q);
        ++count;
    }
    if (joined.empty()) {
        return labels;
    }

    const std::string base{wikidataBaseUrl(cfg)};
    const std::string langParam{std::string{lang.view()} + "|en"};
    HttpRequest req{};
    req.url = base + "/w/api.php?action=wbgetentities&ids=" + urlEncode(joined) +
              "&languages=" + urlEncode(langParam) + "&props=labels&format=json";
    req.headers.emplace_back("User-Agent", std::string{kUserAgent});
    req.timeoutMs = cfg.timeoutMs;

    const std::string cacheKey{"wd:labels:" + std::string{lang.view()} + ":" + joined};
    std::string body{};
    if (fetchCachedGet(http, providerId, req, cacheKey, limiter, cache, body) != ScraperError::Ok) {
        return labels;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return labels;
    }
    const tfm::file::JsonValue* const entities{root.find("entities")};
    if (entities == nullptr || !entities->isObject()) {
        return labels;
    }

    for (auto& kv : labels) {
        const tfm::file::JsonValue* const ent{entities->find(kv.first)};
        if (ent != nullptr && ent->isObject()) {
            kv.second = extractLangText(*ent, "labels", lang);
        }
    }
    return labels;
}

} // namespace

bool WikidataScraper::isValidQid(std::string_view qid) noexcept {
    if (qid.size() < 2U || qid.size() > 13U) {
        return false;
    }
    if (qid[0U] != 'Q' && qid[0U] != 'q') {
        return false;
    }
    for (std::size_t i{1U}; i < qid.size(); ++i) {
        if (!tfm::file::isAsciiDigit(qid[i])) {
            return false;
        }
    }
    return true;
}

WikidataScraper::WikidataScraper(IHttpClient& http,
                                 RateLimiter* limiter,
                                 ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("wikidata")} {}

ScraperCaps WikidataScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.metadata = true;
    caps.music = true;
    caps.artwork = true;
    return caps;
}

void WikidataScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError WikidataScraper::search(const ScraperQuery& query,
                                     std::vector<SearchResult>& outResults) {
    outResults.clear();
    if (query.title.empty()) {
        return ScraperError::NotFound;
    }

    const std::string base{wikidataBaseUrl(config_)};
    const std::string enc{urlEncode(query.title)};
    const std::string langStr{query.options.language.view()};

    HttpRequest req{};
    req.url = base + "/w/api.php?action=wbsearchentities&search=" + enc +
              "&language=" + langStr + "&uselang=" + langStr +
              "&type=item&limit=10&format=json";
    req.headers.emplace_back("User-Agent", std::string{kUserAgent});
    req.timeoutMs = config_.timeoutMs;

    const std::string cacheKey{"wd:search:" + langStr + ":" + enc};
    std::string body{};
    const ScraperError err{fetchCachedGet(http_, id_.view(), req, cacheKey, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) != tfm::file::JsonError::Ok || !root.isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const arr{root.find("search")};
    if (arr == nullptr || !arr->isArray()) {
        return ScraperError::ParseError;
    }

    for (const tfm::file::JsonValue& item : arr->arrayVal) {
        const std::string_view qid{item.getString("id")};
        const std::string_view label{item.getString("label")};
        if (!isValidQid(qid) || label.empty()) {
            continue;
        }

        SearchResult res{};
        res.title = std::string{label};
        res.overview = std::string{item.getString("description")};
        res.year = findYearInText(res.overview);
        res.externalId = {std::string{qid}, tfm::media::ExternalProvider::Custom, false};
        res.score = computeMatchScore(query.title, query.year, res.title, res.year);
        res.providerId = id_;
        outResults.push_back(std::move(res));
    }
    return ScraperError::Ok;
}

ScraperError WikidataScraper::fetchMovie(const tfm::media::ExternalId& extId,
                                         const ScrapeOptions& opts,
                                         tfm::media::Movie& outMovie) {
    const LanguageCode lang{opts.language};
    const std::string qid{normalizeQid(extId.id)};
    if (qid.empty()) {
        return ScraperError::NotFound;
    }

    tfm::file::JsonValue root{};
    const ScraperError err{
        fetchEntityJson(http_, id_.view(), config_, limiter_, cache_, qid, lang, root)};
    if (err != ScraperError::Ok) {
        return err;
    }

    const tfm::file::JsonValue* const entities{root.find("entities")};
    if (entities == nullptr || !entities->isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const entity{entities->find(qid)};
    if (entity == nullptr || !entity->isObject()) {
        return ScraperError::NotFound;
    }

    outMovie = tfm::media::Movie{};
    outMovie.title = extractLangText(*entity, "labels", lang);
    outMovie.tagline = extractLangText(*entity, "descriptions", lang);
    outMovie.plot = outMovie.tagline;

    const tfm::file::JsonValue* const claims{entity->find("claims")};
    if (claims != nullptr && claims->isObject()) {
        outMovie.originalTitle = extractMonoText(*claims, "P1476");
        outMovie.year = extractClaimYear(*claims, "P577");
        if (!outMovie.year.has_value()) {
            outMovie.year = findYearInText(outMovie.tagline);
        }

        const std::uint32_t durSec{extractDurationSec(*claims)};
        const std::uint32_t durMin{durSec / 60U};
        if (durMin > 0U && durMin <= 65535U) {
            outMovie.runtime = tfm::media::RuntimeSeconds::fromMinutes(static_cast<std::uint16_t>(durMin));
        }

        parseExternalIds(*claims, qid, outMovie.externalIds);

        std::string artFile{extractClaimString(*claims, "P3383")};
        if (artFile.empty()) {
            artFile = extractClaimString(*claims, "P18");
        }
        if (!artFile.empty()) {
            outMovie.artwork.push_back(
                tfm::media::ArtworkRef{commonsImageUrl(artFile), tfm::media::ArtworkKind::Poster});
        }

        std::vector<std::string> dirQids{};
        std::vector<std::string> genreQids{};
        extractClaimQids(*claims, "P57", dirQids);
        extractClaimQids(*claims, "P136", genreQids);

        std::vector<std::string> batch{};
        batch.insert(batch.end(), dirQids.begin(), dirQids.end());
        batch.insert(batch.end(), genreQids.begin(), genreQids.end());

        const auto labelMap{
            resolveQidLabels(http_, id_.view(), config_, limiter_, cache_, batch, lang)};
        for (const std::string& dq : dirQids) {
            const auto it{labelMap.find(dq)};
            if (it != labelMap.end() && !it->second.empty()) {
                outMovie.directors.push_back(it->second);
            }
        }
        for (const std::string& gq : genreQids) {
            const auto it{labelMap.find(gq)};
            if (it != labelMap.end() && !it->second.empty()) {
                outMovie.genres.push_back(it->second);
            }
        }
    } else {
        outMovie.externalIds.push_back(
            {"wikidata:" + qid, tfm::media::ExternalProvider::Custom, false});
    }
    return ScraperError::Ok;
}

ScraperError WikidataScraper::fetchTvShow(const tfm::media::ExternalId& extId,
                                          const ScrapeOptions& opts,
                                          tfm::media::TvShow& outShow) {
    const LanguageCode lang{opts.language};
    const std::string qid{normalizeQid(extId.id)};
    if (qid.empty()) {
        return ScraperError::NotFound;
    }

    tfm::file::JsonValue root{};
    const ScraperError err{
        fetchEntityJson(http_, id_.view(), config_, limiter_, cache_, qid, lang, root)};
    if (err != ScraperError::Ok) {
        return err;
    }

    const tfm::file::JsonValue* const entities{root.find("entities")};
    if (entities == nullptr || !entities->isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const entity{entities->find(qid)};
    if (entity == nullptr || !entity->isObject()) {
        return ScraperError::NotFound;
    }

    outShow = tfm::media::TvShow{};
    outShow.title = extractLangText(*entity, "labels", lang);
    outShow.plot = extractLangText(*entity, "descriptions", lang);

    const tfm::file::JsonValue* const claims{entity->find("claims")};
    if (claims != nullptr && claims->isObject()) {
        outShow.originalTitle = extractMonoText(*claims, "P1476");
        outShow.year = extractClaimYear(*claims, "P580");
        if (!outShow.year.has_value()) {
            outShow.year = extractClaimYear(*claims, "P577");
        }
        parseExternalIds(*claims, qid, outShow.externalIds);

        const std::string artFile{extractClaimString(*claims, "P18")};
        if (!artFile.empty()) {
            outShow.artwork.push_back(
                tfm::media::ArtworkRef{commonsImageUrl(artFile), tfm::media::ArtworkKind::Poster});
        }

        std::vector<std::string> genreQids{};
        extractClaimQids(*claims, "P136", genreQids);
        const auto labelMap{
            resolveQidLabels(http_, id_.view(), config_, limiter_, cache_, genreQids, lang)};
        for (const std::string& gq : genreQids) {
            const auto it{labelMap.find(gq)};
            if (it != labelMap.end() && !it->second.empty()) {
                outShow.genres.push_back(it->second);
            }
        }
    } else {
        outShow.externalIds.push_back(
            {"wikidata:" + qid, tfm::media::ExternalProvider::Custom, false});
    }
    return ScraperError::Ok;
}

ScraperError WikidataScraper::searchMusic(const ScraperQuery& query,
                                          std::vector<SearchResult>& outResults) {
    return search(query, outResults);
}

ScraperError WikidataScraper::fetchArtist(const tfm::media::ExternalId& extId,
                                          const ScrapeOptions& opts,
                                          tfm::media::Artist& outArtist) {
    const LanguageCode lang{opts.language};
    tfm::media::TvShow tmp{};
    const ScraperError err{fetchTvShow(extId, opts, tmp)};
    if (err != ScraperError::Ok) {
        return err;
    }
    outArtist = tfm::media::Artist{};
    outArtist.name = std::move(tmp.title);
    outArtist.biography = std::move(tmp.plot);
    outArtist.genres = std::move(tmp.genres);
    outArtist.artwork = std::move(tmp.artwork);
    outArtist.externalIds = std::move(tmp.externalIds);
    return ScraperError::Ok;
}

ScraperError WikidataScraper::fetchAlbum(const tfm::media::ExternalId& extId,
                                         const ScrapeOptions& opts,
                                         tfm::media::Album& outAlbum) {
    const LanguageCode lang{opts.language};
    const std::string qid{normalizeQid(extId.id)};
    if (qid.empty()) {
        return ScraperError::NotFound;
    }

    tfm::file::JsonValue root{};
    const ScraperError err{
        fetchEntityJson(http_, id_.view(), config_, limiter_, cache_, qid, lang, root)};
    if (err != ScraperError::Ok) {
        return err;
    }

    const tfm::file::JsonValue* const entities{root.find("entities")};
    if (entities == nullptr || !entities->isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const entity{entities->find(qid)};
    if (entity == nullptr || !entity->isObject()) {
        return ScraperError::NotFound;
    }

    outAlbum = tfm::media::Album{};
    outAlbum.title = extractLangText(*entity, "labels", lang);
    outAlbum.review = extractLangText(*entity, "descriptions", lang);

    const tfm::file::JsonValue* const claims{entity->find("claims")};
    if (claims != nullptr && claims->isObject()) {
        outAlbum.year = extractClaimYear(*claims, "P577");
        parseExternalIds(*claims, qid, outAlbum.externalIds);

        const std::string artFile{extractClaimString(*claims, "P18")};
        if (!artFile.empty()) {
            outAlbum.artwork.push_back(
                tfm::media::ArtworkRef{commonsImageUrl(artFile), tfm::media::ArtworkKind::Poster});
        }

        std::vector<std::string> perfQids{};
        std::vector<std::string> genreQids{};
        extractClaimQids(*claims, "P175", perfQids);
        extractClaimQids(*claims, "P136", genreQids);

        std::vector<std::string> batch{};
        batch.insert(batch.end(), perfQids.begin(), perfQids.end());
        batch.insert(batch.end(), genreQids.begin(), genreQids.end());
        const auto labelMap{
            resolveQidLabels(http_, id_.view(), config_, limiter_, cache_, batch, lang)};
        if (!perfQids.empty()) {
            const auto it{labelMap.find(perfQids[0U])};
            if (it != labelMap.end()) {
                outAlbum.artistName = it->second;
            }
        }
        for (const std::string& gq : genreQids) {
            const auto it{labelMap.find(gq)};
            if (it != labelMap.end() && !it->second.empty()) {
                outAlbum.genres.push_back(it->second);
            }
        }
    }
    return ScraperError::Ok;
}

ScraperError WikidataScraper::fetchSong(const tfm::media::ExternalId& extId,
                                        const ScrapeOptions& opts,
                                        tfm::media::Song& outSong) {
    const LanguageCode lang{opts.language};
    const std::string qid{normalizeQid(extId.id)};
    if (qid.empty()) {
        return ScraperError::NotFound;
    }

    tfm::file::JsonValue root{};
    const ScraperError err{
        fetchEntityJson(http_, id_.view(), config_, limiter_, cache_, qid, lang, root)};
    if (err != ScraperError::Ok) {
        return err;
    }

    const tfm::file::JsonValue* const entities{root.find("entities")};
    if (entities == nullptr || !entities->isObject()) {
        return ScraperError::ParseError;
    }
    const tfm::file::JsonValue* const entity{entities->find(qid)};
    if (entity == nullptr || !entity->isObject()) {
        return ScraperError::NotFound;
    }

    outSong = tfm::media::Song{};
    outSong.title = extractLangText(*entity, "labels", lang);

    const tfm::file::JsonValue* const claims{entity->find("claims")};
    if (claims != nullptr && claims->isObject()) {
        outSong.year = extractClaimYear(*claims, "P577");
        outSong.durationSec = extractDurationSec(*claims);
        parseExternalIds(*claims, qid, outSong.externalIds);

        std::vector<std::string> perfQids{};
        extractClaimQids(*claims, "P175", perfQids);
        const auto labelMap{
            resolveQidLabels(http_, id_.view(), config_, limiter_, cache_, perfQids, lang)};
        if (!perfQids.empty()) {
            const auto it{labelMap.find(perfQids[0U])};
            if (it != labelMap.end()) {
                outSong.artistName = it->second;
            }
        }
    }
    return ScraperError::Ok;
}

} // namespace tfm::scraper
