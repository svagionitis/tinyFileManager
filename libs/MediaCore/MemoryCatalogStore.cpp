/// @file MemoryCatalogStore.cpp
/// @brief Implementation of in-memory ICatalogStore.
#include "MemoryCatalogStore.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "AsciiUtils.h"
#include "ICatalogStore.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"

namespace tfm::media {

namespace {

bool containsAsciiIgnoreCase(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty()) {
        return true;
    }
    if (needle.size() > haystack.size()) {
        return false;
    }
    const std::size_t limit{haystack.size() - needle.size()};
    for (std::size_t idx{0U}; idx <= limit; ++idx) {
        if (tfm::file::equalsIgnoreCase(haystack.substr(idx, needle.size()), needle)) {
            return true;
        }
    }
    return false;
}

} // namespace

std::uint32_t MemoryCatalogStore::schemaVersion() const noexcept {
    return kCurrentSchemaVersion;
}

MediaId MemoryCatalogStore::allocateId() noexcept {
    const std::uint64_t assigned{nextId_};
    ++nextId_;
    return MediaId{assigned};
}

CatalogError MemoryCatalogStore::upsertSource(DataSource& source) {
    if (!source.id.isValid()) {
        source.id = allocateId();
    }
    sources_[source.id.value()] = source;
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::listSources(std::vector<DataSource>& outSources) const {
    outSources.clear();
    outSources.reserve(sources_.size());
    for (const auto& kv : sources_) {
        outSources.push_back(kv.second);
    }
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::upsertMovie(Movie& movie) {
    if (!movie.id.isValid()) {
        movie.id = allocateId();
    }
    movies_[movie.id.value()] = movie;
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::findMovie(MediaId id, Movie& outMovie) const {
    const auto it{movies_.find(id.value())};
    if (it == movies_.end()) {
        return CatalogError::NotFound;
    }
    outMovie = it->second;
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::searchMovies(std::string_view query,
                                              std::vector<Movie>& outMovies) const {
    outMovies.clear();
    for (const auto& kv : movies_) {
        const Movie& m{kv.second};
        bool matched{containsAsciiIgnoreCase(m.title, query) ||
                     containsAsciiIgnoreCase(m.plot, query)};
        if (!matched) {
            for (const std::string& tag : m.tags) {
                if (containsAsciiIgnoreCase(tag, query)) {
                    matched = true;
                    break;
                }
            }
        }
        if (matched) {
            outMovies.push_back(m);
        }
    }
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::removeMovie(MediaId id) {
    if (movies_.erase(id.value()) == 0U) {
        return CatalogError::NotFound;
    }
    (void)provenance_.erase(
        ProvenanceKey{static_cast<std::uint8_t>(ProvenanceTarget::Movie), id.value()});
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::upsertTvShow(TvShow& show) {
    if (!show.id.isValid()) {
        show.id = allocateId();
    }
    shows_[show.id.value()] = show;
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::findTvShow(MediaId id, TvShow& outShow) const {
    const auto it{shows_.find(id.value())};
    if (it == shows_.end()) {
        return CatalogError::NotFound;
    }
    outShow = it->second;
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::upsertEpisode(Episode& episode) {
    if (!episode.showId.isValid() || shows_.find(episode.showId.value()) == shows_.end()) {
        return CatalogError::ConstraintViolation;
    }
    if (!episode.id.isValid()) {
        episode.id = allocateId();
    }
    episodes_[episode.id.value()] = episode;
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::listEpisodes(MediaId showId,
                                              std::vector<Episode>& outEpisodes) const {
    outEpisodes.clear();
    for (const auto& kv : episodes_) {
        if (kv.second.showId == showId) {
            outEpisodes.push_back(kv.second);
        }
    }
    std::sort(outEpisodes.begin(), outEpisodes.end(),
              [](const Episode& a, const Episode& b) {
                  if (a.seasonNumber != b.seasonNumber) {
                      return a.seasonNumber < b.seasonNumber;
                  }
                  return a.episodeNumber < b.episodeNumber;
              });
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::upsertGeneric(GenericFileEntry& entry) {
    if (!entry.id.isValid()) {
        entry.id = allocateId();
    }
    generics_[entry.id.value()] = entry;
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::findGeneric(MediaId id, GenericFileEntry& outEntry) const {
    const auto it{generics_.find(id.value())};
    if (it == generics_.end()) {
        return CatalogError::NotFound;
    }
    outEntry = it->second;
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::upsertArtist(Artist& artist) {
    if (!artist.id.isValid()) {
        artist.id = allocateId();
    }
    artists_[artist.id.value()] = artist;
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::findArtist(MediaId id, Artist& outArtist) const {
    const auto it{artists_.find(id.value())};
    if (it == artists_.end()) {
        return CatalogError::NotFound;
    }
    outArtist = it->second;
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::upsertAlbum(Album& album) {
    if (album.artistId.isValid() && artists_.find(album.artistId.value()) == artists_.end()) {
        return CatalogError::ConstraintViolation;
    }
    if (!album.id.isValid()) {
        album.id = allocateId();
    }
    albums_[album.id.value()] = album;
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::findAlbum(MediaId id, Album& outAlbum) const {
    const auto it{albums_.find(id.value())};
    if (it == albums_.end()) {
        return CatalogError::NotFound;
    }
    outAlbum = it->second;
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::upsertSong(Song& song) {
    if (song.albumId.isValid() && albums_.find(song.albumId.value()) == albums_.end()) {
        return CatalogError::ConstraintViolation;
    }
    if (!song.id.isValid()) {
        song.id = allocateId();
    }
    songs_[song.id.value()] = song;
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::findSong(MediaId id, Song& outSong) const {
    const auto it{songs_.find(id.value())};
    if (it == songs_.end()) {
        return CatalogError::NotFound;
    }
    outSong = it->second;
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::searchSongs(std::string_view query,
                                             std::vector<Song>& outSongs) const {
    outSongs.clear();
    for (const auto& kv : songs_) {
        const Song& s{kv.second};
        bool matched{containsAsciiIgnoreCase(s.title, query) ||
                     containsAsciiIgnoreCase(s.artistName, query) ||
                     containsAsciiIgnoreCase(s.albumTitle, query)};
        if (!matched) {
            for (const std::string& tag : s.tags) {
                if (containsAsciiIgnoreCase(tag, query)) {
                    matched = true;
                    break;
                }
            }
        }
        if (matched) {
            outSongs.push_back(s);
        }
    }
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::listAlbumSongs(MediaId albumId,
                                                std::vector<Song>& outSongs) const {
    outSongs.clear();
    for (const auto& kv : songs_) {
        if (kv.second.albumId == albumId) {
            outSongs.push_back(kv.second);
        }
    }
    std::sort(outSongs.begin(), outSongs.end(), [](const Song& a, const Song& b) {
        const std::uint16_t da{a.discNumber.has_value() ? a.discNumber->value() : static_cast<std::uint16_t>(0U)};
        const std::uint16_t db{b.discNumber.has_value() ? b.discNumber->value() : static_cast<std::uint16_t>(0U)};
        if (da != db) {
            return da < db;
        }
        const std::uint16_t ta{a.trackNumber.has_value() ? a.trackNumber->value() : static_cast<std::uint16_t>(0U)};
        const std::uint16_t tb{b.trackNumber.has_value() ? b.trackNumber->value() : static_cast<std::uint16_t>(0U)};
        return ta < tb;
    });
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::removeSong(MediaId id) {
    if (songs_.erase(id.value()) == 0U) {
        return CatalogError::NotFound;
    }
    (void)provenance_.erase(
        ProvenanceKey{static_cast<std::uint8_t>(ProvenanceTarget::Song), id.value()});
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::upsertFingerprint(const CachedFingerprint& record) {
    if (record.relativePath.empty()) {
        return CatalogError::IoError;
    }
    const FingerprintKey key{
        record.sourceId.value(), record.relativePath, record.fpKind, record.algoVersion};
    fingerprints_[key] = record;
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::findFingerprint(MediaId sourceId,
                                                 std::string_view relPath,
                                                 std::uint8_t fpKind,
                                                 std::uint32_t algoVersion,
                                                 CachedFingerprint& outRecord) const {
    outRecord = CachedFingerprint{};
    const FingerprintKey key{sourceId.value(), std::string{relPath}, fpKind, algoVersion};
    const auto it{fingerprints_.find(key)};
    if (it == fingerprints_.end()) {
        return CatalogError::NotFound;
    }
    outRecord = it->second;
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::removeFingerprint(MediaId sourceId, std::string_view relPath) {
    bool removed{false};
    for (auto it{fingerprints_.begin()}; it != fingerprints_.end();) {
        if (std::get<0>(it->first) == sourceId.value() && std::get<1>(it->first) == relPath) {
            it = fingerprints_.erase(it);
            removed = true;
        } else {
            ++it;
        }
    }
    return removed ? CatalogError::Ok : CatalogError::NotFound;
}

CatalogError MemoryCatalogStore::replaceSourceScan(const SourceCatalogSnapshot& snap) {
    if (!snap.sourceId.isValid()) {
        return CatalogError::IoError;
    }
    sourceScans_[snap.sourceId.value()] = snap;
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::loadSourceScan(MediaId sourceId,
                                                SourceCatalogSnapshot& outSnap) const {
    outSnap = SourceCatalogSnapshot{};
    const auto it{sourceScans_.find(sourceId.value())};
    if (it == sourceScans_.end()) {
        return CatalogError::NotFound;
    }
    outSnap = it->second;
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::removeSourceData(MediaId sourceId) {
    sources_.erase(sourceId.value());
    sourceScans_.erase(sourceId.value());
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::upsertMovieSet(MovieSet& set) {
    if (set.name.empty()) {
        return CatalogError::ConstraintViolation;
    }
    for (const auto& kv : movieSets_) {
        if (kv.first != set.id.value() && tfm::file::equalsIgnoreCase(kv.second.name, set.name)) {
            return CatalogError::ConstraintViolation;
        }
    }
    if (!set.id.isValid()) {
        set.id = allocateId();
    }
    movieSets_[set.id.value()] = set;
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::findMovieSet(MediaId id, MovieSet& outSet) const {
    const auto it{movieSets_.find(id.value())};
    if (it == movieSets_.end()) {
        return CatalogError::NotFound;
    }
    outSet = it->second;
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::listMovieSets(std::vector<MovieSet>& outSets) const {
    outSets.clear();
    outSets.reserve(movieSets_.size());
    for (const auto& kv : movieSets_) {
        outSets.push_back(kv.second);
    }
    std::sort(outSets.begin(), outSets.end(), [](const MovieSet& a, const MovieSet& b) {
        const std::size_t n{std::min(a.name.size(), b.name.size())};
        for (std::size_t i{0U}; i < n; ++i) {
            const char ca{tfm::file::toLowerAscii(a.name[i])};
            const char cb{tfm::file::toLowerAscii(b.name[i])};
            if (ca != cb) {
                return ca < cb;
            }
        }
        return a.name.size() < b.name.size();
    });
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::removeMovieSet(MediaId id) {
    if (movieSets_.erase(id.value()) == 0U) {
        return CatalogError::NotFound;
    }
    for (auto& kv : movies_) {
        if (kv.second.setId.value() == id.value()) {
            kv.second.setId = MediaId{};
        }
    }
    return CatalogError::Ok;
}

namespace {

[[nodiscard]] bool isValidProvText(std::string_view text) noexcept {
    constexpr std::size_t kMaxLen{64U};
    return !text.empty() && (text.size() <= kMaxLen) && (text.find('\0') == std::string_view::npos);
}

[[nodiscard]] bool isValidProvMap(const FieldProvenanceMap& prov) noexcept {
    if (prov.size() > kMaxProvenanceEntries) {
        return false;
    }
    for (const auto& kv : prov) {
        if (!isValidProvText(kv.first) || !isValidProvText(kv.second.providerId)) {
            return false;
        }
    }
    return true;
}

} // namespace

CatalogError MemoryCatalogStore::loadProvenance(ProvenanceTarget target,
                                                MediaId entityId,
                                                FieldProvenanceMap& outProv) const {
    outProv.clear();
    if (!entityId.isValid()) {
        return CatalogError::ConstraintViolation;
    }
    const ProvenanceKey key{static_cast<std::uint8_t>(target), entityId.value()};
    const auto it{provenance_.find(key)};
    if (it != provenance_.end()) {
        outProv = it->second;
    }
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::saveProvenance(ProvenanceTarget target,
                                                MediaId entityId,
                                                const FieldProvenanceMap& prov) {
    if (!entityId.isValid() || !isValidProvMap(prov)) {
        return CatalogError::ConstraintViolation;
    }
    const ProvenanceKey key{static_cast<std::uint8_t>(target), entityId.value()};
    if (prov.empty()) {
        (void)provenance_.erase(key);
    } else {
        provenance_[key] = prov;
    }
    return CatalogError::Ok;
}

CatalogError MemoryCatalogStore::clearProvenance(ProvenanceTarget target, MediaId entityId) {
    if (!entityId.isValid()) {
        return CatalogError::ConstraintViolation;
    }
    const ProvenanceKey key{static_cast<std::uint8_t>(target), entityId.value()};
    (void)provenance_.erase(key);
    return CatalogError::Ok;
}

} // namespace tfm::media
