/// @file OmdbScraper.h
/// @brief OMDb API metadata scraper (IMDb/RottenTomatoes/Metacritic ratings and details).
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

/// @class OmdbScraper
/// @brief Built-in metadata scraper for OMDb API.
class OmdbScraper final : public IMetadataScraper {
public:
    /// @brief Construct an OmdbScraper bound to an IHttpClient seam.
    explicit OmdbScraper(IHttpClient& http,
                         RateLimiter* limiter = nullptr,
                         ResponseCache* cache = nullptr);

    /// @copydoc IScraperProvider::id
    [[nodiscard]] const ScraperId& id() const noexcept override { return id_; }

    /// @copydoc IScraperProvider::displayName
    [[nodiscard]] std::string_view displayName() const noexcept override { return "OMDb"; }
    [[nodiscard]] std::string_view defaultBaseUrl() const noexcept override { return "https://www.omdbapi.com/"; }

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

private:
    IHttpClient& http_;
    RateLimiter* limiter_{nullptr};
    ResponseCache* cache_{nullptr};
    ScraperId id_;
    ScraperConfig config_{};
};

} // namespace tfm::scraper
