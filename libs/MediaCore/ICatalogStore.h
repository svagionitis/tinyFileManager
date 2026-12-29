/// @file ICatalogStore.h
/// @brief Abstract persistence seam for tinyFileManager media and file catalogs.
#pragma once

#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "CatalogSnapshotCodec.h"
#include "FieldProvenance.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"

namespace tfm::media {

/// @enum CatalogError
/// @brief Status codes returned by ICatalogStore operations.
enum class CatalogError : std::uint8_t {
    Ok = 0U,             ///< Operation succeeded.
    NotFound,            ///< Requested record does not exist.
    ConstraintViolation, ///< Foreign key or uniqueness constraint violated.
    IoError              ///< Database I/O or SQL execution error.
};

/// @enum ProvenanceTarget
/// @brief Entity table discriminator for field_provenance rows.
enum class ProvenanceTarget : std::uint8_t {
    Movie = 0U,
    TvShow = 1U,
    Episode = 2U,
    Artist = 3U,
    Album = 4U,
    Song = 5U
};

/// @struct CachedFingerprint
/// @brief Persisted file fingerprint cache record (SQLite schema v3 file_fingerprints).
struct CachedFingerprint final {
    MediaId sourceId{};                  ///< Owning DataSource identifier (0 allowed for ad-hoc paths).
    std::string relativePath{};          ///< Root-relative normalized path.
    std::uint64_t fileSize{0U};          ///< File size in bytes at computation time.
    std::int64_t mtimeMs{0};             ///< File modification timestamp (UTC epoch ms).
    std::uint8_t fpKind{0U};             ///< 1=Sha256, 2=VideoPhash, 3=AudioSubband, 4=VideoDhash.
    std::uint32_t algoVersion{0U};       ///< Fingerprint algorithm version tag.
    std::uint64_t durationMs{0U};        ///< Media duration in milliseconds (0 if N/A).
    std::vector<std::uint8_t> payload{}; ///< Deterministic big-endian fingerprint payload BLOB.
};

/// @class ICatalogStore
/// @brief Pure C++17 catalog persistence interface (backed by SQLite3 or MemoryCatalogStore).
class ICatalogStore {
public:
    /// @brief Virtual destructor for polymorphic ownership.
    virtual ~ICatalogStore() = default;

    /// @brief Return the current applied schema migration version.
    /// @return Positive integer schema version (0 if uninitialized).
    [[nodiscard]] virtual std::uint32_t schemaVersion() const noexcept = 0;

    /// @brief Insert or update a DataSource (assigns an ID if source.id is invalid).
    /// @param[in,out] source DataSource record.
    /// @return CatalogError::Ok on success.
    [[nodiscard]] virtual CatalogError upsertSource(DataSource& source) = 0;

    /// @brief Retrieve all configured data sources.
    /// @param[out] outSources Populated with sorted sources.
    /// @return CatalogError::Ok on success.
    [[nodiscard]] virtual CatalogError listSources(std::vector<DataSource>& outSources) const = 0;

    /// @brief Insert or update a Movie record (assigns an ID if movie.id is invalid).
    /// @param[in,out] movie Movie entity.
    /// @return CatalogError::Ok on success.
    [[nodiscard]] virtual CatalogError upsertMovie(Movie& movie) = 0;

    /// @brief Look up a Movie by its local MediaId.
    /// @param[in] id Target MediaId.
    /// @param[out] outMovie Populated on CatalogError::Ok.
    /// @return CatalogError::Ok or CatalogError::NotFound.
    [[nodiscard]] virtual CatalogError findMovie(MediaId id, Movie& outMovie) const = 0;

    /// @brief Search movies by title/plot/tag query string.
    /// @param[in] query Search term (empty returns all movies).
    /// @param[out] outMovies Matching movies sorted by MediaId.
    /// @return CatalogError::Ok on success.
    [[nodiscard]] virtual CatalogError searchMovies(std::string_view query,
                                                    std::vector<Movie>& outMovies) const = 0;

    /// @brief Remove a Movie by MediaId.
    /// @param[in] id Movie ID to delete.
    /// @return CatalogError::Ok or CatalogError::NotFound.
    [[nodiscard]] virtual CatalogError removeMovie(MediaId id) = 0;

    /// @brief Insert or update a MovieSet record (assigns an ID if set.id is invalid).
    /// @param[in,out] set MovieSet entity.
    /// @return CatalogError::Ok, ConstraintViolation (duplicate name), or IoError.
    [[nodiscard]] virtual CatalogError upsertMovieSet(MovieSet& set) = 0;

