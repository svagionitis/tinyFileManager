/// @file MediaFilter.h
/// @brief Pure C++17 zero-heap faceted and missing-metadata filter engine for MediaCore entities.
#pragma once

#include <cstddef>
#include <cstdint>

#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "MediaEntities.h"
#include "MediaValueObjects.h"

namespace tfm::media {

/// @enum TriFilter
/// @brief Explicit tri-state filter facet (replaces ambiguous booleans).
enum class TriFilter : std::uint8_t {
    Any = 0U, ///< Do not filter on this facet.
    OnlyYes,  ///< Require facet to be present / true.
    OnlyNo    ///< Require facet to be missing / false.
};

/// @enum ResolutionFilter
/// @brief Video resolution tier filter.
enum class ResolutionFilter : std::uint8_t {
    Any = 0U, ///< Any resolution (including unprobed).
    Uhd4K,    ///< 4K / 8K (>= 3800w or >= 2100h).
    Qhd1440p, ///< 1440p tier.
    Fhd1080p, ///< 1080p tier.
    Hd720p,   ///< 720p tier.
    Sd        ///< Below 720p (576p, 480p, SD).
};

/// @enum HdrFilter
/// @brief Video dynamic range filter.
enum class HdrFilter : std::uint8_t {
    Any = 0U,   ///< Any dynamic range.
    AnyHdr,     ///< Any non-SDR HDR format (HDR10, HDR10+, HLG, DV).
    SdrOnly,    ///< Strictly SDR.
    Hdr10,      ///< HDR10 or HDR10+.
    Hlg,        ///< HLG.
    DolbyVision ///< Dolby Vision.
};

/// @struct MediaFilterCriteria
/// @brief Compound AND criteria across text, missing-metadata, technical, and duplicate facets.
struct MediaFilterCriteria final {
    std::string textQuery{};                             ///< ASCII case-insensitive substring match.
    TriFilter watched{TriFilter::Any};                   ///< Watched/unwatched filter.
    TriFilter hasNfo{TriFilter::Any};                    ///< NFO presence/missing filter.
    TriFilter hasArtwork{TriFilter::Any};                ///< Artwork presence/missing filter.
    TriFilter hasSubtitles{TriFilter::Any};              ///< Sidecar or embedded subtitle filter.
    TriFilter isDuplicate{TriFilter::Any};               ///< Duplicate membership filter.
    std::uint16_t minYear{0U};                           ///< Inclusive minimum year (0 = unbounded).
    std::uint16_t maxYear{0U};                           ///< Inclusive maximum year (0 = unbounded).
    ResolutionFilter resolution{ResolutionFilter::Any};  ///< Resolution tier filter.
    HdrFilter hdr{HdrFilter::Any};                       ///< Dynamic range filter.
    std::string videoCodec{};                            ///< Canonical video codec ("HEVC", "AVC", etc.).
    std::string audioCodec{};                            ///< Canonical audio codec ("Atmos", "TrueHD", etc.).
    TriFilter isLocked{TriFilter::Any};                  ///< `<lockdata>` filter.
    TriFilter is3D{TriFilter::Any};                      ///< Stereoscopic 3D filter.
    TriFilter isOffline{TriFilter::Any};                 ///< Offline / `*.disc` stub filter.
    std::string certification{};                         ///< MPAA / certification substring filter.
    std::string studio{};                                ///< Studio / network substring filter.
    MediaSource mediaSource{MediaSource::Unknown};       ///< MediaSource filter (Unknown = Any).
    MediaEdition edition{MediaEdition::None};            ///< MediaEdition filter (None = Any).
    std::string genre{};                                 ///< Genre substring filter.
    std::string tag{};                                   ///< Tag substring filter.
    std::uint64_t dataSourceId{0U};                      ///< DataSource ID filter (0 = Any).
    TriFilter hasTrailer{TriFilter::Any};                ///< Trailer URL or sidecar filter.
    TriFilter hasMovieSet{TriFilter::Any};               ///< Movie set membership filter (Movie-only).
    std::string movieSet{};                              ///< Movie set name substring filter (Movie-only).
    std::string excludeGenre{};                          ///< Excluded genre substring (!genre:).
    std::string excludeTag{};                            ///< Excluded tag substring (!tag:).
    float minRating{0.0F};                               ///< Inclusive minimum rating (0.0 = unbounded).
    float maxRating{0.0F};                               ///< Inclusive maximum rating (0.0 = unbounded).
    std::uint16_t minRuntime{0U};                        ///< Inclusive minimum runtime minutes (0 = unbounded).
    std::uint16_t maxRuntime{0U};                        ///< Inclusive maximum runtime minutes (0 = unbounded).
    std::string person{};                                ///< Cast, director, writer, or artist substring.
    std::string language{};                              ///< Spoken, audio, or subtitle language substring.
    std::string country{};                               ///< Production country substring.

