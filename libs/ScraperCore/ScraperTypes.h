/// @file ScraperTypes.h
/// @brief Error codes, capability flags, query structs, and result records for ScraperCore.
#pragma once

#include <cstdint>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "ScraperConfigSchema.h"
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
    Canceled,       ///< Cooperative cancellation requested.
    NotSupported    ///< Provider does not implement this optional endpoint.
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
    std::string providerId{};                                         ///< Matches IScraperProvider::id().
    ApiKey apiKey{};                                                  ///< Provider API key / client ID.
    std::string baseUrl{};                                            ///< Optional custom base URL override.
    bool allowPrivateBaseUrl{false};                                  ///< Opt-in for loopback/private baseUrl targets.
    std::uint32_t timeoutMs{10000U};                                  ///< HTTP timeout in milliseconds.
    std::map<std::string, ScraperOptionValue, std::less<>> options{}; ///< Provider-specific typed options.

    /// @brief Read a Bool option value (zero-heap, noexcept).
    [[nodiscard]] bool getBool(std::string_view key, bool fallback = false) const noexcept {
        const auto it{options.find(key)};
        if ((it == options.end()) || (it->second.type != ScraperOptionType::Bool)) {
            return fallback;
        }
        return it->second.boolValue;
    }

    /// @brief Read an Int option value (zero-heap, noexcept).
    [[nodiscard]] std::int64_t getInt(std::string_view key, std::int64_t fallback = 0) const noexcept {
        const auto it{options.find(key)};
        if ((it == options.end()) || (it->second.type != ScraperOptionType::Int)) {
            return fallback;
        }
        return it->second.intValue;
    }

    /// @brief Read a Text, Secret, or Select option value (zero-heap, noexcept).
    [[nodiscard]] std::string_view getString(std::string_view key,
                                             std::string_view fallback = {}) const noexcept {
        const auto it{options.find(key)};
        if (it == options.end()) {
            return fallback;
        }
        const ScraperOptionType t{it->second.type};
        if ((t != ScraperOptionType::Text) &&
            (t != ScraperOptionType::Secret) &&
            (t != ScraperOptionType::Select)) {
            return fallback;
        }
        return it->second.textValue;
    }

    /// @brief Read a MultiSelect option value pointer, or nullptr if absent/wrong type (zero-heap, noexcept).
    [[nodiscard]] const std::vector<std::string>* getList(std::string_view key) const noexcept {
        const auto it{options.find(key)};
        if ((it == options.end()) || (it->second.type != ScraperOptionType::MultiSelect)) {
            return nullptr;
        }
        return &it->second.listValue;
    }
};

/// @struct ScrapeOptions
/// @brief Runtime per-request scraping options shared across scraper providers.
struct ScrapeOptions final {
    LanguageCode language{LanguageCode::english()};    ///< Preferred metadata language.
    std::string certificationCountry{"US"};            ///< ISO 3166-1 alpha-2 cert country.
    std::string releaseDateCountry{};                  ///< Optional release-date country override.
    std::uint64_t fieldMask{0x7FFFFFFFULL};            ///< Explicit field enable bitmask.

    /// @brief Construct default ScrapeOptions with the given language.
    [[nodiscard]] static ScrapeOptions withLanguage(LanguageCode lang) {
        ScrapeOptions opts{};
        opts.language = lang;
        return opts;
    }
};

