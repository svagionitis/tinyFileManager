/// @file TestMissingEpisodes.cpp
/// @brief Unit and edge-case tests for MissingEpisodeDetector.
#include <cstdint>

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "FileTypes.h"
#include "MediaEntities.h"
#include "MissingEpisodeDetector.h"

namespace {

tfm::media::Episode makeEp(std::uint16_t s, std::uint16_t e,
                           const std::string& title,
                           const std::string& aired,
                           bool withFile = false) {
    tfm::media::Episode ep{};
    ep.seasonNumber = s;
    ep.episodeNumber = e;
    ep.title = title;
    ep.aired = aired;
    if (withFile) {
        tfm::media::MediaFile mf{};
        mf.relativePath = "ep.mkv";
        mf.kind = tfm::file::MediaFileKind::Video;
        ep.files.push_back(mf);
    }
    return ep;
}

TEST(MissingEpisodeTests, DetectsMissingSkipsSpecialsAndUnairedAndCountsStubsAsMissing) {
    tfm::media::TvShow show{};
    show.title = "Andor";
    tfm::media::Season s1{};
    s1.seasonNumber = 1U;
    s1.episodes.push_back(makeEp(1U, 1U, "Kassa", "2022-09-21", true));
    // Local stub with empty files must still be reported as missing.
    s1.episodes.push_back(makeEp(1U, 2U, "That Would Be Me", "2022-09-21", false));
    show.seasons.push_back(s1);

    const std::vector<tfm::media::Episode> remote{
        makeEp(1U, 3U, "Reckoning", "2026-12-24"),     // aired == today -> included
        makeEp(1U, 1U, "Kassa", "2022-09-21"),         // present locally
        makeEp(1U, 2U, "That Would Be Me", "2022-09-21"), // local stub -> missing
        makeEp(1U, 2U, "Dup Entry", "2022-09-21"),     // duplicate remote -> deduplicated
        makeEp(0U, 1U, "Special 1", "2022-10-01"),     // special
        makeEp(2U, 1U, "Future", "2027-01-01"),        // unaired future
        makeEp(2U, 2U, "TBD", "")                      // unscheduled unaired
    };

    tfm::media::MissingEpisodeOptions opts{};
    opts.todayIso = "2026-12-24";
    const auto rDefault{tfm::media::MissingEpisodeDetector::detect(show, remote, opts)};
    EXPECT_EQ(rDefault.showTitle, "Andor");
    EXPECT_EQ(rDefault.localCount, 1U);
    EXPECT_EQ(rDefault.remoteEvaluated, 6U);
    EXPECT_EQ(rDefault.specialsSkipped, 1U);
    EXPECT_EQ(rDefault.unairedSkipped, 2U);
    ASSERT_EQ(rDefault.missing.size(), 2U);
    EXPECT_EQ(rDefault.missing[0U].episodeNumber, 2U);
    EXPECT_EQ(rDefault.missing[1U].episodeNumber, 3U);

    // Toggle both specials and unaired ON -> all 5 missing sorted ascending by (S, E).
    opts.includeSpecials = true;
    opts.includeUnaired = true;
    const auto rAll{tfm::media::MissingEpisodeDetector::detect(show, remote, opts)};
    EXPECT_EQ(rAll.specialsSkipped, 0U);
    EXPECT_EQ(rAll.unairedSkipped, 0U);
    ASSERT_EQ(rAll.missing.size(), 5U);
    EXPECT_EQ(rAll.missing[0U].seasonNumber, 0U);
    EXPECT_TRUE(rAll.missing[0U].isSpecial);
    EXPECT_EQ(rAll.missing[3U].seasonNumber, 2U);
    EXPECT_TRUE(rAll.missing[3U].isUnaired);
    EXPECT_EQ(rAll.missing[4U].episodeNumber, 2U);
    EXPECT_TRUE(rAll.missing[4U].isUnaired);
}

TEST(MissingEpisodeTests, HandlesEmptyInputsGracefully) {
    tfm::media::TvShow emptyShow{};
    emptyShow.title = "Empty";
    const auto rEmpty{tfm::media::MissingEpisodeDetector::detect(emptyShow, {}, {})};
    EXPECT_EQ(rEmpty.localCount, 0U);
    EXPECT_EQ(rEmpty.remoteEvaluated, 0U);
    EXPECT_TRUE(rEmpty.missing.empty());
}

} // namespace
