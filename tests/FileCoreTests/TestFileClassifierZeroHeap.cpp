/// @file TestFileClassifierZeroHeap.cpp
/// @brief Zero-heap verification (CERT ERR55-CPP) and functional tests for FileClassifier.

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
    EXPECT_EQ(guard.allocCount(), 0U);
}

} // namespace
