/// @file TestFileScanner.cpp
/// @brief Unit tests for FileScanner glob matching, depth bounds, sidecar grouping, and diffs.

#include <cstdint>

#include <vector>

#include <gtest/gtest.h>

#include "CancelToken.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "MockFileSystem.h"

namespace {

TEST(FileScannerTests, MatchesWildcardGlobsWithoutRegex) {
    EXPECT_TRUE(tfm::file::FileScanner::matchesGlob("backup.tmp", "*.tmp"));
    EXPECT_TRUE(tfm::file::FileScanner::matchesGlob("BACKUP.TMP", "*.tmp"));
    EXPECT_TRUE(tfm::file::FileScanner::matchesGlob("S01E02", "S??E??"));
    EXPECT_FALSE(tfm::file::FileScanner::matchesGlob("movie.mkv", "*.tmp"));
    EXPECT_FALSE(tfm::file::FileScanner::matchesGlob("S1E2", "S??E??"));
}

TEST(FileScannerTests, ScansDepthBoundedAndGroupsSidecars) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/lib/Matrix/deep/too_deep"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/Matrix/Matrix.mkv", {1U, 2U, 3U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/Matrix/Matrix.en.srt", {4U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/Matrix/movie.nfo", {5U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/Matrix/poster.jpg", {6U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/Matrix/scratch.tmp", {7U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/Matrix/.hidden.txt", {8U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/Matrix/deep/too_deep/skip.mkv", {9U}), tfm::file::FileError::Ok);

    tfm::file::ScanOptions opts{};
    opts.maxDepth = 1U;
    opts.ignoreGlobs = {"*.tmp"};

    std::vector<tfm::file::ScannedEntry> entries{};
    ASSERT_EQ(tfm::file::FileScanner::scan(fs, "/lib", opts, tfm::file::CancelToken{}, entries),
              tfm::file::FileError::Ok);
    ASSERT_EQ(entries.size(), 4U);

    const std::vector<tfm::file::MediaGroup> groups{tfm::file::FileScanner::groupMedia(entries)};
    ASSERT_EQ(groups.size(), 1U);
    EXPECT_EQ(groups[0].primary.path.view(), "Matrix/Matrix.mkv");
    EXPECT_EQ(groups[0].sidecars.size(), 3U);
}

TEST(FileScannerTests, DiffSnapshotsDetectsAddedModifiedAndRemoved) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/lib"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/a.mkv", {1U, 2U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/b.mkv", {3U, 4U}), tfm::file::FileError::Ok);

    std::vector<tfm::file::ScannedEntry> snap1{};
    ASSERT_EQ(tfm::file::FileScanner::scan(fs, "/lib", {}, {}, snap1), tfm::file::FileError::Ok);

    // Modify a.mkv, remove b.mkv, add c.mkv.
    fs.setClockMs(1700000005000);
    ASSERT_EQ(fs.writeAtomic("/lib/a.mkv", {1U, 2U, 3U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.removeFile("/lib/b.mkv"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/c.mkv", {9U}), tfm::file::FileError::Ok);

    std::vector<tfm::file::ScannedEntry> snap2{};
    ASSERT_EQ(tfm::file::FileScanner::scan(fs, "/lib", {}, {}, snap2), tfm::file::FileError::Ok);

    const std::vector<tfm::file::ScanDelta> deltas{
        tfm::file::FileScanner::diffSnapshots(snap1, snap2)};
    ASSERT_EQ(deltas.size(), 3U);
    EXPECT_EQ(deltas[0].path.view(), "a.mkv");
    EXPECT_EQ(deltas[0].kind, tfm::file::DeltaKind::Modified);
    EXPECT_EQ(deltas[1].path.view(), "b.mkv");
    EXPECT_EQ(deltas[1].kind, tfm::file::DeltaKind::Removed);
    EXPECT_EQ(deltas[2].path.view(), "c.mkv");
    EXPECT_EQ(deltas[2].kind, tfm::file::DeltaKind::Added);
}

TEST(FileScannerTests, HandlesCancellationInvalidRootAndMultiVideoSidecars) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/multi"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/multi/MovieA.mkv", {1U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/multi/MovieA.en.srt", {2U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/multi/MovieB.mkv", {3U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/multi/MovieB.nfo", {4U}), tfm::file::FileError::Ok);

    std::vector<tfm::file::ScannedEntry> entries{};
    // Missing root -> NotFound; file root -> InvalidPath.
    EXPECT_EQ(tfm::file::FileScanner::scan(fs, "/missing", {}, {}, entries),
              tfm::file::FileError::NotFound);
    EXPECT_EQ(tfm::file::FileScanner::scan(fs, "/multi/MovieA.mkv", {}, {}, entries),
              tfm::file::FileError::InvalidPath);

    // Pre-canceled scan must abort with IoError.
    tfm::file::CancelSource cancel{};
    cancel.cancel();
    EXPECT_EQ(tfm::file::FileScanner::scan(fs, "/multi", {}, cancel.token(), entries),
              tfm::file::FileError::IoError);

    // Multi-video folder must match prefixed sidecars only to their matching primary.
    ASSERT_EQ(tfm::file::FileScanner::scan(fs, "/multi", {}, {}, entries),
              tfm::file::FileError::Ok);
    const std::vector<tfm::file::MediaGroup> groups{tfm::file::FileScanner::groupMedia(entries)};
    ASSERT_EQ(groups.size(), 2U);
    EXPECT_EQ(groups[0].primary.path.fileName(), "MovieA.mkv");
    ASSERT_EQ(groups[0].sidecars.size(), 1U);
    EXPECT_EQ(groups[0].sidecars[0].path.fileName(), "MovieA.en.srt");
    EXPECT_EQ(groups[1].primary.path.fileName(), "MovieB.mkv");
    ASSERT_EQ(groups[1].sidecars.size(), 1U);
    EXPECT_EQ(groups[1].sidecars[0].path.fileName(), "MovieB.nfo");
}

TEST(FileScannerTests, SkipsFoldersWithIgnoreMarkerOrExcludedName) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/root/Keep"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/root/Marked/sub"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/root/@eaDir"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/root/Keep/ok.mkv", {1U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/root/Marked/.tmmignore", {}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/root/Marked/skip.mkv", {2U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/root/Marked/sub/deep.mkv", {3U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/root/@eaDir/thumb.mkv", {4U}), tfm::file::FileError::Ok);

    tfm::file::ScanSettings settings{};
    std::vector<tfm::file::ScannedEntry> entries{};
    ASSERT_EQ(tfm::file::FileScanner::scanWithSettings(
                  fs, "/root", settings, tfm::file::CancelToken{}, entries),
              tfm::file::FileError::Ok);
    ASSERT_EQ(entries.size(), 1U);
    EXPECT_EQ(entries[0U].path.view(), "Keep/ok.mkv");
}

} // namespace
