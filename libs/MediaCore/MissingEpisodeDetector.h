/// @file MissingEpisodeDetector.h
/// @brief Zero-Qt TV episode gap detector diffing local files against remote TVDb/TMDb lists.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <vector>

#include "MediaEntities.h"

namespace tfm::media {

/// @struct MissingEpisodeOptions
/// @brief Filter toggles and reference date for MissingEpisodeDetector::detect().
struct MissingEpisodeOptions final {
    bool includeSpecials{false}; ///< Include Season 0 specials in missing diff.
    bool includeUnaired{false};  ///< Include future/unscheduled episodes in missing diff.
    std::string todayIso{};      ///< Deterministic UTC date "YYYY-MM-DD" (empty = no cutoff).
};

/// @struct MissingEpisodeEntry
/// @brief Single episode present in the remote list but absent locally.
struct MissingEpisodeEntry final {
    std::uint16_t seasonNumber{0U};
    std::uint16_t episodeNumber{0U};
    std::string title{};
    std::string aired{};
    bool isSpecial{false};
    bool isUnaired{false};
};

/// @struct MissingEpisodeReport
/// @brief Aggregated result of diffing a local TvShow against remote episode metadata.
struct MissingEpisodeReport final {
    std::string showTitle{};
    std::size_t localCount{0U};
    std::size_t remoteEvaluated{0U};
    std::size_t specialsSkipped{0U};
    std::size_t unairedSkipped{0U};
    std::vector<MissingEpisodeEntry> missing{}; ///< Sorted ascending by (season, episode).
};

/// @class MissingEpisodeDetector
/// @brief Deterministic diff engine for identifying missing TV show episodes.
class MissingEpisodeDetector final {
public:
    /// @brief Diff local TvShow episode files against a scraped remote episode list.
    /// @param[in] localShow Local TV show with seasons/episodes.
    /// @param[in] remoteEpisodes Scraped remote episode list (TVDb/TMDb).
    /// @param[in] opts Specials/unaired toggles and reference date.
    /// @return Sorted, deduplicated MissingEpisodeReport.
    [[nodiscard]] static MissingEpisodeReport detect(
        const TvShow& localShow,
        const std::vector<Episode>& remoteEpisodes,
        const MissingEpisodeOptions& opts = {});
};

} // namespace tfm::media
