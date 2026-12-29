/// @file MpdbScraper.h
/// @brief MPDB.tv French/European movie metadata and artwork scraper.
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

/// @class MpdbScraper
/// @brief Built-in MPDB.tv scraper supporting French movie metadata and artwork.
class MpdbScraper final : public IMetadataScraper, public IArtworkScraper {
public:
    /// @brief Construct an MpdbScraper bound to an IHttpClient seam.
    explicit MpdbScraper(IHttpClient& http,
                         RateLimiter* limiter = nullptr,
                         ResponseCache* cache = nullptr);

    /// @copydoc IScraperProvider::id
    [[nodiscard]] const ScraperId& id() const noexcept override { return id_; }

    /// @copydoc IScraperProvider::displayName
    [[nodiscard]] std::string_view displayName() const noexcept override { return "MPDB.tv"; }
    [[nodiscard]] std::string_view defaultBaseUrl() const noexcept override { return "https://mpdb.tv/api/v1"; }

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
