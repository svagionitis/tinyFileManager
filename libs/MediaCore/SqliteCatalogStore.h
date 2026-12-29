/// @file SqliteCatalogStore.h
/// @brief SQLite3-backed ICatalogStore with WAL mode, versioned migrations, and FTS5 search.
#pragma once

#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "ICatalogStore.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"

struct sqlite3;

namespace tfm::media {

/// @class SqliteCatalogStore
/// @brief Persistent SQLite3 catalog store (enabled when TFM_HAS_SQLITE3 is defined).
/// @details Uses RAII database handle management, parameterized prepared statements only,
///          WAL journaling, foreign-key enforcement, and FTS5 movie search.
class SqliteCatalogStore final : public ICatalogStore {
public:
    static constexpr std::uint32_t kCurrentSchemaVersion { 5U };

    /// @brief Construct an unopened SqliteCatalogStore.
    SqliteCatalogStore() noexcept = default;

    /// @brief Close the underlying SQLite3 database handle cleanly.
    ~SqliteCatalogStore() override;

    SqliteCatalogStore(const SqliteCatalogStore&) = delete;
    SqliteCatalogStore& operator=(const SqliteCatalogStore&) = delete;
    SqliteCatalogStore(SqliteCatalogStore&&) = delete;
    SqliteCatalogStore& operator=(SqliteCatalogStore&&) = delete;

    /// @brief Open or create a SQLite3 catalog database and apply pending migrations.
    /// @param[in] dbPath UTF-8 file path or ":memory:" for in-memory database.
    /// @return CatalogError::Ok on success, or CatalogError::IoError on failure.
    [[nodiscard]] CatalogError open(std::string_view dbPath);

    /// @brief Close the database handle cleanly (truncating WAL before close).
    void close() noexcept;

    /// @brief Create a consistent online snapshot of the open database via SQLite Backup API.
    /// @param[in] destPath Destination UTF-8 file path.
    /// @return CatalogError::Ok on success, or CatalogError::IoError on failure.
    [[nodiscard]] CatalogError backupTo(std::string_view destPath) const;

    /// @brief Run `PRAGMA quick_check` on the open database.
    /// @param[out] outDetail `"ok"` on success, or the first integrity error diagnostic.
    /// @return CatalogError::Ok if healthy, CatalogError::IoError otherwise.
    [[nodiscard]] CatalogError quickCheck(std::string& outDetail) const;

    /// @copydoc ICatalogStore::schemaVersion
    [[nodiscard]] std::uint32_t schemaVersion() const noexcept override;

    /// @copydoc ICatalogStore::upsertSource
    [[nodiscard]] CatalogError upsertSource(DataSource& source) override;

    /// @copydoc ICatalogStore::listSources
    [[nodiscard]] CatalogError listSources(std::vector<DataSource>& outSources) const override;

    /// @copydoc ICatalogStore::upsertMovie
    [[nodiscard]] CatalogError upsertMovie(Movie& movie) override;

    /// @copydoc ICatalogStore::findMovie
    [[nodiscard]] CatalogError findMovie(MediaId id, Movie& outMovie) const override;

    /// @copydoc ICatalogStore::searchMovies
    [[nodiscard]] CatalogError searchMovies(std::string_view query, std::vector<Movie>& outMovies) const override;

    /// @copydoc ICatalogStore::removeMovie
    [[nodiscard]] CatalogError removeMovie(MediaId id) override;

    /// @copydoc ICatalogStore::upsertMovieSet
    [[nodiscard]] CatalogError upsertMovieSet(MovieSet& set) override;

    /// @copydoc ICatalogStore::findMovieSet
    [[nodiscard]] CatalogError findMovieSet(MediaId id, MovieSet& outSet) const override;

    /// @copydoc ICatalogStore::listMovieSets
    [[nodiscard]] CatalogError listMovieSets(std::vector<MovieSet>& outSets) const override;

    /// @copydoc ICatalogStore::removeMovieSet
    [[nodiscard]] CatalogError removeMovieSet(MediaId id) override;

    /// @copydoc ICatalogStore::upsertTvShow
    [[nodiscard]] CatalogError upsertTvShow(TvShow& show) override;