/// @struct ScraperQuery
/// @brief Input query passed to IMetadataScraper::search().
struct ScraperQuery final {
    std::string title{};                                   ///< Media title to search.
    std::optional<tfm::media::ReleaseYear> year{};         ///< Optional release year filter.
    std::optional<tfm::media::ExternalId> externalId{};    ///< Optional known external ID.
    ScrapeOptions options{};                               ///< Runtime per-request scrape options.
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

/// @enum SubtitleSearchMode
/// @brief VLsub-inspired search strategy for subtitle providers.
enum class SubtitleSearchMode : std::uint8_t {
    HashThenName = 0U, ///< Try exact 64-bit moviehash first, then fall back to title/S/E.
    HashOnly,          ///< Query strictly by 64-bit moviehash.
    NameOnly           ///< Query strictly by title/year/season/episode/externalId.
};

/// @enum HearingImpairedPolicy
/// @brief Filter policy for Hearing Impaired (HI) subtitle tracks.
enum class HearingImpairedPolicy : std::uint8_t {
    Include = 0U, ///< Include both standard and HI subtitles.
    Exclude,      ///< Exclude HI subtitles.
    Only          ///< Return HI subtitles only.
};

/// @enum SubtitleCollisionPolicy
/// @brief Sidecar save behavior when `<stem>.<lang>.srt` already exists.
enum class SubtitleCollisionPolicy : std::uint8_t {
    SkipExisting = 0U, ///< Do not overwrite existing sidecar (safe default).
    Overwrite,         ///< Atomically replace existing sidecar.
    AppendIndex        ///< Save as `<stem>.<lang>.1.srt`, `.2.srt`, etc.
};

/// @enum HiSuffixPolicy
/// @brief Controls whether `.hi` is appended before `.srt` for Hearing Impaired tracks.
enum class HiSuffixPolicy : std::uint8_t {
    OmitHi = 0U, ///< Save as `<stem>.<lang>.srt`.
    AppendHi     ///< Save HI tracks as `<stem>.<lang>.hi.srt`.
};

/// @struct SubtitleQuery
/// @brief Rich VLsub-style subtitle search request supporting hash, title, and S/E matching.
struct SubtitleQuery final {
    std::string movieHash{};                                     ///< Optional 16-char OpenSubtitles hash.
    std::uint64_t movieByteSize{0U};                             ///< Video file size in bytes.
    std::string title{};                                         ///< Movie title or TV show name.
    std::optional<tfm::media::ReleaseYear> year{};               ///< Optional release year.
    std::uint16_t seasonNumber{0U};                              ///< TV season (0 if movie).
    std::uint16_t episodeNumber{0U};                             ///< TV episode (0 if movie).
    std::optional<tfm::media::ExternalId> externalId{};          ///< Optional IMDb/TMDb ID.
    std::vector<LanguageCode> languages{LanguageCode::english()}; ///< Target ISO languages.
    SubtitleSearchMode searchMode{SubtitleSearchMode::HashThenName};
    HearingImpairedPolicy hiPolicy{HearingImpairedPolicy::Include};
};

/// @struct SubtitleQuotaInfo
/// @brief Provider download quota metadata returned by OpenSubtitles /download.
struct SubtitleQuotaInfo final {
    std::uint32_t remaining{0U}; ///< Remaining daily downloads for the API key.
    std::string resetTimeUtc{};  ///< Provider quota reset timestamp (UTC string).
};

/// @struct SubtitleResult
/// @brief Candidate subtitle returned by ISubtitleScraper.
struct SubtitleResult final {
    std::string downloadUrl{};                             ///< Direct or resolved download URL.
    std::string releaseName{};                             ///< Matched release label.
    LanguageCode language{LanguageCode::english()};        ///< Subtitle language.
    std::uint64_t fileId{0U};                              ///< Provider file ID (OpenSubtitles v1).
    std::string fileName{};                                ///< Original subtitle filename.
    std::string format{"srt"};                             ///< File extension (e.g. "srt").
    std::uint32_t downloadCount{0U};                       ///< Provider download popularity count.
    float fps{0.0F};                                       ///< Subtitle frame rate (0 if unknown).
    float rating{0.0F};                                    ///< User rating score.
    bool hashMatched{false};                               ///< True when exact moviehash matched.
    bool hearingImpaired{false};                           ///< True for HI/SDH tracks.
    bool aiTranslated{false};                              ///< True for AI/machine translations.
    bool trustedUploader{false};                           ///< True when from trusted uploader.
    std::optional<ScraperId> providerId{};                 ///< Originating scraper slug.
};

/// @enum ArtworkCollisionPolicy
/// @brief Sidecar save behavior when a target artwork or trailer file already exists.
enum class ArtworkCollisionPolicy : std::uint8_t {
    SkipExisting = 0U, ///< Do not overwrite existing file (safe default).
    Overwrite,         ///< Atomically replace existing file.
    AppendIndex        ///< Save as `<stem>-1.<ext>`, `<stem>-2.<ext>`, etc.
};

/// @enum TrailerSaveMode
/// @brief Strategy for persisting a selected trailer candidate locally.
enum class TrailerSaveMode : std::uint8_t {
    StrmLink = 0U,  ///< Save Kodi-compatible `<stem>-trailer.strm` pointer (zero deps).
    DirectDownload, ///< Download direct HTTP(S) media stream (<= 64 MiB).
    ExternalYtDlp   ///< Invoke external `yt-dlp` via ProcessPipe (argv-only).
};

/// @struct ArtworkCandidate
/// @brief Rich artwork candidate returned by IArtworkScraper::fetchArtworkCandidates().
struct ArtworkCandidate final {
    std::string url{};                                                 ///< Full-resolution URL.
    std::string previewUrl{};                                          ///< Smaller preview URL.
    tfm::media::ArtworkKind kind{tfm::media::ArtworkKind::Poster};     ///< Artwork category.
    std::string language{};                                            ///< Lowercase ISO-639-1 ("" = textless).
    std::uint32_t width{0U};                                           ///< Width in pixels (0 if unknown).
    std::uint32_t height{0U};                                          ///< Height in pixels (0 if unknown).
    std::uint32_t likes{0U};                                           ///< Likes or vote count.
    float voteAverage{0.0F};                                           ///< Provider score [0.0, 10.0].
    std::optional<ScraperId> providerId{};                             ///< Originating scraper slug.
};

/// @struct TrailerResult
/// @brief Candidate trailer returned by ITrailerScraper::fetchTrailers().
struct TrailerResult final {
    std::string name{};                                    ///< Trailer title.
    std::string url{};                                     ///< Video URL (e.g. YouTube).
    std::string quality{};                                 ///< Resolution label (e.g. "1080p").
    std::string site{};                                    ///< Hosting site ("YouTube", "Vimeo", "Direct").
    std::string language{};                                ///< Lowercase ISO-639-1 language code.
    bool official{false};                                  ///< True if marked official by provider.
    std::optional<ScraperId> providerId{};                 ///< Originating scraper slug.
};

/// @struct MovieSetResult
/// @brief Collection metadata plus member movies returned by IMetadataScraper::fetchMovieSet().
struct MovieSetResult final {
    tfm::media::MovieSet set{};            ///< Collection name, overview, IDs, and artwork.
    std::vector<tfm::media::Movie> movies{}; ///< Sorted member movies from collection parts[].
};

} // namespace tfm::scraper
