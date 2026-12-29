/// @file TheAudioDbScraper.h
/// @brief TheAudioDB JSON API music metadata and Kodi-compatible music artwork scraper.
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

/// @class TheAudioDbScraper
/// @brief Built-in IMusicScraper and IArtworkScraper for TheAudioDB JSON API.
class TheAudioDbScraper final : public IMusicScraper, public IArtworkScraper {
public:
    /// @brief Construct a TheAudioDbScraper bound to an IHttpClient seam.
    explicit TheAudioDbScraper(IHttpClient& http,
                               RateLimiter* limiter = nullptr,
                               ResponseCache* cache = nullptr);

    /// @copydoc IScraperProvider::id
    [[nodiscard]] const ScraperId& id() const noexcept override { return id_; }

    /// @copydoc IScraperProvider::displayName
    [[nodiscard]] std::string_view displayName() const noexcept override { return "TheAudioDB"; }
    [[nodiscard]] std::string_view defaultBaseUrl() const noexcept override { return "https://www.theaudiodb.com/api/v1/json"; }

    /// @copydoc IScraperProvider::capabilities
    [[nodiscard]] ScraperCaps capabilities() const noexcept override;

    /// @copydoc IScraperProvider::configure
    /// @copydoc IScraperProvider::configSchema
    [[nodiscard]] std::vector<ScraperOptionDef> configSchema() const override { return {}; }

    void configure(const ScraperConfig& config) override;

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
