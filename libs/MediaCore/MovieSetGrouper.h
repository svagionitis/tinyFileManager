/// @file MovieSetGrouper.h
/// @brief Zero-Qt deterministic grouping of Movie entities into sorted MovieSet collections.
#pragma once

#include <cstddef>

#include <vector>

#include "MediaEntities.h"

namespace tfm::media {

/// @struct MovieSetGroup
/// @brief A MovieSet paired with indices into the source Movie vector.
struct MovieSetGroup final {
    MovieSet set{};
    std::vector<std::size_t> movieIndices{};
};

/// @class MovieSetGrouper
/// @brief Groups movies by trimmed case-insensitive Movie::setName and sorts deterministically.
class MovieSetGrouper final {
public:
    /// @brief Group movies into sorted MovieSetGroup buckets.
    /// @param[in] movies Source movie list.
    /// @param[in] existingSets Optional persisted MovieSet records to preserve ID/overview/artwork.
    /// @return Sorted vector of non-empty MovieSetGroup entries.
    [[nodiscard]] static std::vector<MovieSetGroup> groupMovies(
        const std::vector<Movie>& movies,
        const std::vector<MovieSet>& existingSets = {});
};

} // namespace tfm::media
