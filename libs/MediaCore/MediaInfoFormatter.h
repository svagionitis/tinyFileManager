/// @file MediaInfoFormatter.h
/// @brief Pure C++17 human-readable technical media info formatter for GUI, TUI, and CLI.
#pragma once

#include <string>
#include <vector>

#include "MediaEntities.h"

namespace tfm::media {

/// @class MediaInfoFormatter
/// @brief Formats Movie, Song, and TechInfo records into deterministic ASCII detail lines.
/// @details Strictly zero-Qt and locale-independent (CERT STR37-C). Shared across Tier 2 Qt
///          adapters, Tier 3 TUI Inspector, and CLI reporting.
class MediaInfoFormatter final {
public:
    /// @brief Format a single TechInfo record into ordered human-readable lines.
    /// @param[in] tech Probed container, video, audio, subtitle, 3D, and disc metadata.
    /// @return Non-empty vector of formatted lines (returns "(Not probed)" if tech is empty).
    [[nodiscard]] static std::vector<std::string> formatTechInfo(const TechInfo& tech);

    /// @brief Format full metadata and technical probe details for a Movie.
    /// @param[in] movie Movie entity with associated MediaFile entries.
    /// @return Multi-line human-readable detail text for Inspector views.
    [[nodiscard]] static std::string formatMovieDetails(const Movie& movie);

    /// @brief Format full track metadata and audio technical probe details for a Song.
    /// @param[in] song Song entity with associated audio MediaFile.
    /// @return Multi-line human-readable detail text for Inspector views.
    [[nodiscard]] static std::string formatSongDetails(const Song& song);

    /// @brief Format full series summary and primary episode technical details for a TvShow.
    /// @param[in] show TvShow entity with seasons and episodes.
    /// @return Multi-line human-readable detail text for Inspector views.
    [[nodiscard]] static std::string formatShowDetails(const TvShow& show);
};

} // namespace tfm::media
