/// @file TvdbScraper.h
/// @brief TheTVDB v4 metadata and artwork scraper.
#pragma once

#include <string_view>
#include <vector>

#include "EpisodeOrdering.h"
#include "IScraper.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

class IHttpClient;
class RateLimiter;
class ResponseCache;

/// @class TvdbScraper
/// @brief Built-in scraper for TheTVDB v4 REST API.
class TvdbScraper final : public IMetadataScraper, public IArtworkScraper {
public:
    /// @brief Construct a TvdbScraper bound to an IHttpClient seam.
    explicit TvdbScraper(IHttpClient& http,
                         RateLimiter* limiter = nullptr,
                         ResponseCache* cache = nullptr);

    /// @copydoc IScraperProvider::id
    [[nodiscard]] const ScraperId& id() const noexcept override { return id_; }

    /// @copydoc IScraperProvider::displayName
    [[nodiscard]] std::string_view displayName() const noexcept override { return "TVDb"; }
    [[nodiscard]] std::string_view defaultBaseUrl() const noexcept override { return "https://api4.thetvdb.com/v4"; }

    /// @copydoc IScraperProvider::capabilities
    [[nodiscard]] ScraperCaps capabilities() const noexcept override;

    /// @copydoc IScraperProvider::configSchema
    [[nodiscard]] std::vector<ScraperOptionDef> configSchema() const override;

    /// @copydoc IScraperProvider::configure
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

    /// @copydoc IMetadataScraper::fetchEpisodeGroups
    [[nodiscard]] ScraperError fetchEpisodeGroups(
        const tfm::media::ExternalId& extId,
        const ScrapeOptions& opts,
        std::vector<tfm::media::EpisodeGroup>& outGroups) override;

    /// @copydoc IArtworkScraper::fetchArtwork
    [[nodiscard]] ScraperError fetchArtwork(const tfm::media::ExternalId& extId,
                                            ScraperMediaKind kind,
                                            const ScrapeOptions& opts,
                                            std::vector<tfm::media::ArtworkRef>& outArtwork) override;

private:
    IHttpClient& http_;
    RateLimiter* limiter_{nullptr};
    ResponseCache* cache_{nullptr};
    ScraperId id_;
    ScraperConfig config_{};
};

} // namespace tfm::scraper
