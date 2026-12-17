/// @file MediaLibraryIndexer.h
/// @brief tinyMediaManager-style media entity indexer for Movies, TV Shows, and Music.
#pragma once

#include <string_view>
#include <vector>

#include "FileScanner.h"
#include "IFileSystem.h"
#include "MediaEntities.h"
#include "MediaScanSettings.h"
#include "MediaValueObjects.h"

namespace tfm::media {

class IMediaProbe;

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
///          Artist/Album/Disc/Track layouts, and optional NFO XML hydration.
class MediaLibraryIndexer final {
public:
    /// @brief Group scanned files from a Movies DataSource into Movie entities.
    /// @param[in] fs Filesystem seam used for optional NFO reading.
    /// @param[in] sourceId Owning DataSource identifier.
    /// @param[in] rootDir Absolute or mock root directory path.
    /// @param[in] entries Flat scanned file entries under rootDir.
    /// @param[in] settings Grouping, stacking, disc, and NFO settings.
    /// @param[in] probe Optional IMediaProbe override (defaults to CompositeMediaProbe when null).
    /// @return Sorted list of Movie entities with attached primary and sidecar MediaFiles.
    [[nodiscard]] static std::vector<Movie> indexMovies(
        const tfm::file::IFileSystem& fs,
        MediaId sourceId,
        std::string_view rootDir,
        const std::vector<tfm::file::ScannedEntry>& entries,
        const MediaScanSettings& settings,
        const IMediaProbe* probe = nullptr);

    /// @brief Group scanned files from a TvShows DataSource into TvShow hierarchies.
    /// @param[in] fs Filesystem seam used for optional NFO reading.
    /// @param[in] sourceId Owning DataSource identifier.
    /// @param[in] rootDir Absolute or mock root directory path.
    /// @param[in] entries Flat scanned file entries under rootDir.
    /// @param[in] settings Grouping, stacking, and NFO settings.
    /// @param[in] probe Optional IMediaProbe override (defaults to CompositeMediaProbe when null).
    /// @return Sorted list of TvShow entities with Seasons, Episodes, and attached MediaFiles.
    [[nodiscard]] static std::vector<TvShow> indexTvShows(
        const tfm::file::IFileSystem& fs,
        MediaId sourceId,
        std::string_view rootDir,
        const std::vector<tfm::file::ScannedEntry>& entries,
        const MediaScanSettings& settings,
        const IMediaProbe* probe = nullptr);

    /// @brief Group scanned files from a Music DataSource into Artists, Albums, and Songs.
    /// @param[in] fs Filesystem seam used for optional NFO/lyrics reading.
    /// @param[in] sourceId Owning DataSource identifier.
    /// @param[in] rootDir Absolute or mock root directory path.
    /// @param[in] entries Flat scanned file entries under rootDir.
    /// @param[in] settings Music layout, sidecar, and NFO settings.
    /// @param[in] probe Optional IMediaProbe override (defaults to CompositeMediaProbe when null).
    /// @return MusicIndexResult containing artists, albums, and flattened songs.
    [[nodiscard]] static MusicIndexResult indexMusic(
        const tfm::file::IFileSystem& fs,
        MediaId sourceId,
        std::string_view rootDir,
        const std::vector<tfm::file::ScannedEntry>& entries,
        const MediaScanSettings& settings,
        const IMediaProbe* probe = nullptr);

    /// @brief Automatically classify and index mixed GenericFiles folders into Movies, TV Shows, and Songs.
    /// @param[in] fs Filesystem seam used for optional NFO/probe reading.
    /// @param[in] sourceId Owning DataSource identifier.
    /// @param[in] rootDir Absolute or mock root directory path.
    /// @param[in] entries Flat scanned file entries under rootDir.
    /// @param[in] settings Grouping, stacking, probe, and NFO settings.
    /// @param[in] probe Optional IMediaProbe override (defaults to CompositeMediaProbe when null).
    /// @return AutoIndexResult containing extracted movies, TV shows, and songs.
    [[nodiscard]] static AutoIndexResult indexAuto(
        const tfm::file::IFileSystem& fs,
        MediaId sourceId,
        std::string_view rootDir,
        const std::vector<tfm::file::ScannedEntry>& entries,
        const MediaScanSettings& settings,
        const IMediaProbe* probe = nullptr);
};

} // namespace tfm::media
