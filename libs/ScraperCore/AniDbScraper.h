/// @file AniDbScraper.h
/// @brief AniDB XML HTTP API scraper for anime movies and series.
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

/// @class AniDbScraper
/// @brief Built-in anime metadata scraper for AniDB HTTP XML API.
class AniDbScraper final : public IMetadataScraper {
public:
    /// @brief Construct an AniDbScraper bound to an IHttpClient seam.
    explicit AniDbScraper(IHttpClient& http,
                          RateLimiter* limiter = nullptr,
                          ResponseCache* cache = nullptr);

    /// @copydoc IScraperProvider::id
    [[nodiscard]] const ScraperId& id() const noexcept override { return id_; }

    /// @copydoc IScraperProvider::displayName
    [[nodiscard]] std::string_view displayName() const noexcept override { return "AniDB"; }
    [[nodiscard]] std::string_view defaultBaseUrl() const noexcept override { return "http://api.anidb.net:9001"; }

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

private:
    IHttpClient& http_;
    RateLimiter* limiter_{nullptr};
    ResponseCache* cache_{nullptr};
    ScraperId id_;
    ScraperConfig config_{};
};

} // namespace tfm::scraper
