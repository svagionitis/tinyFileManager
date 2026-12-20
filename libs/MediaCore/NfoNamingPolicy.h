/// @file NfoNamingPolicy.h
/// @brief Pure C++17 zero-Qt configurable NFO filename and optical-disc placement policy.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "MediaEntities.h"

namespace tfm::media {

/// @enum MovieNfoFilename
/// @brief Supported movie NFO filename conventions (multi-selectable).
enum class MovieNfoFilename : std::uint8_t {
    FilenameNfo = 0U,  ///< <stem>.nfo (strips CD1/Part 1/Disc 1 stacking suffixes).
    MovieNfo,          ///< movie.nfo in movie root folder.
    DiscFolderNfo,     ///< VIDEO_TS.nfo (DVD) or index.nfo (Blu-ray); falls back to <stem>.nfo.
    DirectoryNfo       ///< <folder>.nfo named after the movie's immediate directory.
};

/// @enum DiscNfoPlacement
/// @brief Placement strategy for DVD (VIDEO_TS) and Blu-ray (BDMV) NFO files.
enum class DiscNfoPlacement : std::uint8_t {
    DiscSubfolder = 0U,  ///< Kodi standard: VIDEO_TS/VIDEO_TS.nfo and BDMV/index.nfo.
    MovieRoot            ///< Flat movie root: <movieDir>/VIDEO_TS.nfo and <movieDir>/index.nfo.
};

/// @enum DiscLayoutKind
/// @brief Detected optical-disc folder or image layout for a relative media path.
enum class DiscLayoutKind : std::uint8_t {
    None = 0U,
    DvdVideoTs,
    BluRayBdmv,
    IsoImage
};

/// @struct NfoNamingPolicy
/// @brief Configurable movie NFO naming, optical-disc placement, and multi-movie dir guard.
struct NfoNamingPolicy final {
    static constexpr std::size_t kMaxFilenames{4U};

    std::vector<MovieNfoFilename> movieFilenames{MovieNfoFilename::FilenameNfo};
    DiscNfoPlacement discPlacement{DiscNfoPlacement::DiscSubfolder};
    bool skipGenericForMultiMovieDir{true};

    /// @brief Detect optical-disc layout from a relative path (zero-heap, noexcept).
    /// @param[in] relPath POSIX or Windows-separated relative path.
    /// @return Detected DiscLayoutKind.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static DiscLayoutKind detectDiscLayout(std::string_view relPath) noexcept;

    /// @brief Return canonical ASCII slug for MovieNfoFilename (zero-heap, noexcept).
    [[nodiscard]] static std::string_view filenameSlug(MovieNfoFilename kind) noexcept;

    /// @brief Parse MovieNfoFilename from ASCII slug case-insensitively (zero-heap, noexcept).
    [[nodiscard]] static bool parseFilenameSlug(std::string_view text,
                                                MovieNfoFilename& out) noexcept;

    /// @brief Return canonical ASCII slug for DiscNfoPlacement (zero-heap, noexcept).
    [[nodiscard]] static std::string_view placementSlug(DiscNfoPlacement placement) noexcept;

    /// @brief Parse DiscNfoPlacement from ASCII slug case-insensitively (zero-heap, noexcept).
    [[nodiscard]] static bool parsePlacement(std::string_view text,
                                             DiscNfoPlacement& out) noexcept;

    /// @brief Return the canonical movie root directory for a primary relative path.
    /// @details Strips VIDEO_TS/... and BDMV/... disc subtrees so disc movies resolve
    ///          to their logical movie folder.
    [[nodiscard]] static std::string movieRootDirOf(std::string_view relPath);

    /// @brief Strip trailing stacking suffix (CD1, Part 1, Disc 2) from a filename stem.
    [[nodiscard]] static std::string_view stripStackingSuffix(std::string_view stem) noexcept;

    /// @brief Resolve deduplicated, validated relative NFO destination paths for a Movie.
    /// @param[in] movie Target Movie entity.
    /// @param[in] policy Naming and disc placement policy.
    /// @param[in] isMultiMovieDir True when multiple movies share the same parent folder.
    /// @return Ordered, deduplicated POSIX relative paths (empty if movie has no valid file).
    [[nodiscard]] static std::vector<std::string> resolveMoviePaths(
        const Movie& movie,
        const NfoNamingPolicy& policy,
        bool isMultiMovieDir = false);

    /// @brief Choose the highest-priority existing NFO relative path for a Movie.
    /// @param[in] nfoRelPaths Candidate NFO relative paths attached to the movie.
    /// @param[in] movie Target Movie entity.
    /// @param[in] policy Naming policy determining preferred priority.
    /// @return Selected relative path, or empty string if nfoRelPaths is empty.
    [[nodiscard]] static std::string selectPrimaryNfo(
        const std::vector<std::string>& nfoRelPaths,
        const Movie& movie,
        const NfoNamingPolicy& policy);
};

} // namespace tfm::media
