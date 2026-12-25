/// @file TestFileClassifierZeroHeap.cpp
/// @brief Zero-heap verification (CERT ERR55-CPP) and functional tests for FileClassifier.

#include <cstddef>
#include <cstdint>

#include <array>
#include <string_view>

#include <gtest/gtest.h>

#include "FileClassifier.h"
#include "FileValueObjects.h"
#include "ZeroHeapGuard.h"

namespace {

TEST(FileClassifierTests, ClassifiesMediaSidecarsAndGenericFiles) {
    using tfm::file::FileClassifier;
    using tfm::file::MediaFileKind;

    EXPECT_EQ(FileClassifier::classify("The.Matrix.1999.1080p.MKV"), MediaFileKind::Video);
    EXPECT_EQ(FileClassifier::classify("The.Matrix-trailer.mp4"), MediaFileKind::Trailer);
    EXPECT_EQ(FileClassifier::classify("The.Matrix-sample.mkv"), MediaFileKind::Sample);
    EXPECT_EQ(FileClassifier::classify("movie.nfo"), MediaFileKind::Nfo);
    EXPECT_EQ(FileClassifier::classify("The.Matrix.en.srt"), MediaFileKind::Subtitle);
    EXPECT_EQ(FileClassifier::classify("poster.jpg"), MediaFileKind::Artwork);
    EXPECT_EQ(FileClassifier::classify("soundtrack.flac"), MediaFileKind::Audio);
    EXPECT_EQ(FileClassifier::classify("notes.pdf"), MediaFileKind::Document);
    EXPECT_EQ(FileClassifier::classify("backup.tar"), MediaFileKind::Archive);
    EXPECT_EQ(FileClassifier::classify("README"), MediaFileKind::Other);

    EXPECT_EQ(FileClassifier::extractLangTag("The.Matrix.en.srt"), "en");
    EXPECT_EQ(FileClassifier::extractLangTag("The.Matrix.eng.srt"), "eng");
    EXPECT_TRUE(FileClassifier::extractLangTag("The.Matrix.srt").empty());
}

TEST(FileClassifierTests, ParsesEpisodeTagsWithoutRegex) {
    tfm::file::EpisodeTag tag{};
    ASSERT_TRUE(tfm::file::FileClassifier::parseEpisodeTag("Show.Name.S02E09.1080p.mkv", tag));
    EXPECT_EQ(tag.season, 2U);
    EXPECT_EQ(tag.episode, 9U);

    ASSERT_TRUE(tfm::file::FileClassifier::parseEpisodeTag("Show Name - 1x12 - Finale.mp4", tag));
    EXPECT_EQ(tag.season, 1U);
    EXPECT_EQ(tag.episode, 12U);

    EXPECT_FALSE(tfm::file::FileClassifier::parseEpisodeTag("The.Matrix.1999.mkv", tag));
}

TEST(FileClassifierTests, FastPathPerformsZeroHeapAllocations) {
    if (!tfm::test::ZeroHeapGuard::isSupported()) {
        GTEST_SKIP() << "ZeroHeapGuard disabled under sanitizer build.";
    }

    const tfm::test::ZeroHeapGuard guard{};
    const auto kind1{tfm::file::FileClassifier::classify("Breaking.Bad.S05E14.1080p.mkv")};
    const auto kind2{tfm::file::FileClassifier::classify("Breaking.Bad.S05E14.en.srt")};
    const std::string_view lang{tfm::file::FileClassifier::extractLangTag("Breaking.Bad.S05E14.en.srt")};
    tfm::file::EpisodeTag tag{};
    const bool hasEp{tfm::file::FileClassifier::parseEpisodeTag("Breaking.Bad.S05E14.1080p.mkv", tag)};

    EXPECT_EQ(kind1, tfm::file::MediaFileKind::Video);
    EXPECT_EQ(kind2, tfm::file::MediaFileKind::Subtitle);
    EXPECT_EQ(lang, "en");
    EXPECT_TRUE(hasEp);

    tfm::file::StackMarker sm{};
    EXPECT_TRUE(tfm::file::FileClassifier::parseStackMarker("The.Matrix.CD1", sm));
    EXPECT_EQ(sm.baseStem, "The.Matrix");
    EXPECT_EQ(sm.partNumber, 1U);

    std::string_view title{};
    std::uint16_t year{0U};
    EXPECT_TRUE(tfm::file::FileClassifier::parseYearSuffix("2001 A Space Odyssey (1968)", title, year));
    EXPECT_EQ(title, "2001 A Space Odyssey");
    EXPECT_EQ(year, 1968U);

    std::uint16_t season{99U};
    EXPECT_TRUE(tfm::file::FileClassifier::isSeasonFolder("Season 02", season));
    EXPECT_EQ(season, 2U);
    EXPECT_TRUE(tfm::file::FileClassifier::isSeasonFolder("Specials", season));
    EXPECT_EQ(season, 0U);

    std::uint16_t disc{0U};
    std::uint16_t track{0U};
    std::string_view trackTitle{};
    EXPECT_TRUE(tfm::file::FileClassifier::parseTrackPrefix("2-04 - Time", disc, track, trackTitle));
    EXPECT_EQ(disc, 2U);
    EXPECT_EQ(track, 4U);
    EXPECT_EQ(trackTitle, "Time");

    EXPECT_EQ(tfm::file::FileClassifier::classify("song.lrc"), tfm::file::MediaFileKind::Lyrics);
    EXPECT_EQ(tfm::file::FileClassifier::classify("album.cue"), tfm::file::MediaFileKind::CueSheet);
    EXPECT_EQ(guard.allocCount(), 0U);
}

TEST(FileClassifierTests, ParsesMultiEpisodeTagsZeroHeapAndCapsRanges) {
    std::array<tfm::file::EpisodeTag, tfm::file::FileClassifier::kMaxMultiEp> tags{};
    std::size_t count{0U};

    tfm::test::ZeroHeapGuard guard{};

    ASSERT_TRUE(tfm::file::FileClassifier::parseMultiEp("Show.S01E01E02.mkv", tags, count));
    ASSERT_EQ(count, 2U);
    EXPECT_EQ(tags[0U].season, 1U);
    EXPECT_EQ(tags[0U].episode, 1U);
    EXPECT_EQ(tags[1U].episode, 2U);

    ASSERT_TRUE(tfm::file::FileClassifier::parseMultiEp("Show.S01E01-E03.mkv", tags, count));
    ASSERT_EQ(count, 3U);
    EXPECT_EQ(tags[2U].episode, 3U);

    ASSERT_TRUE(tfm::file::FileClassifier::parseMultiEp("Show.S01E01-02.mkv", tags, count));
    ASSERT_EQ(count, 2U);

    ASSERT_TRUE(tfm::file::FileClassifier::parseMultiEp("Show.1x01x02.mkv", tags, count));
    ASSERT_EQ(count, 2U);
    EXPECT_EQ(tags[0U].season, 1U);
    EXPECT_EQ(tags[1U].episode, 2U);

    // Huge range is safely capped to kMaxMultiEp.
    ASSERT_TRUE(tfm::file::FileClassifier::parseMultiEp("Show.S01E01-E9999.mkv", tags, count));
    EXPECT_EQ(count, tfm::file::FileClassifier::kMaxMultiEp);

    // Inverted range stops cleanly at the initial episode.
    ASSERT_TRUE(tfm::file::FileClassifier::parseMultiEp("Show.S01E05-E02.mkv", tags, count));
    ASSERT_EQ(count, 1U);
    EXPECT_EQ(tags[0U].episode, 5U);

    EXPECT_EQ(guard.allocCount(), 0U);
}

} // namespace
