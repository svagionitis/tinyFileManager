/// @file EpisodeOrdering.h
/// @brief Zero-Qt TV episode ordering model, comparison diff, and collision-safe remapper.
#pragma once

#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "MediaEntities.h"

namespace tfm::media {

/// @enum EpisodeOrder
/// @brief Supported TV episode numbering schemes.
enum class EpisodeOrder : std::uint8_t {
    Aired = 0U, ///< Original broadcast order.
    Dvd,        ///< Physical DVD release order.
    Absolute,   ///< Continuous single-season numbering (Season 1).
    Streaming,  ///< Streaming platform release order.
    Digital     ///< Digital storefront release order.
};

/// @struct EpisodeGroupEntry
/// @brief Single source-to-target (season, episode) mapping rule.
struct EpisodeGroupEntry final {
    std::uint16_t sourceSeason{0U};
    std::uint16_t sourceEpisode{0U};
    std::uint16_t targetSeason{0U};
    std::uint16_t targetEpisode{0U};
};

/// @struct EpisodeGroup
/// @brief Named alternate ordering table for a TvShow.
struct EpisodeGroup final {
    std::string id{};
    std::string name{};
    EpisodeOrder order{EpisodeOrder::Aired};
    std::vector<EpisodeGroupEntry> entries{};
    bool truncated{false}; ///< True when remote pagination hit its page cap.
};

/// @struct EpisodeOrderDiff
/// @brief Side-by-side comparison entry between current and target episode numbering.
struct EpisodeOrderDiff final {
    std::string title{};
    std::uint16_t sourceSeason{0U};
    std::uint16_t sourceEpisode{0U};
    std::uint16_t targetSeason{0U};
    std::uint16_t targetEpisode{0U};
    bool changed{false};
};

/// @class EpisodeOrdering
/// @brief Compares and remaps TvShow episode numbers across Aired/DVD/Absolute/Streaming/Digital orders.
class EpisodeOrdering final {
public:
    /// @brief Return canonical lowercase slug for an EpisodeOrder.
    [[nodiscard]] static std::string_view orderSlug(EpisodeOrder order) noexcept;

    /// @brief Parse an EpisodeOrder slug case-insensitively.
    [[nodiscard]] static bool parseOrder(std::string_view slug, EpisodeOrder& outOrder) noexcept;

    /// @brief Compare a TvShow's current (S, E) numbering against an EpisodeGroup.
    [[nodiscard]] static std::vector<EpisodeOrderDiff> compareOrders(const TvShow& localShow,
                                                                     const EpisodeGroup& group);

    /// @brief Non-destructively remap a TvShow into sorted Season buckets using group.
    /// @return True on success; false if two episodes collide on the same target (S, E).
    [[nodiscard]] static bool remapShow(const TvShow& localShow,
                                        const EpisodeGroup& group,
                                        TvShow& outShow);
};

} // namespace tfm::media