    /// @copydoc ICatalogStore::findTvShow
    [[nodiscard]] CatalogError findTvShow(MediaId id, TvShow& outShow) const override;

    /// @copydoc ICatalogStore::upsertEpisode
    [[nodiscard]] CatalogError upsertEpisode(Episode& episode) override;

    /// @copydoc ICatalogStore::listEpisodes
    [[nodiscard]] CatalogError listEpisodes(MediaId showId, std::vector<Episode>& outEpisodes) const override;

    /// @copydoc ICatalogStore::upsertGeneric
    [[nodiscard]] CatalogError upsertGeneric(GenericFileEntry& entry) override;

    /// @copydoc ICatalogStore::findGeneric
    [[nodiscard]] CatalogError findGeneric(MediaId id, GenericFileEntry& outEntry) const override;

    /// @copydoc ICatalogStore::upsertArtist
    [[nodiscard]] CatalogError upsertArtist(Artist& artist) override;

    /// @copydoc ICatalogStore::findArtist
    [[nodiscard]] CatalogError findArtist(MediaId id, Artist& outArtist) const override;

    /// @copydoc ICatalogStore::upsertAlbum
    [[nodiscard]] CatalogError upsertAlbum(Album& album) override;

    /// @copydoc ICatalogStore::findAlbum
    [[nodiscard]] CatalogError findAlbum(MediaId id, Album& outAlbum) const override;

    /// @copydoc ICatalogStore::upsertSong
    [[nodiscard]] CatalogError upsertSong(Song& song) override;

    /// @copydoc ICatalogStore::findSong
    [[nodiscard]] CatalogError findSong(MediaId id, Song& outSong) const override;

    /// @copydoc ICatalogStore::searchSongs
    [[nodiscard]] CatalogError searchSongs(std::string_view query, std::vector<Song>& outSongs) const override;

    /// @copydoc ICatalogStore::listAlbumSongs
    [[nodiscard]] CatalogError listAlbumSongs(MediaId albumId, std::vector<Song>& outSongs) const override;

    /// @copydoc ICatalogStore::removeSong
    [[nodiscard]] CatalogError removeSong(MediaId id) override;

    /// @copydoc ICatalogStore::upsertFingerprint
    [[nodiscard]] CatalogError upsertFingerprint(const CachedFingerprint& record) override;

    /// @copydoc ICatalogStore::findFingerprint
    [[nodiscard]] CatalogError findFingerprint(MediaId sourceId, std::string_view relPath, std::uint8_t fpKind,
        std::uint32_t algoVersion, CachedFingerprint& outRecord) const override;

    /// @copydoc ICatalogStore::removeFingerprint
    [[nodiscard]] CatalogError removeFingerprint(MediaId sourceId, std::string_view relPath) override;

    /// @copydoc ICatalogStore::replaceSourceScan
    [[nodiscard]] CatalogError replaceSourceScan(const SourceCatalogSnapshot& snap) override;

    /// @copydoc ICatalogStore::loadSourceScan
    [[nodiscard]] CatalogError loadSourceScan(MediaId sourceId, SourceCatalogSnapshot& outSnap) const override;

    /// @copydoc ICatalogStore::removeSourceData
    [[nodiscard]] CatalogError removeSourceData(MediaId sourceId) override;

    /// @copydoc ICatalogStore::loadProvenance
    [[nodiscard]] CatalogError loadProvenance(ProvenanceTarget target,
                                              MediaId entityId,
                                              FieldProvenanceMap& outProv) const override;

    /// @copydoc ICatalogStore::saveProvenance
    [[nodiscard]] CatalogError saveProvenance(ProvenanceTarget target,
                                              MediaId entityId,
                                              const FieldProvenanceMap& prov) override;

    /// @copydoc ICatalogStore::clearProvenance
    [[nodiscard]] CatalogError clearProvenance(ProvenanceTarget target,
                                               MediaId entityId) override;

    /// @brief Query whether the underlying SQLite3 database handle is currently open.
    [[nodiscard]] bool isOpen() const noexcept
    {
        return db_ != nullptr;
    }

private:
    [[nodiscard]] CatalogError applyMigrations();

    sqlite3* db_ { nullptr };
    std::uint32_t schemaVersion_ { 0U };
};

} // namespace tfm::media
