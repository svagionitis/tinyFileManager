/// @file BatchMediaRunner.h
/// @brief Cooperative batch NFO rewrite and rename executor for MediaCore entities.
#pragma once

#include <cstddef>
#include <cstdint>

#include <functional>
#include <string_view>
#include <vector>

#include "CancelToken.h"
#include "IFileSystem.h"
#include "MediaEntities.h"
#include "NfoCodec.h"
#include "NfoNamingPolicy.h"

namespace tfm::media {

/// @enum BatchJobKind
/// @brief Supported batch background job categories.
enum class BatchJobKind : std::uint8_t {
    WriteNfo = 0U,
    Rename,
    Scrape
};

/// @struct BatchRunResult
/// @brief Aggregate outcome of a BatchMediaRunner batch execution.
struct BatchRunResult final {
    std::size_t totalItems{0U};
    std::size_t succeeded{0U};
    std::size_t failed{0U};
    bool canceled{false};
};

/// @class BatchMediaRunner
/// @brief Executes batch NFO sidecar writes and batch renames with cooperative cancellation.
class BatchMediaRunner final {
public:
    using ProgressFn =
        std::function<void(std::size_t done, std::size_t total, std::string_view label)>;

    /// @brief Atomically write Kodi `.nfo` sidecars alongside each movie's primary video file.
    /// @param[in,out] fs Filesystem seam.
    /// @param[in] rootDir Library root directory containing the movies.
    /// @param[in] movies Movie entities to serialize.
    /// @param[in] cancel Cooperative cancellation token checked before each movie.
    /// @param[in] onProgress Optional progress callback.
    /// @return BatchRunResult with succeeded/failed counts and cancellation status.
    [[nodiscard]] static BatchRunResult writeMovieNfos(
        tfm::file::IFileSystem& fs,
        std::string_view rootDir,
        const std::vector<Movie>& movies,
        const tfm::file::CancelToken& cancel,
        const ProgressFn& onProgress = {},
        const NfoWriteOpts& nfoOpts = {},
        const NfoNamingPolicy& namingPolicy = {});

    /// @brief Build and optionally apply RenamerEngine plans across a batch of movies.
    /// @param[in,out] fs Filesystem seam.
    /// @param[in] rootDir Library root directory.
    /// @param[in] movies Movie entities to rename.
    /// @param[in] tmpl Renamer template string (e.g. "${title} (${year})").
    /// @param[in] applyChanges When false, performs dry-run validation only.
    /// @param[in] cancel Cooperative cancellation token.
    /// @param[in] onProgress Optional progress callback.
    /// @return BatchRunResult with succeeded/failed counts and cancellation status.
    [[nodiscard]] static BatchRunResult renameMovies(
        tfm::file::IFileSystem& fs,
        std::string_view rootDir,
        const std::vector<Movie>& movies,
        std::string_view tmpl,
        bool applyChanges,
        const tfm::file::CancelToken& cancel,
        const ProgressFn& onProgress = {},
        std::string_view journalPath = {});

    /// @brief Atomically write tvshow.nfo and <episodeStem>.nfo sidecars for TV shows.
    [[nodiscard]] static BatchRunResult writeShowNfos(
        tfm::file::IFileSystem& fs,
        std::string_view rootDir,
        const std::vector<TvShow>& shows,
        const tfm::file::CancelToken& cancel,
        const ProgressFn& onProgress = {},
        const NfoWriteOpts& nfoOpts = {});

    /// @brief Build and optionally apply RenamerEngine plans across TV episodes.
    [[nodiscard]] static BatchRunResult renameEpisodes(
        tfm::file::IFileSystem& fs,
        std::string_view rootDir,
        const std::vector<TvShow>& shows,
        std::string_view fileTmpl,
        bool applyChanges,
        const tfm::file::CancelToken& cancel,
        const ProgressFn& onProgress = {},
        std::string_view journalPath = {});
};

} // namespace tfm::media