    /// @brief Check whether no facet or text filter is active.
    [[nodiscard]] bool isDefault() const noexcept;
};

/// @struct MediaFacetSummary
/// @brief Zero-heap summary of missing-metadata and technical attributes for one entity.
struct MediaFacetSummary final {
    std::uint32_t width{0U};
    std::uint32_t height{0U};
    HdrFormat hdrFormat{HdrFormat::Sdr};
    std::string_view videoCodec{};
    std::string_view audioCodec{};
    bool hasAtmos{false};
    bool hasNfo{false};
    bool hasArtwork{false};
    bool hasSubtitles{false};
    bool hasTrailer{false};
    bool isDuplicate{false};
};

/// @struct FacetCounts
/// @brief Aggregate counts across a collection of media entities for UI/CLI facet badges.
struct FacetCounts final {
    std::size_t total{0U};
    std::size_t missingNfo{0U};
    std::size_t missingArtwork{0U};
    std::size_t missingSubtitles{0U};
    std::size_t missingTrailer{0U};
    std::size_t inMovieSet{0U};
    std::size_t unwatched{0U};
    std::size_t uhd4k{0U};
    std::size_t fhd1080p{0U};
    std::size_t duplicates{0U};
};

/// @struct MediaFacetOptions
/// @brief Sorted, deduplicated distinct facet values collected from a library for UI dropdowns.
struct MediaFacetOptions final {
    static constexpr std::size_t kMaxValuesPerFacet{512U};
    std::vector<std::string> genres{};
    std::vector<std::string> tags{};
    std::vector<std::string> certifications{};
    std::vector<std::string> studios{};
    std::vector<std::string> movieSets{};
};

/// @class MediaFilter
/// @brief Pure C++17 faceted filter evaluator, query DSL parser, and counter.
class MediaFilter final {
public:
    /// @brief Parse a resolution slug ("4k", "1440p", "1080p", "720p", "sd", "any") (zero-heap).
    /// @param[in] slug Input token.
    /// @param[out] outFilter Parsed ResolutionFilter on true.
    /// @return True if recognized.
    [[nodiscard]] static bool parseResFilter(std::string_view slug,
                                             ResolutionFilter& outFilter) noexcept;

    /// @brief Parse an HDR filter slug ("any", "hdr", "sdr", "hdr10", "hlg", "dv") (zero-heap).
    /// @param[in] slug Input token.
    /// @param[out] outFilter Parsed HdrFilter on true.
    /// @return True if recognized.
    [[nodiscard]] static bool parseHdrFilter(std::string_view slug,
                                             HdrFilter& outFilter) noexcept;

    /// @brief Extract a zero-heap MediaFacetSummary from a Movie entity.
    /// @param[in] movie Movie entity to inspect.
    /// @param[in] isDuplicate True if any file of this movie is in the duplicate set.
    /// @return Populated MediaFacetSummary.
    [[nodiscard]] static MediaFacetSummary summarizeMovie(const Movie& movie,
                                                          bool isDuplicate = false) noexcept;

    /// @brief Extract a zero-heap MediaFacetSummary from a TvShow entity.
    /// @param[in] show TvShow entity to inspect.
    /// @param[in] isDuplicate True if any episode file of this show is in the duplicate set.
    /// @return Populated MediaFacetSummary.
    [[nodiscard]] static MediaFacetSummary summarizeShow(const TvShow& show,
                                                         bool isDuplicate = false) noexcept;

    /// @brief Evaluate all criteria against a precomputed MediaFacetSummary (zero-heap).
    /// @param[in] summary Entity facet summary.
    /// @param[in] title Primary display title.
    /// @param[in] originalTitle Secondary/original title.
    /// @param[in] year Release year (0 if absent).
    /// @param[in] watched Watched state.
    /// @param[in] criteria Active filter criteria.
    /// @return True if entity satisfies every active criterion.
    [[nodiscard]] static bool matchesSummary(const MediaFacetSummary& summary,
                                             std::string_view title,
                                             std::string_view originalTitle,
                                             std::uint16_t year,
                                             bool watched,
                                             const MediaFilterCriteria& criteria) noexcept;

