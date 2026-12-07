/// @file TestLocalFileSystem.cpp
/// @brief Cross-platform integration tests for LocalFileSystem and PlatformPaths.

#include <cstdint>

#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "FileTypes.h"
#include "LocalFileSystem.h"
#include "PlatformPaths.h"

namespace {

namespace fs = std::filesystem;

class TempDirGuard final {
public:
    TempDirGuard() {
        const auto stamp{std::chrono::steady_clock::now().time_since_epoch().count()};
        path_ = fs::temp_directory_path() / ("tfm_phase1_test_" + std::to_string(stamp));
        fs::create_directories(path_);
    }

    ~TempDirGuard() {
        std::error_code ec{};
        fs::remove_all(path_, ec);
    }

    [[nodiscard]] std::string utf8() const { return path_.u8string(); }

private:
    fs::path path_{};
};

TEST(LocalFileSystemTests, AtomicWriteReadRenameAndListDir) {
    const TempDirGuard tmp{};
    tfm::file::LocalFileSystem lfs{};

    const std::string subDir{tmp.utf8() + "/movies"};
    ASSERT_EQ(lfs.createDirs(subDir), tfm::file::FileError::Ok);

    const std::string fileA{subDir + "/matrix.nfo"};
    const std::vector<std::uint8_t> data1{0x3CU, 0x6DU, 0x6FU, 0x76U};
    ASSERT_EQ(lfs.writeAtomic(fileA, data1), tfm::file::FileError::Ok);
    EXPECT_TRUE(lfs.exists(fileA));

    std::vector<std::uint8_t> readBack{};
    ASSERT_EQ(lfs.readBytes(fileA, readBack), tfm::file::FileError::Ok);
    EXPECT_EQ(readBack, data1);

    // Overwrite atomically with new contents.
    const std::vector<std::uint8_t> data2{0x41U, 0x42U};
    ASSERT_EQ(lfs.writeAtomic(fileA, data2), tfm::file::FileError::Ok);
    ASSERT_EQ(lfs.readBytes(fileA, readBack), tfm::file::FileError::Ok);
    EXPECT_EQ(readBack, data2);

    const std::string fileB{subDir + "/movie.nfo"};
    ASSERT_EQ(lfs.renameFile(fileA, fileB), tfm::file::FileError::Ok);
    EXPECT_FALSE(lfs.exists(fileA));
    EXPECT_TRUE(lfs.exists(fileB));

    std::vector<tfm::file::DirEntry> entries{};
    ASSERT_EQ(lfs.listDir(subDir, entries), tfm::file::FileError::Ok);
    ASSERT_EQ(entries.size(), 1U);
    EXPECT_EQ(entries[0].name, "movie.nfo");
    EXPECT_EQ(entries[0].stat.sizeBytes, 2U);

    ASSERT_EQ(lfs.removeFile(fileB), tfm::file::FileError::Ok);
    EXPECT_FALSE(lfs.exists(fileB));
}

TEST(LocalFileSystemTests, PlatformPathsReturnsPortableSeparators) {
    const std::string cfg{tfm::file::PlatformPaths::configDir()};
    const std::string cache{tfm::file::PlatformPaths::cacheDir()};
    EXPECT_EQ(cfg.find('\\'), std::string::npos);
    EXPECT_EQ(cache.find('\\'), std::string::npos);
}

TEST(LocalFileSystemTests, HandlesUtf8PathsMaxReadCapAndErrorEdges) {
    const TempDirGuard tmp{};
    tfm::file::LocalFileSystem smallCapFs{4U};

    // Non-ASCII UTF-8 filename ("Amelie" with acute accent).
    const std::string utf8File{tmp.utf8() + "/Am\xC3\xA9lie.nfo"};
    const std::vector<std::uint8_t> sixBytes{1U, 2U, 3U, 4U, 5U, 6U};
    ASSERT_EQ(smallCapFs.writeAtomic(utf8File, sixBytes), tfm::file::FileError::Ok);
    EXPECT_TRUE(smallCapFs.exists(utf8File));

    // Reading a 6-byte file with maxReadBytes=4 must fail safely with IoError.
    std::vector<std::uint8_t> out{};
    EXPECT_EQ(smallCapFs.readBytes(utf8File, out), tfm::file::FileError::IoError);

    // Reading a directory must return InvalidPath; missing parent on writeAtomic -> NotFound.
    EXPECT_EQ(smallCapFs.readBytes(tmp.utf8(), out), tfm::file::FileError::InvalidPath);
    EXPECT_EQ(smallCapFs.writeAtomic(tmp.utf8() + "/no_such_dir/a.txt", {1U}),
              tfm::file::FileError::NotFound);
    EXPECT_EQ(smallCapFs.removeFile(tmp.utf8() + "/missing.txt"), tfm::file::FileError::NotFound);

    tfm::file::FileStat st{};
    EXPECT_EQ(smallCapFs.stat("", st), tfm::file::FileError::InvalidPath);
    EXPECT_EQ(smallCapFs.stat(tmp.utf8() + "/missing.txt", st), tfm::file::FileError::NotFound);
}

} // namespace
