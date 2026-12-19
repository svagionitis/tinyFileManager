/// @file MediaEntities.h
/// @brief Core media catalog entities (DataSource, Movie, MovieSet, TvShow, Episode, GenericFile).
#pragma once

#include <cstdint>

#include <optional>
#include <string>
#include <vector>

#include "FileValueObjects.h"
#include "MediaValueObjects.h"

namespace tfm::media {

/// @struct AudioStreamInfo
/// @brief Single embedded audio track metadata extracted by IMediaProbe.
struct AudioStreamInfo final {
    std::string codec{};              ///< Raw or normalized audio codec (e.g. "A_TRUEHD", "ec-3").
    std::string language{};           ///< Normalized lowercase ISO 639-2/BCP-47 language code.
    std::string title{};              ///< Optional track title (sanitized, bounded).
    std::uint32_t sampleRateHz{0U};   ///< Audio sample rate in Hz (e.g. 48000).
    std::uint32_t bitrateKbps{0U};    ///< Audio bitrate in kbps if known.
    std::uint8_t channels{0U};        ///< Channel count (e.g. 2, 6, 8).
    bool isDefault{false};            ///< True if flagged as default track.
    bool isForced{false};             ///< True if flagged as forced track.
    bool hasAtmos{false};             ///< True if Dolby Atmos / JOC extension detected.
};

/// @struct SubtitleStreamInfo
/// @brief Single embedded subtitle track metadata extracted by IMediaProbe.
struct SubtitleStreamInfo final {
    std::string codec{};              ///< Subtitle codec (e.g. "S_TEXT/UTF8", "S_HDMV/PGS", "tx3g").
    std::string language{};           ///< Normalized lowercase ISO 639-2/BCP-47 language code.
    std::string title{};              ///< Optional track title (sanitized, bounded).
    bool isDefault{false};            ///< True if flagged as default track.
    bool isForced{false};             ///< True if flagged as forced track.
    bool isHearingImpaired{false};    ///< True if SDH / CC / hearing-impaired flag or title.
};

/// @struct TechInfo
/// @brief Technical container and stream metadata extracted by IMediaProbe.
struct TechInfo final {
    std::uint64_t durationMs{0U};                     ///< Total duration in milliseconds.
    std::string container{};                          ///< Container format (e.g. "mp4", "mkv").
    std::string videoCodec{};                         ///< Video codec identifier (e.g. "V_MPEG4/ISO/AVC", "avc1").
    std::string audioCodec{};                         ///< Primary audio codec identifier.
    std::uint32_t width{0U};                          ///< Video pixel width.
    std::uint32_t height{0U};                         ///< Video pixel height.
    std::uint32_t sampleRateHz{0U};                   ///< Audio sample rate in Hz (e.g. 44100, 48000).
    std::uint32_t bitrateKbps{0U};                    ///< Audio bitrate in kbps (e.g. 320).
    std::uint8_t audioChannels{0U};                   ///< Primary audio channel count.
    std::uint8_t videoBitDepth{0U};                   ///< Video bit depth (8, 10, 12; 0 if unknown).
    HdrFormat hdrFormat{HdrFormat::Sdr};              ///< Video dynamic range / HDR classification.
    double frameRateFps{0.0};                         ///< Video frame rate in FPS (0.0 if unknown).
    std::uint32_t overallBitrateKbps{0U};             ///< Overall container bitrate in kbps (0 if unknown).
    double aspectRatio{0.0};                          ///< Display aspect ratio DAR (0.0 if unknown).
    Stereo3DFormat stereo3D{Stereo3DFormat::None};    ///< Stereoscopic 3D format classification.
    DiscFormat discFormat{DiscFormat::None};          ///< Optical disc format (BDMV/VIDEO_TS/ISO).
    std::string discMainStream{};                     ///< Resolved main stream path for disc folders.
    std::vector<AudioStreamInfo> audioStreams{};      ///< Embedded audio tracks in container order.
    std::vector<SubtitleStreamInfo> subtitleStreams{}; ///< Embedded subtitle tracks in container order.
};

/// @struct MediaFile
/// @brief Physical file record linked to a media or generic catalog entity.
struct MediaFile final {
    std::string relativePath{};                             ///< Root-relative normalized path.
    tfm::file::ContentHash hash{};                          ///< SHA-256 content digest (optional).
    tfm::file::FileSize size{};                             ///< File size in bytes.
    tfm::file::FileTimestamp mtime{};                       ///< Last modification UTC epoch ms.
    TechInfo tech{};                                        ///< Probed technical metadata.
    tfm::file::MediaFileKind kind{tfm::file::MediaFileKind::Other}; ///< File classification.
};

/// @struct Person
/// @brief Cast or crew credit entry.
struct Person final {
    std::string name{};     ///< Person display name.
    std::string role{};     ///< Character name or crew role.
    std::string thumbUrl{}; ///< Optional headshot URL or relative path.
};

/// @struct RatingEntry
/// @brief Provider-attributed rating entry with optional vote count.
struct RatingEntry final {
    std::string source{};                         ///< Provider slug (e.g. "imdb", "tmdb").
    std::uint32_t votes{0U};                      ///< Number of votes.
    std::optional<RatingScore> score{};           ///< Validated rating in [0.0f, 10.0f].
    bool isDefault{false};                        ///< True if primary display rating.
};

/// @struct ArtworkRef
/// @brief Reference to a local or remote artwork asset.
struct ArtworkRef final {
    std::string urlOrPath{};                      ///< Remote URL or root-relative local path.
    ArtworkKind kind{ArtworkKind::Poster};        ///< Artwork category.
};

/// @struct DataSource
/// @brief Configured library root directory and scan/sync metadata.
struct DataSource final {
    MediaId id{};                                       ///< Local catalog identifier.
    std::string name{};                                 ///< User-assigned source label.
    std::string rootPath{};                             ///< OS-normalized root directory path.
    DataSourceKind kind{DataSourceKind::GenericFiles};  ///< Library kind.
};

/// @struct MovieSet
/// @brief Named collection grouping related movies (e.g. "The Matrix Collection").
struct MovieSet final {
    MediaId id{};                         ///< Local catalog identifier.
    std::string name{};                   ///< Collection title.
    std::string overview{};               ///< Collection synopsis.
    std::vector<ExternalId> externalIds{}; ///< External provider identifiers.
    std::vector<ArtworkRef> artwork{};    ///< Collection posters/fanart.
};

/// @struct Movie
/// @brief Complete movie metadata and associated media files.
struct Movie final {
    MediaId id{};                               ///< Local catalog identifier.
    MediaId sourceId{};                         ///< Owning DataSource ID.
    MediaId setId{};                            ///< Optional MovieSet ID (invalid if none).
    std::string title{};                        ///< Display title.
    std::string originalTitle{};                ///< Original-language title.
    std::string sortTitle{};                    ///< Sort key title.
    std::string tagline{};                      ///< Short tagline.
    std::string plot{};                         ///< Full plot synopsis.
    std::string setName{};                      ///< Movie set name (from NFO <set><name>).
    std::optional<ReleaseYear> year{};          ///< Validated release year.
    std::optional<RuntimeMinutes> runtime{};    ///< Validated runtime in minutes.
    std::vector<RatingEntry> ratings{};         ///< Multi-provider ratings.
    std::vector<ExternalId> externalIds{};      ///< TMDb, IMDb, Trakt IDs.
    std::vector<std::string> genres{};          ///< Genre labels.
    std::vector<std::string> tags{};            ///< Custom user tags.
    std::vector<std::string> directors{};       ///< Director names.
    std::vector<Person> cast{};                 ///< Ordered cast credits.
    std::vector<ArtworkRef> artwork{};          ///< Associated artwork references.
    std::vector<MediaFile> files{};             ///< Primary video + sidecars.
    std::string certification{};                ///< MPAA / FSK / BBFC rating (e.g. "PG-13").
    std::vector<std::string> studios{};         ///< Production studios / distributors.
    std::vector<std::string> countries{};       ///< Production countries.
    std::vector<std::string> spokenLanguages{}; ///< Spoken languages.
    std::string premiered{};                    ///< Premiere / release date (YYYY-MM-DD).
    std::string dateAdded{};                    ///< Catalog date added (YYYY-MM-DD[ HH:MM:SS]).
    MediaEdition edition{MediaEdition::None};   ///< Release cut / edition classification.
    std::string customEdition{};                ///< Custom edition label when edition == Custom.
    MediaSource mediaSource{MediaSource::Unknown}; ///< Physical/digital media source.
    std::vector<std::string> writers{};         ///< Screenplay / writing credits.
    std::vector<std::string> producers{};       ///< Producer credits.
    std::string trailerUrl{};                   ///< Primary trailer URL or plugin URI.
    std::uint16_t top250{0U};                   ///< IMDb Top 250 rank (0 = unranked, 1..250).
    std::string note{};                         ///< Personal user note.
    std::uint32_t playCount{0U};                ///< Number of times watched.
    bool watched{false};                        ///< Watched flag.
    bool lockData{false};                       ///< Prevent automated scrape overwrites (<lockdata>).
    bool is3D{false};                           ///< Stereoscopic 3D release flag.
    bool isOffline{false};                      ///< True for offline / *.disc stub entries.
};

/// @struct Episode
/// @brief Single TV series episode metadata record.
struct Episode final {
    MediaId id{};                               ///< Local catalog identifier.
    MediaId showId{};                           ///< Owning TvShow ID.
    std::string title{};                        ///< Episode title.
    std::string aired{};                        ///< Air date (YYYY-MM-DD).
    std::string plot{};                         ///< Episode synopsis.
    std::optional<RatingScore> rating{};        ///< Episode rating.
    std::vector<ExternalId> externalIds{};      ///< External IDs.
    std::vector<MediaFile> files{};             ///< Primary video + sidecars.
    std::vector<std::string> directors{};       ///< Episode directors.
    std::vector<std::string> writers{};         ///< Episode writers / credits.
    std::string dateAdded{};                    ///< Catalog date added.
    MediaSource mediaSource{MediaSource::Unknown}; ///< Episode media source.
    std::uint16_t seasonNumber{0U};             ///< Season number (0 = Specials).
    std::uint16_t episodeNumber{0U};            ///< Episode number.
    bool watched{false};                        ///< Watched flag.
    bool lockData{false};                       ///< Prevent automated scrape overwrites.
};

/// @struct Season
/// @brief TV series season container grouping episodes and season artwork.
struct Season final {
    std::uint16_t seasonNumber{0U};             ///< Season number.
    std::string name{};                         ///< Optional season title.
    std::vector<ArtworkRef> artwork{};          ///< Season poster/banner.
    std::vector<Episode> episodes{};            ///< Ordered episodes.
};

/// @struct TvShow
/// @brief Complete TV series metadata and season hierarchy.
struct TvShow final {
    MediaId id{};                               ///< Local catalog identifier.
    MediaId sourceId{};                         ///< Owning DataSource ID.
    std::string title{};                        ///< Series title.
    std::string originalTitle{};                ///< Original-language title.
    std::string plot{};                         ///< Series overview.
    std::string status{};                       ///< Series status (e.g. "Continuing", "Ended").
    std::optional<ReleaseYear> year{};          ///< Premiere year.
    std::vector<ExternalId> externalIds{};      ///< TVDb, TMDb, IMDb IDs.
    std::vector<std::string> genres{};          ///< Genre labels.
    std::vector<Person> cast{};                 ///< Series cast.
    std::vector<ArtworkRef> artwork{};          ///< Series posters/fanart/banners.
    std::vector<Season> seasons{};              ///< Season hierarchy.
    std::vector<std::string> tags{};            ///< Custom user tags.
    std::vector<RatingEntry> ratings{};         ///< Multi-provider ratings.
    std::string certification{};                ///< TV certification (e.g. "TV-MA").
    std::vector<std::string> studios{};         ///< Broadcast networks / studios.
    std::vector<std::string> countries{};       ///< Production countries.
    std::vector<std::string> spokenLanguages{}; ///< Spoken languages.
    std::string premiered{};                    ///< First air date (YYYY-MM-DD).
    std::string dateAdded{};                    ///< Catalog date added.
    std::string trailerUrl{};                   ///< Series trailer URL.
    std::string note{};                         ///< Personal user note.
    bool lockData{false};                       ///< Prevent automated scrape overwrites (<lockdata>).
};

/// @struct Song
/// @brief Single music track/song metadata and physical audio file record.
struct Song final {
    MediaId id{};                               ///< Local catalog identifier.
    MediaId sourceId{};                         ///< Owning DataSource ID.
    MediaId artistId{};                         ///< Optional owning Artist ID.
    MediaId albumId{};                          ///< Optional owning Album ID.
    std::string title{};                        ///< Track display title.
    std::string artistName{};                   ///< Performing artist name.
    std::string albumTitle{};                   ///< Album title.
    std::string lyrics{};                       ///< Optional song lyrics.
    std::optional<TrackNumber> trackNumber{};   ///< Validated 1-based track number.
    std::optional<DiscNumber> discNumber{};     ///< Validated 1-based disc number.
    std::optional<ReleaseYear> year{};          ///< Release year.
    std::vector<std::string> genres{};          ///< Musical genres.
    std::vector<std::string> tags{};            ///< Custom user tags.
    std::vector<ExternalId> externalIds{};      ///< MusicBrainz/Discogs IDs.
    MediaFile file{};                           ///< Primary audio file metadata.
    std::uint32_t durationSec{0U};              ///< Duration in seconds.
    std::uint32_t playCount{0U};                ///< Number of times played.
    std::optional<RatingScore> rating{};        ///< Optional user or provider rating.
};

/// @struct Album
/// @brief Music album container grouping songs and album artwork.
struct Album final {
    MediaId id{};                               ///< Local catalog identifier.
    MediaId artistId{};                         ///< Owning Artist ID.
    std::string title{};                        ///< Album title.
    std::string artistName{};                   ///< Album artist display name.
    std::string review{};                       ///< Album review/overview.
    std::optional<ReleaseYear> year{};          ///< Release year.
    std::vector<std::string> genres{};          ///< Album genres.
    std::vector<ExternalId> externalIds{};      ///< MusicBrainz/Discogs release IDs.
    std::vector<ArtworkRef> artwork{};          ///< Album cover/disc artwork.
    std::vector<Song> songs{};                  ///< Ordered tracklist.
};

/// @struct Artist
/// @brief Music artist metadata entity.
struct Artist final {
    MediaId id{};                               ///< Local catalog identifier.
    std::string name{};                         ///< Artist display name.
    std::string sortName{};                     ///< Sort key name.
    std::string biography{};                    ///< Artist biography.
    std::vector<std::string> genres{};          ///< Associated musical genres.
    std::vector<ExternalId> externalIds{};      ///< MusicBrainz/Discogs artist IDs.
    std::vector<ArtworkRef> artwork{};          ///< Artist thumb/fanart/banner.
};

/// @struct GenericFileEntry
/// @brief Non-media file catalog entry supporting tags, notes, and sync state.
struct GenericFileEntry final {
    MediaId id{};                               ///< Local catalog identifier.
    MediaId sourceId{};                         ///< Owning DataSource ID.
    MediaFile file{};                           ///< Physical file path, hash, size, mtime.
    std::string notes{};                        ///< User notes.
    std::vector<std::string> tags{};            ///< Custom user tags.
};

} // namespace tfm::media
