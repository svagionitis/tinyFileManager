/// @file IScraper.h
/// @brief Pluggable tinyMediaManager-style Scraper SPI interfaces.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "EpisodeOrdering.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "ScraperConfigSchema.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

/// @class IScraperProvider
/// @brief Base SPI interface implemented by every scraper provider.
class IScraperProvider {
public:
    /// @brief Virtual destructor for polymorphic ownership.
    virtual ~IScraperProvider() = default;

    /// @brief Return canonical scraper slug (e.g. "tmdb", "imdb", "trakt").
    [[nodiscard]] virtual const ScraperId& id() const noexcept = 0;

    /// @brief Return human-readable display name.
    [[nodiscard]] virtual std::string_view displayName() const noexcept = 0;

    /// @brief Return canonical default API base URL used when ScraperConfig::baseUrl is empty.
    [[nodiscard]] virtual std::string_view defaultBaseUrl() const noexcept { return {}; }

    /// @brief Return supported scraper capabilities.
    [[nodiscard]] virtual ScraperCaps capabilities() const noexcept = 0;

    /// @brief Return declarative schema describing provider-specific configurable options.
    [[nodiscard]] virtual std::vector<ScraperOptionDef> configSchema() const = 0;

    /// @brief Apply runtime configuration (API key, base URL, language, provider options).
    /// @param[in] config Provider configuration.
    virtual void configure(const ScraperConfig& config) = 0;
};

/// @class IMetadataScraper
/// @brief SPI interface for searching and fetching Movie/TvShow metadata.
class IMetadataScraper : public virtual IScraperProvider {
public:
    /// @brief Search for candidate movies or TV shows matching query.
    /// @param[in] query Search parameters.
    /// @param[out] outResults Ranked search results.
    /// @return ScraperError::Ok on success.
    [[nodiscard]] virtual ScraperError search(const ScraperQuery& query,
                                              std::vector<SearchResult>& outResults) = 0;

    /// @brief Fetch detailed movie metadata by external ID.
    /// @param[in] extId External provider ID.
    /// @param[in] opts Runtime scrape options (language, cert/release country, field mask).
    /// @param[out] outMovie Populated movie entity on ScraperError::Ok.
    /// @return ScraperError::Ok on success.
    [[nodiscard]] virtual ScraperError fetchMovie(const tfm::media::ExternalId& extId,
                                                  const ScrapeOptions& opts,
                                                  tfm::media::Movie& outMovie) = 0;

    /// @brief Fetch detailed TV show metadata by external ID.
    /// @param[in] extId External provider ID.
    /// @param[in] opts Runtime scrape options (language, cert/release country, field mask).
    /// @param[out] outShow Populated TV show entity on ScraperError::Ok.
    /// @return ScraperError::Ok on success.
    [[nodiscard]] virtual ScraperError fetchTvShow(const tfm::media::ExternalId& extId,
                                                   const ScrapeOptions& opts,
                                                   tfm::media::TvShow& outShow) = 0;

    /// @brief Fetch remote alternate episode orderings (DVD, Absolute, Streaming, Digital).
    /// @param[in] extId External provider ID for the TV show.
    /// @param[in] opts Runtime scrape options (language, cert/release country, field mask).
    /// @param[out] outGroups Populated episode groups on ScraperError::Ok.
    /// @return ScraperError::Ok on success; ScraperError::NotSupported by default.
    [[nodiscard]] virtual ScraperError fetchEpisodeGroups(
        const tfm::media::ExternalId& extId,
        const ScrapeOptions& opts,
        std::vector<tfm::media::EpisodeGroup>& outGroups) {
        (void)extId;
        (void)opts;
        outGroups.clear();
        return ScraperError::NotSupported;
    }

    /// @brief Fetch collection (MovieSet) metadata, artwork, and member movie list.
    /// @param[in] extId External provider ID for the collection.
    /// @param[in] opts Runtime scrape options (language, cert/release country, field mask).
    /// @param[out] outResult Populated MovieSetResult on ScraperError::Ok.
    /// @return ScraperError::Ok on success; ScraperError::NotSupported by default.
    [[nodiscard]] virtual ScraperError fetchMovieSet(
        const tfm::media::ExternalId& extId,
        const ScrapeOptions& opts,
        MovieSetResult& outResult) {
        (void)extId;
        (void)opts;
        outResult = MovieSetResult{};
        return ScraperError::NotSupported;
    }
};

/// @class IMusicScraper
/// @brief SPI interface for searching and fetching Artist, Album, and Song metadata.
class IMusicScraper : public virtual IScraperProvider {
public:
    /// @brief Search for candidate artists, albums, or songs matching query.
    /// @param[in] query Search parameters (mediaKind = Artist/Album/Song).
    /// @param[out] outResults Ranked search results.
    /// @return ScraperError::Ok on success.
    [[nodiscard]] virtual ScraperError searchMusic(const ScraperQuery& query,
                                                   std::vector<SearchResult>& outResults) = 0;

    /// @brief Fetch detailed Artist metadata by external ID.
    [[nodiscard]] virtual ScraperError fetchArtist(const tfm::media::ExternalId& extId,
                                                   const ScrapeOptions& opts,
                                                   tfm::media::Artist& outArtist) = 0;

