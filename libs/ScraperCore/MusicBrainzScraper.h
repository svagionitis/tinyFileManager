/// @file MusicBrainzScraper.h
/// @brief MusicBrainz WS/2 JSON API and Cover Art Archive music scraper (zero API key required).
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

/// @class MusicBrainzScraper
/// @brief Built-in IMusicScraper for MusicBrainz WS/2 JSON API and Cover Art Archive.
class MusicBrainzScraper final : public IMusicScraper {
public:
    /// @brief Construct a MusicBrainzScraper bound to an IHttpClient seam.
    explicit MusicBrainzScraper(IHttpClient& http,
                                RateLimiter* limiter = nullptr,
                                ResponseCache* cache = nullptr);

    /// @copydoc IScraperProvider::id
    [[nodiscard]] const ScraperId& id() const noexcept override { return id_; }

    /// @copydoc IScraperProvider::displayName
    [[nodiscard]] std::string_view displayName() const noexcept override { return "MusicBrainz"; }
    [[nodiscard]] std::string_view defaultBaseUrl() const noexcept override { return "https://musicbrainz.org/ws/2"; }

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

private:
    IHttpClient& http_;
    RateLimiter* limiter_{nullptr};
    ResponseCache* cache_{nullptr};
    ScraperId id_;
    ScraperConfig config_{};
};

} // namespace tfm::scraper
