/// @file MediaValueObjects.h
/// @brief Strongly-typed value objects and enums for MediaCore domain entities.
#pragma once

#include <cstddef>
#include <cstdint>

#include <optional>
#include <string>
#include <string_view>

namespace tfm::media {

/// @enum ExternalProvider
/// @brief Canonical metadata/artwork provider identifier for cross-linking.
enum class ExternalProvider : std::uint8_t {
    Tmdb = 0U,   ///< The Movie Database (TMDb).
    Imdb,        ///< Internet Movie Database (IMDb).
    Tvdb,        ///< TheTVDB.
    Trakt,       ///< Trakt.tv.
    MusicBrainz, ///< MusicBrainz open music encyclopedia.
    Discogs,     ///< Discogs music database.
    Custom,      ///< User or third-party scraper provider.
    Ofdb,        ///< Online-Filmdatenbank (OFDb, German movies).
    AniDb,       ///< AniDB anime database.
    Mal,         ///< MyAnimeList (MAL / Jikan).
    MdbList,     ///< MdbList multi-source rating aggregator.
    Mpdb,        ///< MPDB.tv French/European movie database.
    TvMaze,      ///< TVMaze keyless TV show database.
    AniList,     ///< AniList GraphQL anime database.
    Itunes,      ///< Apple iTunes Search API (Movies/TV/Music).
    Deezer       ///< Deezer keyless music database.
};

/// @enum ArtworkKind
/// @brief Artwork asset categories matching Kodi/Jellyfin/tinyMediaManager conventions.
enum class ArtworkKind : std::uint8_t {
    Poster = 0U,  ///< Vertical cover poster.
    Fanart,       ///< Widescreen backdrop/fanart.
    Banner,       ///< Wide banner strip.
    ClearLogo,    ///< Transparent title logo.
    Thumb,        ///< Landscape episode, scene, or movie thumb.
    DiscArt,      ///< Optical disc artwork.
    ClearArt,     ///< Transparent character/scene artwork with logo.
    KeyArt,       ///< Textless vertical key art poster.
    CharacterArt, ///< Transparent character cutout artwork.
    ExtraFanart,  ///< Additional backdrop image (`extrafanart/`).
    ExtraThumbs,  ///< Additional scene thumbnail (`extrathumbs/`).
    SeasonPoster, ///< Season-level vertical poster.
    SeasonFanart, ///< Season-level backdrop/fanart.
    SeasonBanner, ///< Season-level wide banner.
    SeasonThumb   ///< Season-level landscape thumbnail.
};

/// @enum HdrFormat
/// @brief High Dynamic Range video transfer/metadata classification.
enum class HdrFormat : std::uint8_t {
    Sdr = 0U,    ///< Standard Dynamic Range (BT.709 / unspecified).
    Hdr10,       ///< SMPTE ST 2084 (PQ) static HDR10.
    Hdr10Plus,   ///< PQ with SMPTE ST 2094-40 dynamic metadata.
    Hlg,         ///< ARIB STD-B67 Hybrid Log-Gamma.
    DolbyVision  ///< Dolby Vision (dvcC / dvvC / Matroska BlockAdditionMapping).
};

/// @enum Stereo3DFormat
/// @brief Stereoscopic 3D video layout classification.
enum class Stereo3DFormat : std::uint8_t {
    None = 0U,       ///< Standard 2D video.
    Sbs,             ///< Side-by-Side (half or full SBS).
    Tab,             ///< Top-and-Bottom / Over-Under (TAB/OU).
    FrameSequential, ///< Frame-packed / alternating left-right frames.
    Anaglyph,        ///< Color-filtered anaglyph 3D.
    Mvc              ///< Blu-ray 3D H.264 Multiview Video Coding (MVC / SSIF).
};

/// @enum DiscFormat
/// @brief Optical disc directory or image container classification.
enum class DiscFormat : std::uint8_t {
    None = 0U, ///< Single standalone media file.
    Bdmv,      ///< Blu-ray Disc directory structure (BDMV/STREAM).
    VideoTs,   ///< DVD-Video directory structure (VIDEO_TS).
    IsoImage   ///< Optical disc image file (ISO 9660 / UDF).
};

/// @enum MediaSource
/// @brief Physical or digital release source classification for media entities.
enum class MediaSource : std::uint8_t {
    Unknown = 0U,
    BluRay,
    UhdBluRay,
    Dvd,
    WebDl,
    WebRip,
    Hdtv,
    Vhs,
    LaserDisc,
    Cam,
    DiscStub
};

/// @enum MediaEdition
/// @brief Special cut or release edition classification for movies.
enum class MediaEdition : std::uint8_t {
    None = 0U,
    DirectorsCut,
    Extended,
    Unrated,
    Theatrical,
    Imax,
    Remastered,
    SpecialEdition,
    UltimateEdition,
    CollectorsEdition,
    Custom
};

/// @enum DataSourceKind
/// @brief Media library type assigned to a configured root data source.
enum class DataSourceKind : std::uint8_t {
    GenericFiles = 0U, ///< General files (documents, archives, mixed).
    Movies,            ///< Movie library root.
    TvShows,           ///< TV series library root.
    Music              ///< Music library root (artists, albums, songs).
};

/// @class MediaId
/// @brief Strongly-typed non-zero local catalog identifier.
class MediaId final {
public:
    /// @brief Construct a MediaId (0 represents an unassigned/invalid ID).
    /// @param[in] raw Raw 64-bit identifier.
    explicit constexpr MediaId(std::uint64_t raw = 0U) noexcept : id_{raw} {}

