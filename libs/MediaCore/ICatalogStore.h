/// @file ICatalogStore.h
/// @brief Abstract persistence seam for tinyFileManager media and file catalogs.
#pragma once

#include <cstdint>

#include <string_view>
#include <vector>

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
};

} // namespace tfm::media
