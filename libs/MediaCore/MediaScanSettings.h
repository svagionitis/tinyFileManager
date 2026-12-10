/// @file MediaScanSettings.h
/// @brief tinyMediaManager-inspired media grouping, sidecar, and title-cleaning settings.
#pragma once

#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "FileTypes.h"
#include "IFileSystem.h"

namespace tfm::media {

/// @enum MusicLayoutMode
/// @brief Expected directory hierarchy under a Music DataSource.
enum class MusicLayoutMode : std::uint8_t {
    Auto = 0U,        ///< Detect Artist/Album/(Disc)/Track, Album/Track, or Flat automatically.
    ArtistAlbumTrack, ///< Enforce Artist/Album/[Disc N/]Track hierarchy.
    AlbumTrack,       ///< Enforce Album/Track hierarchy (no Artist folder).
    FlatTracks        ///< Treat all audio files as standalone tracks.
};

/// @struct MediaScanSettings
/// @brief Client-configurable rules for grouping Movies, TV Shows, and Music libraries.
struct MediaScanSettings final {
    std::vector<std::string> extrasFolderNames{
        "extras", "extra", "featurettes", "behind the scenes",
        "deleted scenes", "interviews", "bonus"};
    std::vector<std::string> trailerFolderNames{"trailers", "trailer"};
    std::vector<std::string> subtitleFolderNames{"subs", "subtitles", "sub"};
    std::vector<std::string> artworkFolderNames{
        "extrafanart", "extrathumbs", "artwork", "scans", "covers"};
    std::vector<std::string> cleanTitleTokens{
        "2160p", "1080p", "720p", "4k", "bluray", "web-dl",
        "webrip", "x264", "x265", "hevc", "hdr", "remux"};

    std::uint64_t minVideoSizeBytes{0U};
    std::uint64_t minAudioSizeBytes{0U};
    MusicLayoutMode musicLayout{MusicLayoutMode::Auto};
    bool enableStacking{true};
    bool detectDiscFolders{true};
    bool ignoreSamples{true};
    bool parseNfoOnScan{true};
    bool attachMusicSidecars{true};
    bool probeMediaOnScan{false};

    /// @brief Check if a folder name matches any entry in a list (ASCII case-insensitive).
    /// @param[in] name Bare folder name.
    /// @param[in] list List of configured folder names.
    /// @return True if name matches any entry.
    [[nodiscard]] static bool matchesFolderList(std::string_view name,
                                                const std::vector<std::string>& list) noexcept;

    /// @brief Clean a raw folder/filename stem by stripping release tokens and normalizing dots/underscores.
    /// @param[in] raw Raw folder or filename stem.
    /// @return Cleaned display title.
    [[nodiscard]] std::string cleanTitle(std::string_view raw) const;

    /// @brief Load MediaScanSettings from a key=value config file via IFileSystem.
    /// @param[in] fs Filesystem seam.
    /// @param[in] path Config file path.
    /// @param[out] outSettings Populated with defaults merged with parsed values.
    /// @return FileError::Ok on success, or an error code on read failure.
    [[nodiscard]] static tfm::file::FileError load(const tfm::file::IFileSystem& fs,
                                                   std::string_view path,
                                                   MediaScanSettings& outSettings);

    /// @brief Persist MediaScanSettings atomically via IFileSystem::writeAtomic().
    /// @param[in] fs Filesystem seam.
    /// @param[in] path Destination config file path.
    /// @param[in] settings Settings to serialize.
    /// @return FileError::Ok on success, or an error code on write failure.
    [[nodiscard]] static tfm::file::FileError save(tfm::file::IFileSystem& fs,
                                                   std::string_view path,
                                                   const MediaScanSettings& settings);
};

} // namespace tfm::media