    /// @brief Check whether this ID is assigned (non-zero).
    /// @return True if id != 0.
    [[nodiscard]] constexpr bool isValid() const noexcept { return id_ != 0U; }

    /// @brief Return raw 64-bit integer value.
    /// @return Identifier value.
    [[nodiscard]] constexpr std::uint64_t value() const noexcept { return id_; }

    /// @brief Equality comparison.
    [[nodiscard]] constexpr bool operator==(MediaId other) const noexcept { return id_ == other.id_; }

    /// @brief Inequality comparison.
    [[nodiscard]] constexpr bool operator!=(MediaId other) const noexcept { return id_ != other.id_; }

    /// @brief Ordering comparison.
    [[nodiscard]] constexpr bool operator<(MediaId other) const noexcept { return id_ < other.id_; }

private:
    std::uint64_t id_{0U};
};

/// @class ReleaseYear
/// @brief Strongly-typed, range-validated cinema/TV release year [1888, 2150].
class ReleaseYear final {
public:
    static constexpr std::uint16_t kMinYear{1888U};
    static constexpr std::uint16_t kMaxYear{2150U};

    /// @brief Construct a ReleaseYear if within [1888, 2150].
    /// @param[in] year Candidate release year.
    /// @return Populated ReleaseYear on success; std::nullopt if out of range.
    [[nodiscard]] static std::optional<ReleaseYear> create(std::uint16_t year) noexcept;

    /// @brief Return validated year value.
    /// @return Year integer in [1888, 2150].
    [[nodiscard]] constexpr std::uint16_t value() const noexcept { return year_; }

    /// @brief Equality comparison.
    [[nodiscard]] constexpr bool operator==(ReleaseYear other) const noexcept { return year_ == other.year_; }

private:
    explicit constexpr ReleaseYear(std::uint16_t year) noexcept : year_{year} {}

    std::uint16_t year_{0U};
};

/// @class RatingScore
/// @brief Strongly-typed finite rating score bounded within [0.0f, 10.0f].
class RatingScore final {
public:
    static constexpr float kMinScore{0.0F};
    static constexpr float kMaxScore{10.0F};

    /// @brief Construct a RatingScore if finite and within [0.0f, 10.0f].
    /// @param[in] score Candidate rating value.
    /// @return Populated RatingScore on success; std::nullopt if NaN, Inf, or out of range.
    [[nodiscard]] static std::optional<RatingScore> create(float score) noexcept;

    /// @brief Return validated rating value.
    /// @return Score in [0.0f, 10.0f].
    [[nodiscard]] constexpr float value() const noexcept { return score_; }

private:
    explicit constexpr RatingScore(float score) noexcept : score_{score} {}

