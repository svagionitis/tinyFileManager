/// @file TmdbScraper.h
/// @brief TMDb v3 metadata and artwork scraper implementing IMetadataScraper and IArtworkScraper.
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

/// @class TmdbScraper
/// @brief Built-in scraper for The Movie Database (TMDb v3 API).
class TmdbScraper final : public IMetadataScraper,
                          public IArtworkScraper,
                          public ITrailerScraper {
public:
    /// @brief Construct a TmdbScraper bound to an IHttpClient seam.
    /// @param[in] http Non-null HTTP client seam.
    /// @param[in] limiter Optional shared rate limiter.
    /// @param[in] cache Optional shared response cache.
    explicit TmdbScraper(IHttpClient& http,
                         RateLimiter* limiter = nullptr,
                         ResponseCache* cache = nullptr);

    /// @copydoc IScraperProvider::id
    [[nodiscard]] const ScraperId& id() const noexcept override { return id_; }

    /// @copydoc IScraperProvider::displayName
    [[nodiscard]] std::string_view displayName() const noexcept override { return "TMDb"; }
    [[nodiscard]] std::string_view defaultBaseUrl() const noexcept override { return "https://api.themoviedb.org/3"; }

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

    /// @copydoc IMetadataScraper::fetchMovieSet
    [[nodiscard]] ScraperError fetchMovieSet(
        const tfm::media::ExternalId& extId,
        const ScrapeOptions& opts,
        MovieSetResult& outResult) override;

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

    /// @copydoc ITrailerScraper::fetchTrailers
    [[nodiscard]] ScraperError fetchTrailers(const tfm::media::ExternalId& extId,
                                             const ScrapeOptions& opts,
                                             std::vector<TrailerResult>& outTrailers) override;

    /// @copydoc ITrailerScraper::fetchTrailersForKind
    [[nodiscard]] ScraperError fetchTrailersForKind(
        const tfm::media::ExternalId& extId,
        ScraperMediaKind kind,
        const ScrapeOptions& opts,
        std::vector<TrailerResult>& outTrailers) override;

private:
    IHttpClient& http_;
    RateLimiter* limiter_{nullptr};
    ResponseCache* cache_{nullptr};
    ScraperId id_;
    ScraperConfig config_{};
};

} // namespace tfm::scraper
