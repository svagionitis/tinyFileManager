/// @file WikidataScraper.h
/// @brief Wikidata Action JSON API metadata & music scraper (zero API key required).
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

/// @class WikidataScraper
/// @brief Built-in multilingual knowledge-graph scraper using Wikidata's official JSON APIs.
/// @details Uses wbsearchentities and wbgetentities to extract localized labels, descriptions,
///          release years, runtimes, Wikimedia Commons artwork, batched director/genre/performer
///          labels, and canonical cross-provider ExternalIds (IMDb, TMDb, TVDb, MusicBrainz, Discogs).
class WikidataScraper final : public IMetadataScraper, public IMusicScraper {
public:
    /// @brief Validate a Wikidata entity Q-ID (strict Q + 1..12 ASCII digits, zero std::regex).
    /// @param[in] qid Candidate Q-ID view (e.g. "Q83495").
    /// @return True if qid is a valid Wikidata item identifier.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool isValidQid(std::string_view qid) noexcept;

    /// @brief Construct a WikidataScraper bound to an IHttpClient seam.
    /// @param[in] http Non-owning HTTP client seam.
    /// @param[in] limiter Optional rate limiter.
    /// @param[in] cache Optional response cache.
    explicit WikidataScraper(IHttpClient& http,
                             RateLimiter* limiter = nullptr,
                             ResponseCache* cache = nullptr);

    /// @copydoc IScraperProvider::id
    [[nodiscard]] const ScraperId& id() const noexcept override { return id_; }

    /// @copydoc IScraperProvider::displayName
    [[nodiscard]] std::string_view displayName() const noexcept override { return "Wikidata"; }
    [[nodiscard]] std::string_view defaultBaseUrl() const noexcept override { return "https://www.wikidata.org"; }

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
