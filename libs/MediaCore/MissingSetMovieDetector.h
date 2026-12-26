/// @file MissingSetMovieDetector.h
/// @brief Zero-Qt detector diffing local catalog movies against a scraped collection list.
#pragma once

#include <cstdint>

#include <vector>

#include "MediaEntities.h"

namespace tfm::media {

/// @struct MissingSetMovieOpts
/// @brief Filtering options for MissingSetMovieDetector::detect().
struct MissingSetMovieOpts final {
    bool includeUnreleased{true};  ///< Include future-year entries when true.
    std::uint16_t currentYear{0U}; ///< Cutoff year when includeUnreleased is false (0 = disabled).
};

/// @class MissingSetMovieDetector
/// @brief Computes deterministic missing movies for a MovieSet using TMDb ID and title/year matching.
class MissingSetMovieDetector final {
public:
    /// @brief Return deduplicated, sorted movies present in collectionMovies but absent locally.
    [[nodiscard]] static std::vector<Movie> detect(
        const std::vector<Movie>& localMovies,
        const std::vector<Movie>& collectionMovies,
        const MissingSetMovieOpts& opts = {});
};

} // namespace tfm::media
