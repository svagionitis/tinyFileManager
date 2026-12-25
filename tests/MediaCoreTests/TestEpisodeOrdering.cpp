/// @file TestEpisodeOrdering.cpp
/// @brief Unit and collision edge-case tests for EpisodeOrdering.
#include <cstdint>

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "EpisodeOrdering.h"
#include "MediaEntities.h"

namespace {

tfm::media::Episode makeEp(std::uint16_t s, std::uint16_t e, const std::string& title) {
    tfm::media::Episode ep{};
    ep.seasonNumber = s;
    ep.episodeNumber = e;
    ep.title = title;
    return ep;
}

TEST(EpisodeOrderingTests, ParsesAndFormatsAllOrderSlugs) {
    const std::vector<std::pair<std::string, tfm::media::EpisodeOrder>> cases{
        {"aired", tfm::media::EpisodeOrder::Aired},
        {"DVD", tfm::media::EpisodeOrder::Dvd},
        {"Absolute", tfm::media::EpisodeOrder::Absolute},
        {"streaming", tfm::media::EpisodeOrder::Streaming},
        {"DIGITAL", tfm::media::EpisodeOrder::Digital}
    };
    for (const auto& c : cases) {
        tfm::media::EpisodeOrder parsed{};
        ASSERT_TRUE(tfm::media::EpisodeOrdering::parseOrder(c.first, parsed));
        EXPECT_EQ(parsed, c.second);
        EXPECT_FALSE(tfm::media::EpisodeOrdering::orderSlug(parsed).empty());
    }
    tfm::media::EpisodeOrder bad{};
    EXPECT_FALSE(tfm::media::EpisodeOrdering::parseOrder("chronological", bad));
}

TEST(EpisodeOrderingTests, ComparesAndRemapsAiredToAbsoluteOrder) {
    tfm::media::TvShow show{};
    show.title = "Anime";
    tfm::media::Season s1{};
    s1.seasonNumber = 1U;
    s1.episodes = {makeEp(1U, 1U, "Ep1"), makeEp(1U, 2U, "Ep2")};
    tfm::media::Season s2{};
    s2.seasonNumber = 2U;
    s2.episodes = {makeEp(2U, 1U, "Ep3")};
    show.seasons = {s1, s2};

    tfm::media::EpisodeGroup absGroup{};
    absGroup.order = tfm::media::EpisodeOrder::Absolute;
    absGroup.entries = {
        {1U, 1U, 1U, 1U},
        {2U, 1U, 1U, 3U}
    };

    const auto diffs{tfm::media::EpisodeOrdering::compareOrders(show, absGroup)};
    ASSERT_EQ(diffs.size(), 3U);
    EXPECT_FALSE(diffs[0U].changed);
    EXPECT_FALSE(diffs[1U].changed); // unmapped retains original
    EXPECT_TRUE(diffs[2U].changed);
    EXPECT_EQ(diffs[2U].targetSeason, 1U);
    EXPECT_EQ(diffs[2U].targetEpisode, 3U);

    tfm::media::TvShow remapped{};
    ASSERT_TRUE(tfm::media::EpisodeOrdering::remapShow(show, absGroup, remapped));
    ASSERT_EQ(remapped.seasons.size(), 1U);
    EXPECT_EQ(remapped.seasons[0U].seasonNumber, 1U);
    ASSERT_EQ(remapped.seasons[0U].episodes.size(), 3U);
    EXPECT_EQ(remapped.seasons[0U].episodes[2U].title, "Ep3");
    EXPECT_EQ(remapped.seasons[0U].episodes[2U].episodeNumber, 3U);
    // Original input remains unchanged.
    EXPECT_EQ(show.seasons.size(), 2U);
}

TEST(EpisodeOrderingTests, RejectsTargetCollisionsAndHandlesEmptyInputs) {
    tfm::media::TvShow show{};
    tfm::media::Season s1{};
    s1.seasonNumber = 1U;
    s1.episodes = {makeEp(1U, 1U, "A"), makeEp(1U, 2U, "B")};
    show.seasons = {s1};

    tfm::media::EpisodeGroup collide{};
    collide.entries = {{1U, 1U, 1U, 1U}, {1U, 2U, 1U, 1U}};
    tfm::media::TvShow out{};
    EXPECT_FALSE(tfm::media::EpisodeOrdering::remapShow(show, collide, out));

    tfm::media::TvShow empty{};
    EXPECT_TRUE(tfm::media::EpisodeOrdering::compareOrders(empty, {}).empty());
    ASSERT_TRUE(tfm::media::EpisodeOrdering::remapShow(empty, {}, out));
    EXPECT_TRUE(out.seasons.empty());
}

} // namespace
