/// @file FanartScraper.h
/// @brief Fanart.tv v3 artwork scraper (Poster, Fanart, Banner, ClearLogo, DiscArt).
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

/// @class FanartScraper
/// @brief Built-in artwork scraper for Fanart.tv v3 API.
class FanartScraper final : public IArtworkScraper {
public:
    /// @brief Construct a FanartScraper bound to an IHttpClient seam.
    explicit FanartScraper(IHttpClient& http,
                           RateLimiter* limiter = nullptr,
                           ResponseCache* cache = nullptr);

    /// @copydoc IScraperProvider::id
    [[nodiscard]] const ScraperId& id() const noexcept override { return id_; }

    /// @copydoc IScraperProvider::displayName
    [[nodiscard]] std::string_view displayName() const noexcept override { return "Fanart.tv"; }
    [[nodiscard]] std::string_view defaultBaseUrl() const noexcept override { return "https://webservice.fanart.tv/v3"; }

    /// @copydoc IScraperProvider::capabilities
    [[nodiscard]] ScraperCaps capabilities() const noexcept override;

    /// @copydoc IScraperProvider::configSchema
    [[nodiscard]] std::vector<ScraperOptionDef> configSchema() const override;

    /// @copydoc IScraperProvider::configure
    void configure(const ScraperConfig& config) override;

    /// @copydoc IArtworkScraper::fetchArtwork
    [[nodiscard]] ScraperError fetchArtwork(const tfm::media::ExternalId& extId,
                                            ScraperMediaKind kind,
                                            const ScrapeOptions& opts,
                                            std::vector<tfm::media::ArtworkRef>& outArtwork) override;

    /// @copydoc IArtworkScraper::fetchArtworkCandidates
    [[nodiscard]] ScraperError fetchArtworkCandidates(
        const tfm::media::ExternalId& extId,
        ScraperMediaKind kind,
        const ScrapeOptions& opts,
        std::vector<ArtworkCandidate>& outCandidates) override;

private:
    IHttpClient& http_;
    RateLimiter* limiter_{nullptr};
    ResponseCache* cache_{nullptr};
    ScraperId id_;
    ScraperConfig config_{};
};

} // namespace tfm::scraper