    /// @brief Look up a MovieSet by its local MediaId.
    /// @param[in] id Target MediaId.
    /// @param[out] outSet Populated on CatalogError::Ok.
    /// @return CatalogError::Ok or CatalogError::NotFound.
    [[nodiscard]] virtual CatalogError findMovieSet(MediaId id, MovieSet& outSet) const = 0;

    /// @brief Retrieve all persisted MovieSet records sorted by name.
    /// @param[out] outSets Populated with sorted MovieSet records.
    /// @return CatalogError::Ok on success.
    [[nodiscard]] virtual CatalogError listMovieSets(std::vector<MovieSet>& outSets) const = 0;

    /// @brief Remove a MovieSet by MediaId (clears member movies' setId, never deletes movies).
    /// @param[in] id MovieSet ID to delete.
    /// @return CatalogError::Ok or CatalogError::NotFound.
    [[nodiscard]] virtual CatalogError removeMovieSet(MediaId id) = 0;

    /// @brief Insert or update a TvShow record (assigns an ID if show.id is invalid).
    /// @param[in,out] show TvShow entity.
    /// @return CatalogError::Ok on success.
    [[nodiscard]] virtual CatalogError upsertTvShow(TvShow& show) = 0;

    /// @brief Look up a TvShow by its local MediaId.
    /// @param[in] id Target MediaId.
    /// @param[out] outShow Populated on CatalogError::Ok.
    /// @return CatalogError::Ok or CatalogError::NotFound.
    [[nodiscard]] virtual CatalogError findTvShow(MediaId id, TvShow& outShow) const = 0;

    /// @brief Insert or update an Episode linked to an existing TvShow.
    /// @param[in,out] episode Episode entity (showId must be valid).
    /// @return CatalogError::Ok or CatalogError::ConstraintViolation.
    [[nodiscard]] virtual CatalogError upsertEpisode(Episode& episode) = 0;

    /// @brief List all episodes belonging to a TvShow ordered by season/episode.
    /// @param[in] showId Owning TvShow MediaId.
    /// @param[out] outEpisodes Populated with ordered episodes.
    /// @return CatalogError::Ok on success.
    [[nodiscard]] virtual CatalogError listEpisodes(MediaId showId,
                                                    std::vector<Episode>& outEpisodes) const = 0;

    /// @brief Insert or update a GenericFileEntry record.
    /// @param[in,out] entry Generic file entity.
    /// @return CatalogError::Ok on success.
    [[nodiscard]] virtual CatalogError upsertGeneric(GenericFileEntry& entry) = 0;

    /// @brief Look up a GenericFileEntry by MediaId.
    /// @param[in] id Target MediaId.
    /// @param[out] outEntry Populated on CatalogError::Ok.
    /// @return CatalogError::Ok or CatalogError::NotFound.
    [[nodiscard]] virtual CatalogError findGeneric(MediaId id,
                                                   GenericFileEntry& outEntry) const = 0;

    /// @brief Insert or update an Artist record (assigns an ID if artist.id is invalid).
    [[nodiscard]] virtual CatalogError upsertArtist(Artist& artist) = 0;

    /// @brief Look up an Artist by MediaId.
    [[nodiscard]] virtual CatalogError findArtist(MediaId id, Artist& outArtist) const = 0;

    /// @brief Insert or update an Album record (assigns an ID if album.id is invalid).
    [[nodiscard]] virtual CatalogError upsertAlbum(Album& album) = 0;

    /// @brief Look up an Album by MediaId.
    [[nodiscard]] virtual CatalogError findAlbum(MediaId id, Album& outAlbum) const = 0;

    /// @brief Insert or update a Song record (assigns an ID if song.id is invalid).
    [[nodiscard]] virtual CatalogError upsertSong(Song& song) = 0;

    /// @brief Look up a Song by MediaId.
    [[nodiscard]] virtual CatalogError findSong(MediaId id, Song& outSong) const = 0;

    /// @brief Search songs by title, artist, album, or tag query string.
    [[nodiscard]] virtual CatalogError searchSongs(std::string_view query,
                                                   std::vector<Song>& outSongs) const = 0;

    /// @brief List all songs belonging to an Album ordered by disc and track number.
    [[nodiscard]] virtual CatalogError listAlbumSongs(MediaId albumId,
                                                      std::vector<Song>& outSongs) const = 0;

