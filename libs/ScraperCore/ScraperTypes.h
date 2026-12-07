/// @file ScraperTypes.h
/// @brief Error codes, capability flags, query structs, and result records for ScraperCore.
#pragma once

#include <cstdint>

#include <optional>
#include <string>
#include <vector>

#include "MediaValueObjects.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

/// @enum ScraperError
/// @brief Status codes returned by scraper provider operations.
enum class ScraperError : std::uint8_t {
    Ok = 0U,        ///< Request succeeded and payload parsed cleanly.
    NetworkError,   ///< Transport failure or HTTP 5xx error.
    RateLimited,    ///< Provider returned HTTP 429 or local rate limiter rejected call.
    Unauthorized,   ///< Missing or rejected API key (HTTP 401/403).
    NotFound,       ///< Requested media or search query yielded no match (HTTP 404).
    ParseError,     ///< Upstream JSON/HTML payload was malformed or incompatible.
    InvalidConfig,  ///< Required provider configuration missing.
    Canceled        ///< Cooperative cancellation requested.
};

/// @enum ScraperMediaKind
/// @brief Media type targeted by a scraper query.
enum class ScraperMediaKind : std::uint8_t {
    Movie = 0U,
    TvShow,
    Episode,
    Artist,
    Album,
    Song
};

/// @struct ScraperCaps
/// @brief Capability flags advertised by an IScraperProvider.
struct ScraperCaps final {
    bool metadata{false};   ///< Supports IMetadataScraper (movies/TV).
    bool music{false};      ///< Supports IMusicScraper (artists/albums/songs).
    bool artwork{false};    ///< Supports IArtworkScraper.
    bool subtitles{false};  ///< Supports ISubtitleScraper.
    bool trailers{false};   ///< Supports ITrailerScraper.
};

/// @struct ScraperConfig
/// @brief Per-provider runtime configuration.
struct ScraperConfig final {
    ApiKey apiKey{};                                       ///< Provider API key / client ID.
    std::string baseUrl{};                                 ///< Optional custom base URL override.
    LanguageCode language{LanguageCode::english()};        ///< Preferred metadata language.
    std::uint32_t timeoutMs{10000U};                       ///< HTTP timeout in milliseconds.
};

/// @struct ScraperQuery
/// @brief Input query passed to IMetadataScraper::search().
struct ScraperQuery final {
    std::string title{};                                   ///< Media title to search.
    std::optional<tfm::media::ReleaseYear> year{};         ///< Optional release year filter.
    std::optional<tfm::media::ExternalId> externalId{};    ///< Optional known external ID.
    LanguageCode language{LanguageCode::english()};        ///< Preferred language.
    ScraperMediaKind mediaKind{ScraperMediaKind::Movie};   ///< Target media kind.
};

/// @struct SearchResult
/// @brief Ranked candidate returned by IMetadataScraper::search().
struct SearchResult final {
    std::string title{};                                   ///< Candidate display title.
    std::string originalTitle{};                           ///< Original title.
    std::string overview{};                                ///< Short synopsis.
    std::string posterUrl{};                               ///< Thumbnail/poster URL.
    tfm::media::ExternalId externalId{};                   ///< Provider-specific ID.
    std::optional<tfm::media::ReleaseYear> year{};         ///< Release year if known.
    std::optional<MatchScore> score{};                     ///< Confidence score in [0.0, 1.0].
    std::optional<ScraperId> providerId{};                 ///< Originating scraper slug.
};

/// @struct SubtitleResult
/// @brief Candidate subtitle returned by ISubtitleScraper::searchSubtitles().
struct SubtitleResult final {
    std::string downloadUrl{};                             ///< Subtitle download URL.
    std::string releaseName{};                             ///< Matched release label.
    LanguageCode language{LanguageCode::english()};        ///< Subtitle language.
};

/// @struct TrailerResult
/// @brief Candidate trailer returned by ITrailerScraper::fetchTrailers().
struct TrailerResult final {
    std::string name{};                                    ///< Trailer title.
    std::string url{};                                     ///< Video URL (e.g. YouTube).
    std::string quality{};                                 ///< Resolution label (e.g. "1080p").
};

} // namespace tfm::scraper
