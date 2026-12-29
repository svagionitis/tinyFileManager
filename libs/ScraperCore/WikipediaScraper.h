/// @file WikipediaScraper.h
/// @brief Wikipedia REST v1 and MediaWiki JSON API metadata scraper (zero API key required).
#pragma once

#include <string_view>
#include <vector>

#include "IScraper.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

class IHttpClient;
class RateLimiter;
class ResponseCache;

/// @class WikipediaScraper
/// @brief Built-in multilingual scraper using Wikipedia's official JSON APIs.
/// @details Uses MediaWiki action=query search and REST v1 /page/summary/<title> endpoints
///          keyed by LanguageCode (e.g. en.wikipedia.org, el.wikipedia.org) with no API key.
class WikipediaScraper final : public IMetadataScraper, public IMusicScraper {
public:
    /// @brief Construct a WikipediaScraper bound to an IHttpClient seam.
    explicit WikipediaScraper(IHttpClient& http,
                              RateLimiter* limiter = nullptr,
                              ResponseCache* cache = nullptr);

    /// @copydoc IScraperProvider::id
    [[nodiscard]] const ScraperId& id() const noexcept override { return id_; }

    /// @copydoc IScraperProvider::displayName
    [[nodiscard]] std::string_view displayName() const noexcept override { return "Wikipedia"; }
    [[nodiscard]] std::string_view defaultBaseUrl() const noexcept override { return "https://en.wikipedia.org"; }

    /// @copydoc IScraperProvider::capabilities
    [[nodiscard]] ScraperCaps capabilities() const noexcept override;

    /// @copydoc IScraperProvider::configure
    /// @copydoc IScraperProvider::configSchema
    [[nodiscard]] std::vector<ScraperOptionDef> configSchema() const override { return {}; }

    void configure(const ScraperConfig& config) override;

    /// @copydoc IMetadataScraper::search
    [[nodiscard]] ScraperError search(const ScraperQuery& query,
                                      std::vector<SearchResult>& outResults) override;

    /// @copydoc IMetadataScraper::fetchMovie
    [[nodiscard]] ScraperError fetchMovie(const tfm::media::ExternalId& extId,
                                          const ScrapeOptions& opts,
                                          tfm::media::Movie& outMovie) override;

    /// @copydoc IMetadataScraper::fetchTvShow
    [[nodiscard]] ScraperError fetchTvShow(const tfm::media::ExternalId& extId,
                                           const ScrapeOptions& opts,
                                           tfm::media::TvShow& outShow) override;

    /// @copydoc IMusicScraper::searchMusic
    [[nodiscard]] ScraperError searchMusic(const ScraperQuery& query,
                                           std::vector<SearchResult>& outResults) override;

    /// @copydoc IMusicScraper::fetchArtist
    [[nodiscard]] ScraperError fetchArtist(const tfm::media::ExternalId& extId,
                                           const ScrapeOptions& opts,
                                           tfm::media::Artist& outArtist) override;

    /// @copydoc IMusicScraper::fetchAlbum
    [[nodiscard]] ScraperError fetchAlbum(const tfm::media::ExternalId& extId,
                                          const ScrapeOptions& opts,
                                          tfm::media::Album& outAlbum) override;

    /// @copydoc IMusicScraper::fetchSong
    [[nodiscard]] ScraperError fetchSong(const tfm::media::ExternalId& extId,
                                         const ScrapeOptions& opts,
                                         tfm::media::Song& outSong) override;

private:
    IHttpClient& http_;
    RateLimiter* limiter_{nullptr};
    ResponseCache* cache_{nullptr};
    ScraperId id_;
    ScraperConfig config_{};
};

} // namespace tfm::scraper
