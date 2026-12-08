/// @file TestMediaScanSettings.cpp
/// @brief Unit tests for MediaScanSettings defaults, title cleaning, and persistence.

#include <gtest/gtest.h>

#include "FileTypes.h"
#include "MediaScanSettings.h"
#include "MockFileSystem.h"

namespace {

TEST(MediaScanSettingsTests, CleansReleaseTokensAndPersistsAtomically) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/cfg"), tfm::file::FileError::Ok);

    tfm::media::MediaScanSettings s{};
    EXPECT_EQ(s.cleanTitle("The.Matrix.1080p.BluRay.x264"), "The Matrix");
    EXPECT_TRUE(tfm::media::MediaScanSettings::matchesFolderList("EXTRAS", s.extrasFolderNames));

    s.enableStacking = false;
    s.detectDiscFolders = false;
    s.ignoreSamples = false;
    s.parseNfoOnScan = false;
    s.attachMusicSidecars = false;
    s.minVideoSizeBytes = 10485760U;
    s.minAudioSizeBytes = 65536U;
    s.musicLayout = tfm::media::MusicLayoutMode::AlbumTrack;
    s.extrasFolderNames = {"bonus_clips"};

    ASSERT_EQ(tfm::media::MediaScanSettings::save(fs, "/cfg/media.cfg", s),
              tfm::file::FileError::Ok);

    tfm::media::MediaScanSettings loaded{};
    ASSERT_EQ(tfm::media::MediaScanSettings::load(fs, "/cfg/media.cfg", loaded),
              tfm::file::FileError::Ok);
    EXPECT_FALSE(loaded.enableStacking);
    EXPECT_FALSE(loaded.detectDiscFolders);
    EXPECT_FALSE(loaded.ignoreSamples);
    EXPECT_FALSE(loaded.parseNfoOnScan);
    EXPECT_FALSE(loaded.attachMusicSidecars);
    EXPECT_EQ(loaded.minVideoSizeBytes, 10485760U);
    EXPECT_EQ(loaded.minAudioSizeBytes, 65536U);
    EXPECT_EQ(loaded.musicLayout, tfm::media::MusicLayoutMode::AlbumTrack);
    ASSERT_EQ(loaded.extrasFolderNames.size(), 1U);
    EXPECT_EQ(loaded.extrasFolderNames[0U], "bonus_clips");
}

} // namespace
