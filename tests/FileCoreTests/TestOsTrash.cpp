/// @file TestOsTrash.cpp
/// @brief Edge-case, collision, rollback, and encoding unit tests for OsTrash.
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "FileTypes.h"
#include "MockFileSystem.h"
#include "OsTrash.h"

namespace {

std::string bytesToString(const std::vector<std::uint8_t>& bytes) {
    return std::string{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

TEST(OsTrashTests, MovesFileToXdgTrashWithValidTrashInfoAndPercentEncoding) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/lib/My Movies"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/My Movies/Dune #1 (100%).mkv", {1U, 2U, 3U}),
              tfm::file::FileError::Ok);

    const tfm::file::FileError err{tfm::file::OsTrash::moveToXdgTrash(
        fs, "/home/u/.local/share/Trash",
        "/lib/My Movies/Dune #1 (100%).mkv",
        "2026-12-24T12:34:56")};
    ASSERT_EQ(err, tfm::file::FileError::Ok);
    EXPECT_FALSE(fs.exists("/lib/My Movies/Dune #1 (100%).mkv"));
    EXPECT_TRUE(fs.exists("/home/u/.local/share/Trash/files/Dune #1 (100%).mkv"));

    std::vector<std::uint8_t> infoBytes{};
    ASSERT_EQ(fs.readBytes("/home/u/.local/share/Trash/info/Dune #1 (100%).mkv.trashinfo",
                           infoBytes),
              tfm::file::FileError::Ok);
    const std::string info{bytesToString(infoBytes)};
    EXPECT_NE(info.find("[Trash Info]\n"), std::string::npos);
    EXPECT_NE(info.find("Path=/lib/My%20Movies/Dune%20%231%20%28100%25%29.mkv\n"),
              std::string::npos);
    EXPECT_NE(info.find("DeletionDate=2026-12-24T12:34:56\n"), std::string::npos);
}

TEST(OsTrashTests, ResolvesCollisionsWithNumericSuffixesWithoutOverwrite) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/src"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/src/dup.txt", {1U}), tfm::file::FileError::Ok);
    ASSERT_EQ(tfm::file::OsTrash::moveToXdgTrash(
                  fs, "/trash", "/src/dup.txt", "2026-12-24T00:00:00"),
              tfm::file::FileError::Ok);

    ASSERT_EQ(fs.writeAtomic("/src/dup.txt", {2U}), tfm::file::FileError::Ok);
    ASSERT_EQ(tfm::file::OsTrash::moveToXdgTrash(
                  fs, "/trash", "/src/dup.txt", "2026-12-24T00:00:01"),
              tfm::file::FileError::Ok);

    ASSERT_EQ(fs.writeAtomic("/src/dup.txt", {3U}), tfm::file::FileError::Ok);
    ASSERT_EQ(tfm::file::OsTrash::moveToXdgTrash(
                  fs, "/trash", "/src/dup.txt", "2026-12-24T00:00:02"),
              tfm::file::FileError::Ok);

    EXPECT_TRUE(fs.exists("/trash/files/dup.txt"));
    EXPECT_TRUE(fs.exists("/trash/files/dup.txt_1"));
    EXPECT_TRUE(fs.exists("/trash/files/dup.txt_2"));
    EXPECT_TRUE(fs.exists("/trash/info/dup.txt_1.trashinfo"));
    EXPECT_TRUE(fs.exists("/trash/info/dup.txt_2.trashinfo"));
}

TEST(OsTrashTests, RollsBackTrashInfoWhenRenameFailsAndRejectsInvalidPaths) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/src"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/src/keep.mkv", {9U}), tfm::file::FileError::Ok);

    // Inject rename failure after 0 successful renames.
    fs.setRenameFailAfter(0U, tfm::file::FileError::PermissionDenied);
    EXPECT_EQ(tfm::file::OsTrash::moveToXdgTrash(
                  fs, "/trash", "/src/keep.mkv", "2026-12-24T00:00:00"),
              tfm::file::FileError::PermissionDenied);
    fs.clearRenameFail();

    // Source remains intact and no orphan .trashinfo left behind.
    EXPECT_TRUE(fs.exists("/src/keep.mkv"));
    EXPECT_FALSE(fs.exists("/trash/info/keep.mkv.trashinfo"));

    // Invalid paths, traversal, NUL bytes, and missing source.
    EXPECT_EQ(tfm::file::OsTrash::moveToXdgTrash(fs, "/trash", "", "2026-12-24T00:00:00"),
              tfm::file::FileError::InvalidPath);
    EXPECT_EQ(tfm::file::OsTrash::moveToXdgTrash(fs, "/trash", "/src/../evil", "2026-12-24T00:00:00"),
              tfm::file::FileError::InvalidPath);
    EXPECT_EQ(tfm::file::OsTrash::moveToXdgTrash(
                  fs, "/trash", std::string_view{"/src/a\0b", 8U}, "2026-12-24T00:00:00"),
              tfm::file::FileError::InvalidPath);
    EXPECT_EQ(tfm::file::OsTrash::moveToXdgTrash(
                  fs, "/trash", "/src/missing.mkv", "2026-12-24T00:00:00"),
              tfm::file::FileError::NotFound);

    // MockFileSystem::moveToTrash tracks trashed paths in memory without touching OS trash.
    EXPECT_EQ(fs.moveToTrash("/src/keep.mkv"), tfm::file::FileError::Ok);
    EXPECT_FALSE(fs.exists("/src/keep.mkv"));
    ASSERT_EQ(fs.trashedPaths().size(), 1U);
    EXPECT_EQ(fs.trashedPaths()[0U], "/src/keep.mkv");
}

} // namespace
