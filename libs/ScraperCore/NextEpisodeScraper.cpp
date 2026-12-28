/// @file NextEpisodeScraper.cpp
/// @brief Implementation of next-episode.net TV show status and air-date scraper.
#include "NextEpisodeScraper.h"

#include <cstddef>

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "IHttpClient.h"
#include "JsonLite.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "ScraperTypes.h"
#include "ScraperUtils.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

namespace {

constexpr std::string_view kDefaultNextEpBase{"https://next-episode.net"};

std::string_view extractBetween(std::string_view src,
                                std::string_view openTok,
                                std::string_view closeTok) noexcept {
    const std::size_t start{src.find(openTok)};
    if (start == std::string_view::npos) {
        return std::string_view{};
    }
    const std::size_t valStart{start + openTok.size()};
    const std::size_t end{src.find(closeTok, valStart)};
    if (end == std::string_view::npos) {
        return std::string_view{};
    }
    return src.substr(valStart, end - valStart);
}

} // namespace

NextEpisodeScraper::NextEpisodeScraper(IHttpClient& http,
                                       RateLimiter* limiter,
                                       ResponseCache* cache)
    : http_{http}
    , limiter_{limiter}
    , cache_{cache}
    , id_{*ScraperId::create("next_episode")} {}

ScraperCaps NextEpisodeScraper::capabilities() const noexcept {
    ScraperCaps caps{};
    caps.metadata = true;
    return caps;
}

void NextEpisodeScraper::configure(const ScraperConfig& config) {
    config_ = config;
}

ScraperError NextEpisodeScraper::search(const ScraperQuery& query,
                                        std::vector<SearchResult>& outResults) {
    outResults.clear();
    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultNextEpBase} : config_.baseUrl};
    const std::string enc{urlEncode(query.title)};

    HttpRequest req{};
    req.url = base + "/search/?name=" + enc;
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "nextep:search:" + enc, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    tfm::file::JsonValue root{};
    if (tfm::file::JsonLite::parse(body, root) == tfm::file::JsonError::Ok && root.isObject()) {
        if (const tfm::file::JsonValue* const arr{root.find("shows")}; arr != nullptr && arr->isArray()) {
            for (const tfm::file::JsonValue& item : arr->arrayVal) {
                SearchResult res{};
                res.title = std::string{item.getString("name")};
                res.externalId = {std::string{item.getString("slug")},
                                  tfm::media::ExternalProvider::Custom, false};
                res.score = computeMatchScore(query.title, query.year, res.title, std::nullopt);
                res.providerId = id_;
                outResults.push_back(std::move(res));
            }
            return ScraperError::Ok;
        }
    }

    // Fallback bounded HTML scan for show slug links: <a class="show-link" href="/<slug>">Title</a>
    const std::string_view slug{extractBetween(body, "class=\"show-link\" href=\"/", "\"")};
    const std::string_view title{extractBetween(body, "class=\"show-title\">", "<")};
    if (slug.empty() || title.empty()) {
        return ScraperError::ParseError;
    }

    SearchResult res{};
    res.title = std::string{title};
    res.externalId = {std::string{slug}, tfm::media::ExternalProvider::Custom, false};
    res.score = computeMatchScore(query.title, query.year, res.title, std::nullopt);
    res.providerId = id_;
    outResults.push_back(std::move(res));
    return ScraperError::Ok;
}

ScraperError NextEpisodeScraper::fetchMovie(const tfm::media::ExternalId&,
                                            const ScrapeOptions&,
                                            tfm::media::Movie&) {
    // next-episode.net covers TV series only.
    return ScraperError::NotFound;
}

ScraperError NextEpisodeScraper::fetchTvShow(const tfm::media::ExternalId& extId,
                                             const ScrapeOptions&,
                                             tfm::media::TvShow& outShow) {
    if (extId.id.empty()) {
        return ScraperError::NotFound;
    }

    const std::string base{config_.baseUrl.empty() ? std::string{kDefaultNextEpBase} : config_.baseUrl};
    HttpRequest req{};
    req.url = base + "/" + urlEncode(extId.id);
    req.timeoutMs = config_.timeoutMs;

    std::string body{};
    const ScraperError err{
        fetchCachedGet(http_, id_.view(), req, "nextep:show:" + extId.id, limiter_, cache_, body)};
    if (err != ScraperError::Ok) {
        return err;
    }

    const std::string_view title{extractBetween(body, "<h1>", "</h1>")};
    const std::string_view status{extractBetween(body, "id=\"show_status\">", "<")};
    const std::string_view summary{extractBetween(body, "id=\"summary\">", "<")};
    if (title.empty()) {
        return ScraperError::ParseError;
    }

    outShow = tfm::media::TvShow{};
    outShow.title = std::string{title};
    outShow.status = std::string{status};
    outShow.plot = std::string{summary};
    outShow.externalIds.push_back({extId.id, tfm::media::ExternalProvider::Custom, false});

    // Optional next episode block.
    const std::string_view nextTitle{extractBetween(body, "id=\"next_ep_title\">", "<")};
    const std::string_view nextDate{extractBetween(body, "id=\"next_ep_date\">", "<")};
    if (!nextTitle.empty() || !nextDate.empty()) {
        tfm::media::Season s{};
        s.seasonNumber = 0U;
        tfm::media::Episode ep{};
        ep.title = std::string{nextTitle};
        ep.aired = std::string{nextDate};
        s.episodes.push_back(std::move(ep));
        outShow.seasons.push_back(std::move(s));
    }
    return ScraperError::Ok;
}

} // namespace tfm::scraper
