/// @file SqliteCatalogStore.h
/// @brief SQLite3-backed ICatalogStore with WAL mode, versioned migrations, and FTS5 search.
#pragma once

#include <cstdint>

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
    static constexpr std::uint32_t kCurrentSchemaVersion{1U};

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

    /// @brief Close the database handle if currently open.
    void close() noexcept;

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
    [[nodiscard]] CatalogError searchMovies(std::string_view query,
                                            std::vector<Movie>& outMovies) const override;

    /// @copydoc ICatalogStore::removeMovie
    [[nodiscard]] CatalogError removeMovie(MediaId id) override;

    /// @copydoc ICatalogStore::upsertTvShow
    [[nodiscard]] CatalogError upsertTvShow(TvShow& show) override;

    /// @copydoc ICatalogStore::findTvShow
    [[nodiscard]] CatalogError findTvShow(MediaId id, TvShow& outShow) const override;

    /// @copydoc ICatalogStore::upsertEpisode
    [[nodiscard]] CatalogError upsertEpisode(Episode& episode) override;

    /// @copydoc ICatalogStore::listEpisodes
    [[nodiscard]] CatalogError listEpisodes(MediaId showId,
                                            std::vector<Episode>& outEpisodes) const override;

    /// @copydoc ICatalogStore::upsertGeneric
    [[nodiscard]] CatalogError upsertGeneric(GenericFileEntry& entry) override;

    /// @copydoc ICatalogStore::findGeneric
    [[nodiscard]] CatalogError findGeneric(MediaId id,
                                           GenericFileEntry& outEntry) const override;

private:
    [[nodiscard]] CatalogError applyMigrations();

    sqlite3* db_{nullptr};
    std::uint32_t schemaVersion_{0U};
};

} // namespace tfm::media