    /// @brief Remove a Song by MediaId.
    [[nodiscard]] virtual CatalogError removeSong(MediaId id) = 0;

    /// @brief Insert or update a cached file fingerprint keyed by (sourceId, relPath, fpKind, algoVersion).
    /// @param[in] record Fingerprint record to persist.
    /// @return CatalogError::Ok on success, or an error status.
    [[nodiscard]] virtual CatalogError upsertFingerprint(const CachedFingerprint& record) = 0;

    /// @brief Look up a cached file fingerprint by its composite key.
    /// @param[in] sourceId Owning DataSource identifier.
    /// @param[in] relPath Root-relative normalized path.
    /// @param[in] fpKind Fingerprint kind discriminator.
    /// @param[in] algoVersion Algorithm version tag.
    /// @param[out] outRecord Populated on CatalogError::Ok.
    /// @return CatalogError::Ok if found, CatalogError::NotFound if absent, or CatalogError::IoError.
    [[nodiscard]] virtual CatalogError findFingerprint(MediaId sourceId,
                                                       std::string_view relPath,
                                                       std::uint8_t fpKind,
                                                       std::uint32_t algoVersion,
                                                       CachedFingerprint& outRecord) const = 0;

    /// @brief Remove all cached fingerprints associated with a (sourceId, relPath) pair.
    /// @param[in] sourceId Owning DataSource identifier.
    /// @param[in] relPath Root-relative normalized path.
    /// @return CatalogError::Ok if at least one row was deleted, or CatalogError::NotFound.
    [[nodiscard]] virtual CatalogError removeFingerprint(MediaId sourceId,
                                                         std::string_view relPath) = 0;

    /// @brief Atomically replace all persisted scan results for snap.sourceId.
    /// @param[in] snap Complete scan snapshot (files, movies, shows, songs) for one source.
    /// @return CatalogError::Ok on success, or an error code on failure.
    [[nodiscard]] virtual CatalogError replaceSourceScan(const SourceCatalogSnapshot& snap) {
        (void)snap;
        return CatalogError::IoError;
    }

    /// @brief Load persisted scan results for sourceId.
    /// @param[in] sourceId Target DataSource identifier.
    /// @param[out] outSnap Populated on CatalogError::Ok.
    /// @return CatalogError::Ok, CatalogError::NotFound if absent, or CatalogError::IoError.
    [[nodiscard]] virtual CatalogError loadSourceScan(MediaId sourceId,
                                                      SourceCatalogSnapshot& outSnap) const {
        (void)sourceId;
        outSnap = SourceCatalogSnapshot{};
        return CatalogError::NotFound;
    }

    /// @brief Delete a source and all of its cascaded scan records.
    /// @param[in] sourceId DataSource identifier to purge.
    /// @return CatalogError::Ok on success, or an error code on failure.
    [[nodiscard]] virtual CatalogError removeSourceData(MediaId sourceId) {
        (void)sourceId;
        return CatalogError::Ok;
    }

    /// @brief Load persisted per-field provenance map for an entity (empty if none).
    /// @param[in] target Entity kind discriminator.
    /// @param[in] entityId Valid non-zero MediaId.
    /// @param[out] outProv Populated provenance map on CatalogError::Ok.
    /// @return CatalogError::Ok, ConstraintViolation (invalid id), or IoError.
    [[nodiscard]] virtual CatalogError loadProvenance(ProvenanceTarget target,
                                                      MediaId entityId,
                                                      FieldProvenanceMap& outProv) const = 0;

    /// @brief Atomically replace persisted provenance for an entity.
    /// @param[in] target Entity kind discriminator.
    /// @param[in] entityId Valid non-zero MediaId.
    /// @param[in] prov Provenance map (bounded by kMaxProvenanceEntries).
    /// @return CatalogError::Ok, ConstraintViolation (invalid input), or IoError.
    [[nodiscard]] virtual CatalogError saveProvenance(ProvenanceTarget target,
                                                      MediaId entityId,
                                                      const FieldProvenanceMap& prov) = 0;

    /// @brief Remove all provenance rows for an entity.
    /// @param[in] target Entity kind discriminator.
    /// @param[in] entityId Valid non-zero MediaId.
    /// @return CatalogError::Ok, ConstraintViolation (invalid id), or IoError.
    [[nodiscard]] virtual CatalogError clearProvenance(ProvenanceTarget target,
                                                       MediaId entityId) = 0;
};

} // namespace tfm::media
