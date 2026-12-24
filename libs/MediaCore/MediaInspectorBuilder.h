/// @file MediaInspectorBuilder.h
/// @brief Pure C++17 structured inspector view data builder for Movies, TV Shows, and Songs.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "MediaEntities.h"

namespace tfm::file {
class IFileSystem;
} // namespace tfm::file

namespace tfm::media {

/// @struct ExternalLink
/// @brief Validated allow-listed external HTTPS link for a media entity.
struct ExternalLink final {
    std::string label{}; ///< Display label (e.g. "IMDb", "TMDb", "TVDb").
    std::string url{};   ///< Strict allow-listed HTTPS URL.
};

/// @struct CastCard
/// @brief Compact cast member display card for the Visual Inspector strip.
struct CastCard final {
    std::string name{};      ///< Actor display name.
    std::string role{};      ///< Character name or crew role.
    std::string thumbPath{}; ///< Resolved local headshot path (empty if uncached).
};

/// @struct InspectorViewData
/// @brief Structured snapshot driving Tier 3 visual inspector widgets without Qt in Core.
struct InspectorViewData final {
    std::string heading{};                   ///< Primary display title.
    std::string subheading{};                ///< Secondary summary (year, cert, runtime / artist).
    std::string detailsText{};               ///< Full formatted technical details (MediaInfoFormatter).
    std::string posterPath{};                ///< Resolved local poster/thumb path (empty if missing).
    std::string fanartPath{};                ///< Resolved local fanart backdrop path (empty if missing).
    std::vector<ExternalLink> externalLinks{}; ///< Validated https:// external provider links.
    std::vector<CastCard> castCards{};       ///< Bounded cast list (<= kMaxCastCards).
    std::string primaryMediaPath{};          ///< Full local path to primary media file.
    std::string mediaFolderPath{};           ///< Parent directory of primary media file.
};

/// @class MediaInspectorBuilder
/// @brief Builds safe, bounded InspectorViewData records from Movie, TvShow, and Song entities.
class MediaInspectorBuilder final {
public:
    static constexpr std::size_t kMaxCastCards{20U};
    static constexpr std::size_t kMaxIdLen{64U};

    /// @brief Validate and build an allow-listed HTTPS external provider URL.
    /// @param[in] ext ExternalId record from an entity.
    /// @param[in] isTvShow True for TV series URLs (/tv/), false for movies (/movie/).
    /// @param[out] outLink Populated on valid allow-listed ID.
    /// @return True if ID passed strict charset validation; false otherwise.
    [[nodiscard]] static bool buildExternalLink(const ExternalId& ext,
                                                bool isTvShow,
                                                ExternalLink& outLink);

    /// @brief Build InspectorViewData for a Movie entity.
    /// @param[in] movie Source movie entity.
    /// @param[in] libraryRoot Root path of the owning DataSource (may be empty).
    /// @param[in] fs Optional read-only filesystem seam for checking local files/headshots.
    /// @return Populated InspectorViewData.
    [[nodiscard]] static InspectorViewData fromMovie(const Movie& movie,
                                                     std::string_view libraryRoot,
                                                     const tfm::file::IFileSystem* fs = nullptr);

    /// @brief Build InspectorViewData for a TvShow entity.
    /// @param[in] show Source TV show entity.
    /// @param[in] libraryRoot Root path of the owning DataSource (may be empty).
    /// @param[in] fs Optional read-only filesystem seam for checking local files/headshots.
    /// @return Populated InspectorViewData.
    [[nodiscard]] static InspectorViewData fromTvShow(const TvShow& show,
                                                      std::string_view libraryRoot,
                                                      const tfm::file::IFileSystem* fs = nullptr);

    /// @brief Build InspectorViewData for a Song entity.
    /// @param[in] song Source song entity.
    /// @param[in] libraryRoot Root path of the owning DataSource (may be empty).
    /// @param[in] fs Optional read-only filesystem seam for checking local files.
    /// @return Populated InspectorViewData.
    [[nodiscard]] static InspectorViewData fromSong(const Song& song,
                                                    std::string_view libraryRoot,
                                                    const tfm::file::IFileSystem* fs = nullptr);
};

} // namespace tfm::media
