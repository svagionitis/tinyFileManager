/// @file LastFmScraper.h
/// @brief Last.fm 2.0 JSON API music scraper (artist bios, tags, album tracklists, song info).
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

/// @class LastFmScraper
/// @brief Built-in IMusicScraper for Last.fm 2.0 JSON API.
class LastFmScraper final : public IMusicScraper {
public:
    /// @brief Construct a LastFmScraper bound to an IHttpClient seam.
    explicit LastFmScraper(IHttpClient& http,
                           RateLimiter* limiter = nullptr,
                           ResponseCache* cache = nullptr);

    /// @copydoc IScraperProvider::id
    [[nodiscard]] const ScraperId& id() const noexcept override { return id_; }

    /// @copydoc IScraperProvider::displayName
    [[nodiscard]] std::string_view displayName() const noexcept override { return "Last.fm"; }
    [[nodiscard]] std::string_view defaultBaseUrl() const noexcept override { return "https://ws.audioscrobbler.com/2.0/"; }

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
