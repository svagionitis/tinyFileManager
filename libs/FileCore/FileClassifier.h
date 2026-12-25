/// @file FileClassifier.h
/// @brief Zero-heap, noexcept media/sidecar file classifier and episode tag scanner.
#pragma once

#include <cstddef>
#include <cstdint>

#include <array>
#include <string_view>

#include "FileValueObjects.h"

namespace tfm::file {

/// @struct EpisodeTag
/// @brief Parsed season and episode numbers extracted from a media filename.
struct EpisodeTag final {
    std::uint16_t season{0U};   ///< Season number (e.g. 1 for S01E02).
    std::uint16_t episode{0U};  ///< Episode number (e.g. 2 for S01E02).
};

/// @struct StackMarker
/// @brief Parsed multi-part stacking suffix (e.g. "Movie.CD1" -> base "Movie", part 1).
struct StackMarker final {
    std::string_view baseStem{}; ///< Stem preceding the stacking marker.
    std::uint16_t partNumber{0U};///< 1-based part/disc/CD number.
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

    static constexpr std::size_t kMaxMultiEp{16U};

    /// @brief Parse single or multi-episode tags (S01E01E02, S01E01-E03, S01E01-02, 1x01x02).
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool parseMultiEp(std::string_view fileName,
                                           std::array<EpisodeTag, kMaxMultiEp>& outTags,
                                           std::size_t& outCount) noexcept;

    /// @brief Return the lowercase-comparable extension slice (excluding '.').
    /// @param[in] fileName Filename or path view.
    /// @return Extension view, or empty view if no extension exists.
    [[nodiscard]] static std::string_view extensionOf(std::string_view fileName) noexcept;

    /// @brief Return the filename stem (excluding parent path and final extension).
    /// @param[in] fileName Filename or path view.
    /// @return Stem view.
    [[nodiscard]] static std::string_view stemOf(std::string_view fileName) noexcept;

    /// @brief Parse a trailing multi-part stacking marker (CD1, Part 2, Disc1, DVD1).
    /// @param[in] stem Filename stem without extension.
    /// @param[out] outMarker Populated on success.
    /// @return True if a valid stacking marker was found.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool parseStackMarker(std::string_view stem,
                                               StackMarker& outMarker) noexcept;

    /// @brief Extract a 4-digit release year in [1900, 2099] and preceding title slice.
    /// @param[in] name Folder or filename stem (e.g. "The Matrix (1999)").
    /// @param[out] outTitle Trimmed title slice preceding the year.
    /// @param[out] outYear Extracted 4-digit year.
    /// @return True if a valid release year was found.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool parseYearSuffix(std::string_view name,
                                              std::string_view& outTitle,
                                              std::uint16_t& outYear) noexcept;

    /// @brief Check whether a folder name represents a TV season (Season 01, S02, Specials).
    /// @param[in] folderName Bare directory name.
    /// @param[out] outSeason Parsed season number (0 for Specials).
    /// @return True if folderName is a recognized season directory.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool isSeasonFolder(std::string_view folderName,
                                             std::uint16_t& outSeason) noexcept;

    /// @brief Parse leading track/disc numbering from a music filename stem.
    /// @param[in] stem Audio filename stem (e.g. "01 - Track", "2-03 Song").
    /// @param[out] outDisc Parsed disc number (0 if not present).
    /// @param[out] outTrack Parsed track number.
    /// @param[out] outTitle Remaining song title slice.
    /// @return True if a valid leading track number was parsed.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool parseTrackPrefix(std::string_view stem,
                                               std::uint16_t& outDisc,
                                               std::uint16_t& outTrack,
                                               std::string_view& outTitle) noexcept;
};

} // namespace tfm::file
