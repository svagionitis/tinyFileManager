/// @file MemoryCatalogStore.h
/// @brief Zero-dependency in-memory ICatalogStore for deterministic offline unit tests.
#pragma once

#include <cstdint>

#include <map>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "ICatalogStore.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"

namespace tfm::media {

/// @class MemoryCatalogStore
/// @brief Deterministic in-memory implementation of ICatalogStore.
class MemoryCatalogStore final : public ICatalogStore {
public:
    static constexpr std::uint32_t kCurrentSchemaVersion { 5U };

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

private:
    using FingerprintKey = std::tuple<std::uint64_t, std::string, std::uint8_t, std::uint32_t>;
    using ProvenanceKey = std::pair<std::uint8_t, std::uint64_t>;

    [[nodiscard]] MediaId allocateId() noexcept;

    std::uint64_t nextId_ { 1U };
    std::map<std::uint64_t, DataSource> sources_ { };
    std::map<std::uint64_t, Movie> movies_ { };
    std::map<std::uint64_t, MovieSet> movieSets_ { };
    std::map<std::uint64_t, TvShow> shows_ { };
    std::map<std::uint64_t, Episode> episodes_ { };
    std::map<std::uint64_t, GenericFileEntry> generics_ { };
    std::map<std::uint64_t, Artist> artists_ { };
    std::map<std::uint64_t, Album> albums_ { };
    std::map<std::uint64_t, Song> songs_ { };
    std::map<FingerprintKey, CachedFingerprint> fingerprints_ { };
    std::map<std::uint64_t, SourceCatalogSnapshot> sourceScans_ { };
    std::map<ProvenanceKey, FieldProvenanceMap> provenance_ { };
};

} // namespace tfm::media
