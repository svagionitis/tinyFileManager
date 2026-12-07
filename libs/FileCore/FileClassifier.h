/// @file FileClassifier.h
/// @brief Zero-heap, noexcept media/sidecar file classifier and episode tag scanner.
#pragma once

#include <cstdint>

#include <string_view>

#include "FileValueObjects.h"

namespace tfm::file {

/// @struct EpisodeTag
/// @brief Parsed season and episode numbers extracted from a media filename.
struct EpisodeTag final {
    std::uint16_t season{0U};   ///< Season number (e.g. 1 for S01E02).
    std::uint16_t episode{0U};  ///< Episode number (e.g. 2 for S01E02).
};

/// @class FileClassifier
/// @brief Deterministic, zero-heap classifier for primary media files, sidecars, and generic files.
/// @details Uses hand-written ASCII scans (zero std::regex, zero heap allocation) so
///          high-throughput directory scans satisfy CERT ERR55-CPP and STR37-C.
class FileClassifier final {
public:
    /// @brief Classify a bare filename or path by extension and naming heuristics.
    /// @param[in] fileName Filename or path view.
    /// @return Classified MediaFileKind.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static MediaFileKind classify(std::string_view fileName) noexcept;

    /// @brief Check whether a filename stem indicates a trailer sidecar.
    /// @param[in] stem Filename without extension.
    /// @return True if stem ends with "-trailer", ".trailer", or "_trailer".
    [[nodiscard]] static bool isTrailerStem(std::string_view stem) noexcept;

    /// @brief Check whether a filename stem indicates a sample clip.
    /// @param[in] stem Filename without extension.
    /// @return True if stem ends with "-sample", ".sample", or "_sample".
    [[nodiscard]] static bool isSampleStem(std::string_view stem) noexcept;

    /// @brief Extract a 2- or 3-letter ISO language tag from a subtitle filename (e.g. movie.en.srt).
    /// @param[in] fileName Subtitle filename view.
    /// @return Language tag slice into fileName, or empty view if absent.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static std::string_view extractLangTag(std::string_view fileName) noexcept;

    /// @brief Parse an SxxEyy or SxEyy or NxNN episode marker from a filename.
    /// @param[in] fileName Filename view to scan.
    /// @param[out] outTag Populated on success.
    /// @return True if a valid season/episode tag was found; false otherwise.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool parseEpisodeTag(std::string_view fileName,
                                              EpisodeTag& outTag) noexcept;

    /// @brief Return the lowercase-comparable extension slice (excluding '.').
    /// @param[in] fileName Filename or path view.
    /// @return Extension view, or empty view if no extension exists.
    [[nodiscard]] static std::string_view extensionOf(std::string_view fileName) noexcept;

    /// @brief Return the filename stem (excluding parent path and final extension).
    /// @param[in] fileName Filename or path view.
    /// @return Stem view.
    [[nodiscard]] static std::string_view stemOf(std::string_view fileName) noexcept;
};

} // namespace tfm::file
