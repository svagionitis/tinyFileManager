/// @file MemoryCatalogStore.h
/// @brief Zero-dependency in-memory ICatalogStore for deterministic offline unit tests.
#pragma once

#include <cstdint>

#include <map>
#include <string_view>
#include <vector>

#include "ICatalogStore.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"

namespace tfm::media {

/// @class MemoryCatalogStore
/// @brief Deterministic in-memory implementation of ICatalogStore.
class MemoryCatalogStore final : public ICatalogStore {
public:
    static constexpr std::uint32_t kCurrentSchemaVersion{1U};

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
    [[nodiscard]] MediaId allocateId() noexcept;

    std::uint64_t nextId_{1U};
    std::map<std::uint64_t, DataSource> sources_{};
    std::map<std::uint64_t, Movie> movies_{};
    std::map<std::uint64_t, TvShow> shows_{};
    std::map<std::uint64_t, Episode> episodes_{};
    std::map<std::uint64_t, GenericFileEntry> generics_{};
};

} // namespace tfm::media