    float score_{0.0F};
};

/// @class RuntimeMinutes
/// @brief Strongly-typed media runtime in minutes bounded within [0, 60000].
class RuntimeMinutes final {
public:
    static constexpr std::uint16_t kMaxMinutes{60000U};

    /// @brief Construct a RuntimeMinutes if within [0, 60000].
    /// @param[in] minutes Candidate runtime in minutes.
    /// @return Populated RuntimeMinutes on success; std::nullopt if out of range.
    [[nodiscard]] static std::optional<RuntimeMinutes> create(std::uint16_t minutes) noexcept;

    /// @brief Return validated runtime in minutes.
    /// @return Minutes count.
    [[nodiscard]] constexpr std::uint16_t value() const noexcept { return minutes_; }

private:
    explicit constexpr RuntimeMinutes(std::uint16_t minutes) noexcept : minutes_{minutes} {}

    std::uint16_t minutes_{0U};
};

/// @class RuntimeSeconds
/// @brief Strongly-typed media runtime in seconds bounded within [0, 3600000] (1000 hours).
class RuntimeSeconds final {
public:
    static constexpr std::uint32_t kMaxSeconds{3600000U};
    static constexpr std::uint16_t kMaxMinutes{60000U};

    /// @brief Construct a RuntimeSeconds if within [0, 3600000].
    /// @param[in] seconds Candidate runtime in seconds.
    /// @return Populated RuntimeSeconds on success; std::nullopt if out of range.
    [[nodiscard]] static std::optional<RuntimeSeconds> create(std::uint32_t seconds) noexcept;

    /// @brief Construct a RuntimeSeconds from integer minutes (minutes * 60).
    /// @param[in] minutes Candidate runtime in minutes.
    /// @return Populated RuntimeSeconds on success; std::nullopt if > 60000.
    [[nodiscard]] static std::optional<RuntimeSeconds> fromMinutes(std::uint16_t minutes) noexcept;

    /// @brief Return validated runtime in seconds.
    /// @return Seconds count.
    [[nodiscard]] constexpr std::uint32_t value() const noexcept { return seconds_; }

    /// @brief Convert to nearest rounded integer minutes for external NFO/filter boundaries.
    /// @return Rounded minutes count.
    [[nodiscard]] constexpr std::uint16_t toMinutes() const noexcept {
        return static_cast<std::uint16_t>((seconds_ + 30U) / 60U);
    }

private:
    explicit constexpr RuntimeSeconds(std::uint32_t seconds) noexcept : seconds_{seconds} {}

    std::uint32_t seconds_{0U};
};

/// @brief Format duration in seconds as "hh:mm:ss" into caller buffer without heap allocation.
/// @param[in] seconds Total duration in seconds.
/// @param[out] outBuf Destination character buffer (null-terminated on success).
/// @param[in] bufSize Capacity of outBuf in bytes.
/// @return Number of characters written (excluding NUL), or 0 if outBuf is null or too small.
[[nodiscard]] std::size_t formatDurationHms(std::uint32_t seconds,
                                            char* outBuf,
                                            std::size_t bufSize) noexcept;

/// @brief Format duration in seconds as an "hh:mm:ss" string.
/// @param[in] seconds Total duration in seconds.
/// @return Formatted "hh:mm:ss" string (hours expand beyond 2 digits when >= 100h).
[[nodiscard]] std::string formatHms(std::uint32_t seconds);

/// @class TrackNumber
/// @brief Strongly-typed positive song track number bounded within [1, 9999].
class TrackNumber final {
public:
    static constexpr std::uint16_t kMinTrack{1U};
    static constexpr std::uint16_t kMaxTrack{9999U};

    /// @brief Construct a TrackNumber if within [1, 9999].
    /// @param[in] track Candidate 1-based track number.
    /// @return Populated TrackNumber on success; std::nullopt if out of range.
    [[nodiscard]] static std::optional<TrackNumber> create(std::uint16_t track) noexcept;

    /// @brief Return validated track number.
    [[nodiscard]] constexpr std::uint16_t value() const noexcept { return track_; }