    /// @brief Fetch detailed Album metadata (including tracklist) by external ID.
    [[nodiscard]] virtual ScraperError fetchAlbum(const tfm::media::ExternalId& extId,
                                                  const ScrapeOptions& opts,
                                                  tfm::media::Album& outAlbum) = 0;

    /// @brief Fetch detailed Song metadata by external ID.
    [[nodiscard]] virtual ScraperError fetchSong(const tfm::media::ExternalId& extId,
                                                 const ScrapeOptions& opts,
                                                 tfm::media::Song& outSong) = 0;
};

/// @class IArtworkScraper
/// @brief SPI interface for fetching posters, fanart, banners, clearlogos, and discart.
class IArtworkScraper : public virtual IScraperProvider {
public:
    /// @brief Fetch artwork references for a movie or TV show.
    /// @param[in] extId External provider ID.
    /// @param[in] kind Movie or TvShow.
    /// @param[in] opts Runtime scrape options (language, cert/release country, field mask).
    /// @param[out] outArtwork Populated artwork list on ScraperError::Ok.
    /// @return ScraperError::Ok on success.
    [[nodiscard]] virtual ScraperError fetchArtwork(const tfm::media::ExternalId& extId,
                                                    ScraperMediaKind kind,
                                                    const ScrapeOptions& opts,
                                                    std::vector<tfm::media::ArtworkRef>& outArtwork) = 0;

    /// @brief Fetch rich artwork candidates with dimensions, language, likes, and preview URLs.
    /// @param[in] extId External provider ID.
    /// @param[in] kind Target media kind (Movie, TvShow, Artist, Album).
    /// @param[in] opts Runtime scrape options (language, cert/release country, field mask).
    /// @param[out] outCandidates Populated candidate list on ScraperError::Ok.
    /// @return ScraperError::Ok on success.
    [[nodiscard]] virtual ScraperError fetchArtworkCandidates(
        const tfm::media::ExternalId& extId,
        ScraperMediaKind kind,
        const ScrapeOptions& opts,
        std::vector<ArtworkCandidate>& outCandidates) {
        outCandidates.clear();
        std::vector<tfm::media::ArtworkRef> refs{};
        const ScraperError err{fetchArtwork(extId, kind, opts, refs)};
        if (err != ScraperError::Ok) {
            return err;
        }
        outCandidates.reserve(refs.size());
        for (const tfm::media::ArtworkRef& ref : refs) {
            ArtworkCandidate c{};
            c.url = ref.urlOrPath;
            c.previewUrl = ref.urlOrPath;
            c.kind = ref.kind;
            c.providerId = id();
            outCandidates.push_back(std::move(c));
        }
        return ScraperError::Ok;
    }
};

/// @class ISubtitleScraper
/// @brief SPI interface for searching and downloading subtitles from external repositories.
class ISubtitleScraper : public virtual IScraperProvider {
public:
    /// @brief Search subtitles for a legacy ScraperQuery.
    [[nodiscard]] virtual ScraperError searchSubtitles(const ScraperQuery& query,
                                                       std::vector<SubtitleResult>& outSubs) = 0;

    /// @brief Search subtitles using a rich VLsub-style SubtitleQuery (hash + title + S/E).
    [[nodiscard]] virtual ScraperError searchByQuery(const SubtitleQuery& query,
                                                     std::vector<SubtitleResult>& outSubs) {
        ScraperQuery legacy{};
        legacy.title = query.title;
        legacy.year = query.year;
        legacy.externalId = query.externalId;
        if (!query.languages.empty()) {
            legacy.options.language = query.languages[0U];
        }
        return searchSubtitles(legacy, outSubs);
    }

    /// @brief Download raw subtitle file bytes (UTF-8 text) for a selected SubtitleResult.
    /// @param[in] candidate Candidate returned by searchByQuery() / searchSubtitles().
    /// @param[out] outPayload Populated subtitle file contents on ScraperError::Ok.
    /// @param[out] outQuota Optional quota snapshot populated when provider reports quota.
    /// @return ScraperError::Ok on success, or an error status.
    [[nodiscard]] virtual ScraperError downloadSubtitle(
        const SubtitleResult& candidate,
        std::string& outPayload,
        SubtitleQuotaInfo* outQuota = nullptr) = 0;
};

/// @class ITrailerScraper
/// @brief SPI interface for fetching trailer links.
class ITrailerScraper : public virtual IScraperProvider {
public:
    /// @brief Fetch trailers for a movie or TV show.
    [[nodiscard]] virtual ScraperError fetchTrailers(const tfm::media::ExternalId& extId,
                                                     const ScrapeOptions& opts,
                                                     std::vector<TrailerResult>& outTrailers) = 0;

    /// @brief Fetch trailers for a specific media kind (Movie or TvShow).
    [[nodiscard]] virtual ScraperError fetchTrailersForKind(
        const tfm::media::ExternalId& extId,
        ScraperMediaKind kind,
        const ScrapeOptions& opts,
        std::vector<TrailerResult>& outTrailers) {
        (void)kind;
        return fetchTrailers(extId, opts, outTrailers);
    }
};

} // namespace tfm::scraper
