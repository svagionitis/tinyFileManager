/// @file OfdbScraper.cpp
/// @brief Implementation of OFDb German movie metadata scraper using XmlLite.
#include "OfdbScraper.h"

#include <cstdint>

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "IHttpClient.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "ScraperTypes.h"
#include "ScraperUtils.h"
#include "ScraperValueObjects.h"
#include "XmlLite.h"

namespace tfm::scraper {

namespace {

constexpr std::string_view kDefaultOfdbBase{"https://www.ofdb.de"};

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
    if (ch == nullptr) {
        return std::string{};
    }
    return std::string{trimWs(ch->text)};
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

} // namespace

OfdbScraper::OfdbScraper(IHttpClient& http, RateLimiter* limiter, ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("ofdb")} {}

ScraperCaps OfdbScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.metadata = true;
    return caps;
}

void OfdbScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError OfdbScraper::search(const ScraperQuery& query,
                                 std::vector<SearchResult>& outResults) {
    outResults.clear();
    if (query.mediaKind == ScraperMediaKind::TvShow) {
        return ScraperError::NotFound;
    }
    if (query.title.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultOfdbBase} : config_.baseUrl};
    const std::string enc{urlEncode(query.title)};
    HttpRequest req{};
    req.url = base + "/ofdbgw/search/" + enc;
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "ofdb:s:" + enc, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::media::XmlNode root{};
    if (tfm::media::XmlLite::parse(body, root) != tfm::media::XmlError::Ok) {
        return ScraperError::ParseError;
    }

    const tfm::media::XmlNode* const resNode{root.findChild("resultat")};
    if (resNode == nullptr) {
        return ScraperError::NotFound;
    }

    for (const tfm::media::XmlNode& entry : resNode->children) {
        if (entry.tag != "eintrag") {
            continue;
        }
        const std::string eid{childText(entry, "id")};
        const std::string title{childText(entry, "titel")};
        if (eid.empty() || title.empty()) {
            continue;
        }
        SearchResult sr{};
        sr.title = title;
        sr.originalTitle = childText(entry, "titel_orig");
        sr.year = parseYearPrefix(childText(entry, "jahr"));
        sr.posterUrl = childText(entry, "bild");
        sr.externalId = {eid, tfm::media::ExternalProvider::Ofdb, true};
        sr.score = computeMatchScore(query.title, query.year, sr.title, sr.year);
        sr.providerId = id_;
        outResults.push_back(std::move(sr));
    }
    return outResults.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

ScraperError OfdbScraper::fetchMovie(const tfm::media::ExternalId& extId,
                                     const ScrapeOptions& opts,
                                     tfm::media::Movie& outMovie) {
    const LanguageCode lang{opts.language};
    (void)lang;
    if (extId.id.empty()) {
        return ScraperError::InvalidConfig;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultOfdbBase} : config_.baseUrl};
    const std::string encId{urlEncode(extId.id)};
    HttpRequest req{};
    req.url = base + "/ofdbgw/movie/" + encId;
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "ofdb:m:" + encId, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::media::XmlNode root{};
    if (tfm::media::XmlLite::parse(body, root) != tfm::media::XmlError::Ok) {
        return ScraperError::ParseError;
    }

    const tfm::media::XmlNode* const resNode{root.findChild("resultat")};
    if (resNode == nullptr) {
        return ScraperError::NotFound;
    }

    outMovie = tfm::media::Movie{};
    outMovie.title = childText(*resNode, "titel");
    outMovie.originalTitle = childText(*resNode, "alternativ");
    outMovie.plot = childText(*resNode, "beschreibung");
    outMovie.year = parseYearPrefix(childText(*resNode, "jahr"));
    outMovie.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Ofdb, true});

    const std::string imdbRaw{childText(*resNode, "imdbid")};
    if (!imdbRaw.empty()) {
        const std::string imdbId{(imdbRaw.rfind("tt", 0U) == 0U) ? imdbRaw : ("tt" + imdbRaw)};
        outMovie.externalIds.push_back({imdbId, tfm::media::ExternalProvider::Imdb, false});
    }

    const std::string poster{childText(*resNode, "bild")};
    if (!poster.empty()) {
        outMovie.artwork.push_back({poster, tfm::media::ArtworkKind::Poster});
    }

    if (const tfm::media::XmlNode* const bw{resNode->findChild("bewertung")}; bw != nullptr) {
        const auto note{parseFloatText(childText(*bw, "note"))};
        if (note.has_value()) {
            const auto score{tfm::media::RatingScore::create(*note)};
            if (score.has_value()) {
                tfm::media::RatingEntry re{};
                re.source = "ofdb";
                re.score = score;
                re.isDefault = true;
                outMovie.ratings.push_back(std::move(re));
            }
        }
    }

    if (const tfm::media::XmlNode* const genres{resNode->findChild("genre")}; genres != nullptr) {
        for (const tfm::media::XmlNode& g : genres->children) {
            const std::string_view gv{trimWs(g.text)};
            if (g.tag == "titel" && !gv.empty()) {
                outMovie.genres.emplace_back(gv);
            }
        }
    }

    if (const tfm::media::XmlNode* const regie{resNode->findChild("regie")}; regie != nullptr) {
        for (const tfm::media::XmlNode& p : regie->children) {
            if (p.tag == "person") {
                const std::string name{childText(p, "name")};
                if (!name.empty()) {
                    outMovie.directors.push_back(name);
                }
            }
        }
    }

    if (const tfm::media::XmlNode* const cast{resNode->findChild("besetzung")}; cast != nullptr) {
        for (const tfm::media::XmlNode& p : cast->children) {
            if (p.tag == "person") {
                tfm::media::Person person{};
                person.name = childText(p, "name");
                person.role = childText(p, "rolle");
                if (!person.name.empty()) {
                    outMovie.cast.push_back(std::move(person));
                }
            }
        }
    }

    return outMovie.title.empty() ? ScraperError::NotFound : ScraperError::Ok;
}

ScraperError OfdbScraper::fetchTvShow(const tfm::media::ExternalId& extId,
                                      const ScrapeOptions& opts,
                                      tfm::media::TvShow& outShow) {
    const LanguageCode lang{opts.language};
    (void)extId;
    (void)lang;
    outShow = tfm::media::TvShow{};
    return ScraperError::NotFound;
}

} // namespace tfm::scraper