    /// @brief Equality comparison.
    [[nodiscard]] constexpr bool operator==(TrackNumber other) const noexcept { return track_ == other.track_; }

    /// @brief Ordering comparison.
    [[nodiscard]] constexpr bool operator<(TrackNumber other) const noexcept { return track_ < other.track_; }

private:
    explicit constexpr TrackNumber(std::uint16_t track) noexcept : track_{track} {}

    std::uint16_t track_{0U};
};

/// @class DiscNumber
/// @brief Strongly-typed positive album disc number bounded within [1, 999].
class DiscNumber final {
public:
    static constexpr std::uint16_t kMinDisc{1U};
    static constexpr std::uint16_t kMaxDisc{999U};

    /// @brief Construct a DiscNumber if within [1, 999].
    /// @param[in] disc Candidate 1-based disc number.
    /// @return Populated DiscNumber on success; std::nullopt if out of range.
    [[nodiscard]] static std::optional<DiscNumber> create(std::uint16_t disc) noexcept;

    /// @brief Return validated disc number.
    [[nodiscard]] constexpr std::uint16_t value() const noexcept { return disc_; }

    /// @brief Equality comparison.
    [[nodiscard]] constexpr bool operator==(DiscNumber other) const noexcept { return disc_ == other.disc_; }

    /// @brief Ordering comparison.
    [[nodiscard]] constexpr bool operator<(DiscNumber other) const noexcept { return disc_ < other.disc_; }

private:
    explicit constexpr DiscNumber(std::uint16_t disc) noexcept : disc_{disc} {}

    std::uint16_t disc_{0U};
};

/// @struct ExternalId
/// @brief External provider identifier pair (e.g. TMDb "603", IMDb "tt0133093").
struct ExternalId final {
    std::string id{};                                       ///< Provider-specific identifier string.
    ExternalProvider provider{ExternalProvider::Custom};    ///< Provider kind.
    bool isDefault{false};                                  ///< True if primary ID in NFO.
};

/// @brief Convert ExternalProvider enum to canonical lowercase ASCII slug.
/// @param[in] provider Provider enumerator.
/// @return Static ASCII view ("tmdb", "imdb", "tvdb", "trakt", "custom").
[[nodiscard]] std::string_view providerSlug(ExternalProvider provider) noexcept;

/// @brief Parse a provider slug (ASCII case-insensitive) into ExternalProvider.
/// @param[in] slug Provider slug string.
/// @return Matching ExternalProvider (falls back to ExternalProvider::Custom).
[[nodiscard]] ExternalProvider parseProvider(std::string_view slug) noexcept;

/// @brief Convert HdrFormat enum to canonical lowercase ASCII slug.
/// @param[in] fmt HDR format enumerator.
/// @return Static ASCII view ("sdr", "hdr10", "hdr10+", "hlg", "dv").
[[nodiscard]] std::string_view hdrFormatSlug(HdrFormat fmt) noexcept;

/// @brief Parse an HDR slug (ASCII case-insensitive) into HdrFormat.
/// @param[in] slug HDR slug string.
/// @return Matching HdrFormat (defaults to HdrFormat::Sdr).
[[nodiscard]] HdrFormat parseHdrFormat(std::string_view slug) noexcept;

/// @brief Convert MediaSource enum to canonical lowercase ASCII slug (zero-heap).
[[nodiscard]] std::string_view mediaSourceSlug(MediaSource src) noexcept;

/// @brief Parse a MediaSource slug case-insensitively (zero-heap).
[[nodiscard]] MediaSource parseMediaSource(std::string_view slug) noexcept;

/// @brief Convert MediaEdition enum to canonical lowercase ASCII slug (zero-heap).
[[nodiscard]] std::string_view mediaEditionSlug(MediaEdition ed) noexcept;

/// @brief Parse a MediaEdition slug case-insensitively (zero-heap).
[[nodiscard]] MediaEdition parseMediaEdition(std::string_view slug) noexcept;

/// @brief Validate an ISO-8601 calendar date `YYYY-MM-DD` (year 1888..2150, zero-heap).
[[nodiscard]] bool isValidIsoDate(std::string_view text) noexcept;

} // namespace tfm::media
