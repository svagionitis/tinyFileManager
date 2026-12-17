/// @file MediaLibraryIndexer.h
/// @brief tinyMediaManager-style media entity indexer for Movies, TV Shows, and Music.
#pragma once

#include <cstdint>

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "FileScanner.h"
#include "IFileSystem.h"
#include "MediaEntities.h"
#include "MediaScanSettings.h"
#include "MediaValueObjects.h"

namespace tfm::file {
class CancelToken;
} // namespace tfm::file

namespace tfm::media {

class IMediaProbe;

/// @struct IndexProgress
/// @brief Incremental media probing progress snapshot emitted during indexing.
struct IndexProgress final {
    std::uint64_t completed{0U}; ///< Files probed so far.
    std::uint64_t total{0U};     ///< Total uncached video/audio files to probe.
    std::string currentFile{};   ///< Root-relative path of the file just probed.
};

/// @brief Callback invoked on the worker thread as each media file is probed.
using IndexProgressCallback = std::function<void(const IndexProgress&)>;

/// @brief Lookup map of previously persisted MediaFile records keyed by relativePath.
using PriorMediaFileMap = std::map<std::string, MediaFile, std::less<>>;

/// @struct IndexProbeOptions
/// @brief Optional probe backend, cooperative cancellation, progress callback, and prior-tech cache.
struct IndexProbeOptions final {
    const IMediaProbe* probe{nullptr};                 ///< Optional IMediaProbe override (defaults to CompositeMediaProbe).
    const tfm::file::CancelToken* cancel{nullptr};     ///< Optional cooperative cancellation token.
    IndexProgressCallback onProgress{};                ///< Optional per-file probing progress callback.
    const PriorMediaFileMap* priorFiles{nullptr};      ///< Optional cached MediaFiles to skip probing unchanged files.
};

/// @struct MusicIndexResult
/// @brief Hierarchical music catalog produced by MediaLibraryIndexer::indexMusic().
struct MusicIndexResult final {
    std::vector<Artist> artists{}; ///< Deduplicated artists.
    std::vector<Album> albums{};   ///< Albums with attached artwork and songs.
    std::vector<Song> songs{};     ///< Flattened ordered songs across all albums.
};

/// @struct AutoIndexResult
/// @brief Mixed-content media catalog produced by MediaLibraryIndexer::indexAuto().
struct AutoIndexResult final {
    std::vector<Movie> movies{}; ///< Non-episode video files grouped as Movies.
    std::vector<TvShow> shows{}; ///< Episode-tagged video files grouped as TV Shows.
    std::vector<Song> songs{};   ///< Audio files grouped as Songs.
};

/// @class MediaLibraryIndexer
/// @brief Groups flat ScannedEntry lists into structured Movie, TvShow, and Music entities.
/// @details Handles single/multi-movie folders, BDMV/VIDEO_TS disc folders, CD/Part stacking,
///          subfolder sidecars (subs/trailers/extras/artwork), TV season hierarchies, music
///          Artist/Album/Disc/Track layouts, optional NFO XML hydration, and progress-tracked
///          automatic media probing with unchanged-file TechInfo reuse.
class MediaLibraryIndexer final {
public:
    /// @brief Group scanned files from a Movies DataSource into Movie entities.
    /// @param[in] fs Filesystem seam used for optional NFO and probe reading.
    /// @param[in] sourceId Owning DataSource identifier.
    /// @param[in] rootDir Absolute or mock root directory path.
    /// @param[in] entries Flat scanned file entries under rootDir.
    /// @param[in] settings Grouping, stacking, disc, probe, and NFO settings.
    /// @param[in] probeOpts Optional probe override, cancel token, progress callback, and cache.
    /// @return Sorted list of Movie entities with attached primary and sidecar MediaFiles.
    [[nodiscard]] static std::vector<Movie> indexMovies(
        const tfm::file::IFileSystem& fs,
        MediaId sourceId,
        std::string_view rootDir,
        const std::vector<tfm::file::ScannedEntry>& entries,
        const MediaScanSettings& settings,
        const IndexProbeOptions& probeOpts = {});

    /// @brief Group scanned files from a TvShows DataSource into TvShow hierarchies.
    /// @param[in] fs Filesystem seam used for optional NFO and probe reading.
    /// @param[in] sourceId Owning DataSource identifier.
    /// @param[in] rootDir Absolute or mock root directory path.
    /// @param[in] entries Flat scanned file entries under rootDir.
    /// @param[in] settings Grouping, stacking, probe, and NFO settings.
    /// @param[in] probeOpts Optional probe override, cancel token, progress callback, and cache.
    /// @return Sorted list of TvShow entities with Seasons, Episodes, and attached MediaFiles.
    [[nodiscard]] static std::vector<TvShow> indexTvShows(
        const tfm::file::IFileSystem& fs,
        MediaId sourceId,
        std::string_view rootDir,
        const std::vector<tfm::file::ScannedEntry>& entries,
        const MediaScanSettings& settings,
        const IndexProbeOptions& probeOpts = {});

    /// @brief Group scanned files from a Music DataSource into Artists, Albums, and Songs.
    /// @param[in] fs Filesystem seam used for optional NFO/lyrics/probe reading.
    /// @param[in] sourceId Owning DataSource identifier.
    /// @param[in] rootDir Absolute or mock root directory path.
    /// @param[in] entries Flat scanned file entries under rootDir.
    /// @param[in] settings Music layout, sidecar, probe, and NFO settings.
    /// @param[in] probeOpts Optional probe override, cancel token, progress callback, and cache.
    /// @return MusicIndexResult containing artists, albums, and flattened songs.
    [[nodiscard]] static MusicIndexResult indexMusic(
        const tfm::file::IFileSystem& fs,
        MediaId sourceId,
        std::string_view rootDir,
        const std::vector<tfm::file::ScannedEntry>& entries,
        const MediaScanSettings& settings,
        const IndexProbeOptions& probeOpts = {});

    /// @brief Automatically classify and index mixed GenericFiles folders into Movies, TV Shows, and Songs.
    /// @param[in] fs Filesystem seam used for optional NFO/probe reading.
    /// @param[in] sourceId Owning DataSource identifier.
    /// @param[in] rootDir Absolute or mock root directory path.
    /// @param[in] entries Flat scanned file entries under rootDir.
    /// @param[in] settings Grouping, stacking, probe, and NFO settings.
    /// @param[in] probeOpts Optional probe override, cancel token, progress callback, and cache.
    /// @return AutoIndexResult containing extracted movies, TV shows, and songs.
    [[nodiscard]] static AutoIndexResult indexAuto(
        const tfm::file::IFileSystem& fs,
        MediaId sourceId,
        std::string_view rootDir,
        const std::vector<tfm::file::ScannedEntry>& entries,
        const MediaScanSettings& settings,
        const IndexProbeOptions& probeOpts = {});
};

} // namespace tfm::media