    /// @brief Evaluate criteria against a Movie entity (zero-heap).
    /// @param[in] movie Movie to test.
    /// @param[in] criteria Active filter criteria.
    /// @param[in] isDuplicate True if movie is flagged as duplicate.
    /// @return True if movie passes all active filters.
    [[nodiscard]] static bool matchesMovie(const Movie& movie,
                                           const MediaFilterCriteria& criteria,
                                           bool isDuplicate = false) noexcept;

    /// @brief Evaluate criteria against a TvShow entity (zero-heap).
    /// @param[in] show TvShow to test.
    /// @param[in] criteria Active filter criteria.
    /// @param[in] isDuplicate True if show is flagged as duplicate.
    /// @return True if show passes all active filters.
    [[nodiscard]] static bool matchesShow(const TvShow& show,
                                          const MediaFilterCriteria& criteria,
                                          bool isDuplicate = false) noexcept;

    /// @brief Evaluate criteria against a Song entity (zero-heap).
    /// @param[in] song Song to test.
    /// @param[in] criteria Active filter criteria.
    /// @param[in] isDuplicate True if song file is flagged as duplicate.
    /// @return True if song passes all active filters.
    [[nodiscard]] static bool matchesSong(const Song& song,
                                          const MediaFilterCriteria& criteria,
                                          bool isDuplicate = false) noexcept;

    /// @brief Check whether a Song file appears in dupPaths.
    /// @param[in] song Song entity.
    /// @param[in] dupPaths Set of duplicate relative or full paths.
    /// @return True if the attached audio file matches dupPaths.
    [[nodiscard]] static bool isSongDuplicate(const Song& song,
                                              const std::set<std::string>& dupPaths) noexcept;

    /// @brief Check whether any file belonging to a Movie appears in dupPaths.
    /// @param[in] movie Movie entity.
    /// @param[in] dupPaths Set of duplicate relative or full paths.
    /// @return True if any attached file matches dupPaths.
    [[nodiscard]] static bool isMovieDuplicate(const Movie& movie,
                                               const std::set<std::string>& dupPaths) noexcept;

    /// @brief Check whether any episode file belonging to a TvShow appears in dupPaths.
    /// @param[in] show TvShow entity.
    /// @param[in] dupPaths Set of duplicate relative or full paths.
    /// @return True if any attached file matches dupPaths.
    [[nodiscard]] static bool isShowDuplicate(const TvShow& show,
                                              const std::set<std::string>& dupPaths) noexcept;

    /// @brief Parse a compact filter DSL string (e.g. "missing:nfo res:4k year:2010..2024 dune").
    /// @param[in] expr Space-delimited query expression.
    /// @param[out] outCriteria Populated criteria (merged onto default criteria).
    static void parseQueryExpr(std::string_view expr, MediaFilterCriteria& outCriteria);

    /// @brief Compute aggregate FacetCounts across a list of Movie entities.
    /// @param[in] movies Movie list.
    /// @param[in] dupPaths Optional set of duplicate paths.
    /// @return Populated FacetCounts.
    [[nodiscard]] static FacetCounts computeMovieCounts(
        const std::vector<Movie>& movies,
        const std::set<std::string>& dupPaths = {});

    /// @brief Collect sorted, deduplicated distinct facet values from a Movie list.
    /// @param[in] movies Movie list to inspect.
    /// @return Populated MediaFacetOptions capped at kMaxValuesPerFacet per facet.
    [[nodiscard]] static MediaFacetOptions collectMovieFacets(
        const std::vector<Movie>& movies);

    /// @brief Collect sorted, deduplicated distinct facet values from a TvShow list.
    /// @param[in] shows TvShow list to inspect.
    /// @return Populated MediaFacetOptions capped at kMaxValuesPerFacet per facet.
    [[nodiscard]] static MediaFacetOptions collectShowFacets(
        const std::vector<TvShow>& shows);

    /// @brief Collect sorted, deduplicated distinct facet values from a Song list.
    /// @param[in] songs Song list to inspect.
    /// @return Populated MediaFacetOptions (genres, tags, studios=artists, movieSets=albums).
    [[nodiscard]] static MediaFacetOptions collectSongFacets(
        const std::vector<Song>& songs);
};

} // namespace tfm::media
