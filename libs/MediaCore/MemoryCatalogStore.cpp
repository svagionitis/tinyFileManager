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

} // namespace tfm::media
