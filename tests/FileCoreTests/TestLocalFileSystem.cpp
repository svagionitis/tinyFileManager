/// @file TestLocalFileSystem.cpp
/// @brief Cross-platform integration tests for LocalFileSystem and PlatformPaths.

#include <cstddef>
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

TEST(LocalFileSystemTests, NativeListDirFastAndResolveDeviceRoot) {
    const TempDirGuard tmp{};
    tfm::file::LocalFileSystem lfs{};

    const std::string subDir{tmp.utf8() + "/native"};
    ASSERT_EQ(lfs.createDirs(subDir + "/z_dir"), tfm::file::FileError::Ok);
    ASSERT_EQ(lfs.writeAtomic(subDir + "/b_file.txt", {1U, 2U, 3U}), tfm::file::FileError::Ok);
    ASSERT_EQ(lfs.writeAtomic(subDir + "/a_file.txt", {4U}), tfm::file::FileError::Ok);

    std::vector<tfm::file::DirEntry> sorted{};
    ASSERT_EQ(lfs.listDirFast(subDir, tfm::file::ListOrder::Sorted,
                              tfm::file::SymlinkPolicy::Skip, sorted),
              tfm::file::FileError::Ok);
    ASSERT_EQ(sorted.size(), 3U);
    EXPECT_EQ(sorted[0].name, "a_file.txt");
    EXPECT_EQ(sorted[0].stat.sizeBytes, 1U);
    EXPECT_FALSE(sorted[0].stat.isDirectory);
    EXPECT_EQ(sorted[1].name, "b_file.txt");
    EXPECT_EQ(sorted[1].stat.sizeBytes, 3U);
    EXPECT_EQ(sorted[2].name, "z_dir");
    EXPECT_TRUE(sorted[2].stat.isDirectory);

    std::vector<tfm::file::DirEntry> unsorted{};
    ASSERT_EQ(lfs.listDirFast(subDir, tfm::file::ListOrder::Unsorted,
                              tfm::file::SymlinkPolicy::Skip, unsorted),
              tfm::file::FileError::Ok);
    EXPECT_EQ(unsorted.size(), 3U);

    tfm::file::DeviceRootInfo devInfo{};
    ASSERT_EQ(lfs.resolveDeviceRoot(subDir, devInfo), tfm::file::FileError::Ok);
    EXPECT_FALSE(devInfo.deviceId.empty());

    tfm::file::DeviceRootInfo badDev{};
    EXPECT_EQ(lfs.resolveDeviceRoot("", badDev), tfm::file::FileError::InvalidPath);
}

TEST(LocalFileSystemTests, ReadRangeSlicesOffsetsEofAndRejectsInvalidInputs) {
    const TempDirGuard tmp{};
    tfm::file::LocalFileSystem smallCapFs{16U};

    const std::string filePath{tmp.utf8() + "/range.bin"};
    const std::vector<std::uint8_t> payload{
        0x10U, 0x11U, 0x12U, 0x13U, 0x14U, 0x15U, 0x16U, 0x17U, 0x18U, 0x19U};
    ASSERT_EQ(smallCapFs.writeAtomic(filePath, payload), tfm::file::FileError::Ok);

    std::vector<std::uint8_t> out{};
    // Head slice
    ASSERT_EQ(smallCapFs.readRange(filePath, 0U, 4U, out), tfm::file::FileError::Ok);
    EXPECT_EQ(out, (std::vector<std::uint8_t>{0x10U, 0x11U, 0x12U, 0x13U}));

    // Middle slice
    ASSERT_EQ(smallCapFs.readRange(filePath, 3U, 3U, out), tfm::file::FileError::Ok);
    EXPECT_EQ(out, (std::vector<std::uint8_t>{0x13U, 0x14U, 0x15U}));

    // Tail short read past EOF
    ASSERT_EQ(smallCapFs.readRange(filePath, 7U, 10U, out), tfm::file::FileError::Ok);
    EXPECT_EQ(out, (std::vector<std::uint8_t>{0x17U, 0x18U, 0x19U}));

    // Exact EOF and past EOF return Ok with empty buffer
    ASSERT_EQ(smallCapFs.readRange(filePath, 10U, 4U, out), tfm::file::FileError::Ok);
    EXPECT_TRUE(out.empty());
    ASSERT_EQ(smallCapFs.readRange(filePath, 99U, 4U, out), tfm::file::FileError::Ok);
    EXPECT_TRUE(out.empty());

    // Zero-length read returns Ok with empty buffer
    ASSERT_EQ(smallCapFs.readRange(filePath, 0U, 0U, out), tfm::file::FileError::Ok);
    EXPECT_TRUE(out.empty());

    // Exceeding maxReadBytes cap fails cleanly
    EXPECT_EQ(smallCapFs.readRange(filePath, 0U, 17U, out), tfm::file::FileError::IoError);

    // Invalid paths, directories, and missing files
    EXPECT_EQ(smallCapFs.readRange("", 0U, 4U, out), tfm::file::FileError::InvalidPath);
    const std::string nulPath{"a\0b", 3U};
    EXPECT_EQ(smallCapFs.readRange(nulPath, 0U, 4U, out), tfm::file::FileError::InvalidPath);
    EXPECT_EQ(smallCapFs.readRange(tmp.utf8(), 0U, 4U, out), tfm::file::FileError::InvalidPath);
    EXPECT_EQ(smallCapFs.readRange(tmp.utf8() + "/missing.bin", 0U, 4U, out),
              tfm::file::FileError::NotFound);
}

TEST(LocalFileSystemTests, StatPopulatesFileIdentityAndDetectsHardlinks) {
    const TempDirGuard tmp{};
    tfm::file::LocalFileSystem lfs{};

    const std::string origPath{tmp.utf8() + "/orig.bin"};
    const std::string linkPath{tmp.utf8() + "/link.bin"};
    const std::string otherPath{tmp.utf8() + "/other.bin"};
    ASSERT_EQ(lfs.writeAtomic(origPath, {1U, 2U, 3U, 4U}), tfm::file::FileError::Ok);
    ASSERT_EQ(lfs.writeAtomic(otherPath, {1U, 2U, 3U, 4U}), tfm::file::FileError::Ok);

    std::error_code ec{};
    fs::create_hard_link(fs::u8path(origPath), fs::u8path(linkPath), ec);
    if (ec) {
        GTEST_SKIP() << "Filesystem does not support hardlinks: " << ec.message();
    }

    tfm::file::FileStat stOrig{};
    tfm::file::FileStat stLink{};
    tfm::file::FileStat stOther{};
    ASSERT_EQ(lfs.stat(origPath, stOrig), tfm::file::FileError::Ok);
    ASSERT_EQ(lfs.stat(linkPath, stLink), tfm::file::FileError::Ok);
    ASSERT_EQ(lfs.stat(otherPath, stOther), tfm::file::FileError::Ok);

    EXPECT_TRUE(stOrig.hasFileIdentity());
    EXPECT_TRUE(stLink.hasFileIdentity());
    EXPECT_TRUE(stOther.hasFileIdentity());
    EXPECT_TRUE(stOrig.sameFileIdentity(stLink));
    EXPECT_FALSE(stOrig.sameFileIdentity(stOther));

    // Zero identity never matches (MC/DC guard on hasFileIdentity)
    const tfm::file::FileStat emptyStat{};
    EXPECT_FALSE(emptyStat.hasFileIdentity());
    EXPECT_FALSE(emptyStat.sameFileIdentity(emptyStat));
    EXPECT_FALSE(stOrig.sameFileIdentity(emptyStat));
}

TEST(LocalFileSystemTests, CreateFileExclusiveAndQueryFreeSpace) {
    const TempDirGuard tmp{};
    tfm::file::LocalFileSystem lfs{};

    const std::string lockPath{tmp.utf8() + "/.tfm.lock"};
    const std::vector<std::uint8_t> first{'n', 'o', 'd', 'e', 'A'};
    const std::vector<std::uint8_t> second{'n', 'o', 'd', 'e', 'B'};

    ASSERT_EQ(lfs.createFileExclusive(lockPath, first), tfm::file::FileError::Ok);
    EXPECT_EQ(lfs.createFileExclusive(lockPath, second), tfm::file::FileError::AlreadyExists);

    std::vector<std::uint8_t> readBack{};
    ASSERT_EQ(lfs.readBytes(lockPath, readBack), tfm::file::FileError::Ok);
    EXPECT_EQ(readBack, first);

    EXPECT_EQ(lfs.createFileExclusive("", first), tfm::file::FileError::InvalidPath);
    EXPECT_EQ(lfs.createFileExclusive(tmp.utf8() + "/no_such_dir/.tfm.lock", first),
              tfm::file::FileError::NotFound);

    std::uint64_t freeBytes{0U};
    ASSERT_EQ(lfs.queryFreeSpace(tmp.utf8(), freeBytes), tfm::file::FileError::Ok);
    EXPECT_GT(freeBytes, 0U);
    EXPECT_EQ(lfs.queryFreeSpace("", freeBytes), tfm::file::FileError::InvalidPath);
    EXPECT_EQ(lfs.queryFreeSpace(tmp.utf8() + "/missing_dir", freeBytes),
              tfm::file::FileError::NotFound);
}

TEST(LocalFileSystemTests, RenameFileWriteThroughOverwriteCrossDirAndErrors) {
    const TempDirGuard tmp{};
    tfm::file::LocalFileSystem lfs{};

    // 1. Atomic overwrite of existing destination preserves source payload bytes.
    const std::string srcFile{tmp.utf8() + "/src.bin"};
    const std::string dstFile{tmp.utf8() + "/dst.bin"};
    const std::vector<std::uint8_t> newPayload{0xAAU, 0xBBU, 0xCCU};
    const std::vector<std::uint8_t> oldPayload{0x11U};
    ASSERT_EQ(lfs.writeAtomic(srcFile, newPayload), tfm::file::FileError::Ok);
    ASSERT_EQ(lfs.writeAtomic(dstFile, oldPayload), tfm::file::FileError::Ok);
    ASSERT_EQ(lfs.renameFile(srcFile, dstFile), tfm::file::FileError::Ok);
    EXPECT_FALSE(lfs.exists(srcFile));
    std::vector<std::uint8_t> readBack{};
    ASSERT_EQ(lfs.readBytes(dstFile, readBack), tfm::file::FileError::Ok);
    EXPECT_EQ(readBack, newPayload);

    // 2. Cross-directory move between sibling folders.
    const std::string dirA{tmp.utf8() + "/dirA"};
    const std::string dirB{tmp.utf8() + "/dirB"};
    ASSERT_EQ(lfs.createDirs(dirA), tfm::file::FileError::Ok);
    ASSERT_EQ(lfs.createDirs(dirB), tfm::file::FileError::Ok);
    const std::string inA{dirA + "/moved.mkv"};
    const std::string inB{dirB + "/moved.mkv"};
    ASSERT_EQ(lfs.renameFile(dstFile, inA), tfm::file::FileError::Ok);
    ASSERT_EQ(lfs.renameFile(inA, inB), tfm::file::FileError::Ok);
    EXPECT_FALSE(lfs.exists(inA));
    EXPECT_TRUE(lfs.exists(inB));

    // 3. Non-ASCII UTF-8 filenames ("Amelie" -> "Cafe").
    const std::string utf8Src{dirB + "/Am\xC3\xA9lie.nfo"};
    const std::string utf8Dst{dirB + "/Caf\xC3\xA9.nfo"};
    ASSERT_EQ(lfs.renameFile(inB, utf8Src), tfm::file::FileError::Ok);
    ASSERT_EQ(lfs.renameFile(utf8Src, utf8Dst), tfm::file::FileError::Ok);
    EXPECT_FALSE(lfs.exists(utf8Src));
    EXPECT_TRUE(lfs.exists(utf8Dst));

    // 4. Directory rename (Win32 MoveFileExW must omit MOVEFILE_REPLACE_EXISTING for directories).
    const std::string dirRenamed{tmp.utf8() + "/dirB_renamed"};
    ASSERT_EQ(lfs.renameFile(dirB, dirRenamed), tfm::file::FileError::Ok);
    EXPECT_FALSE(lfs.exists(dirB));
    EXPECT_TRUE(lfs.exists(dirRenamed + "/Caf\xC3\xA9.nfo"));

    // 5. Error boundaries: missing source, missing destination parent, invalid/NUL paths.
    EXPECT_EQ(lfs.renameFile(tmp.utf8() + "/no_such.bin", tmp.utf8() + "/out.bin"),
              tfm::file::FileError::NotFound);
    EXPECT_EQ(lfs.renameFile(dirRenamed + "/Caf\xC3\xA9.nfo",
                             tmp.utf8() + "/no_such_parent/out.nfo"),
              tfm::file::FileError::NotFound);
    EXPECT_EQ(lfs.renameFile("", tmp.utf8() + "/x"), tfm::file::FileError::InvalidPath);
    EXPECT_EQ(lfs.renameFile(dirRenamed + "/Caf\xC3\xA9.nfo", ""),
              tfm::file::FileError::InvalidPath);
    const std::string withNul{"bad\0path", 8U};
    EXPECT_EQ(lfs.renameFile(withNul, tmp.utf8() + "/x"), tfm::file::FileError::InvalidPath);
}

TEST(LocalFileSystemTests, CreateDirsNestedTrailingSlashIdempotentAndErrors) {
    const TempDirGuard tmp{};
    tfm::file::LocalFileSystem lfs{};

    // 1. Deep nested directory creation (4 levels).
    const std::string deepDir{tmp.utf8() + "/a/b/c/d"};
    ASSERT_EQ(lfs.createDirs(deepDir), tfm::file::FileError::Ok);
    EXPECT_TRUE(lfs.exists(deepDir));
    tfm::file::FileStat st{};
    ASSERT_EQ(lfs.stat(deepDir, st), tfm::file::FileError::Ok);
    EXPECT_TRUE(st.isDirectory);

    // 2. Idempotent re-creation of an existing directory.
    EXPECT_EQ(lfs.createDirs(deepDir), tfm::file::FileError::Ok);

    // 3. Trailing slash normalization.
    const std::string trailDir{tmp.utf8() + "/trail/sub/"};
    ASSERT_EQ(lfs.createDirs(trailDir), tfm::file::FileError::Ok);
    EXPECT_TRUE(lfs.exists(tmp.utf8() + "/trail/sub"));

    // 4. Non-ASCII UTF-8 directory names.
    const std::string utf8Dir{tmp.utf8() + "/Caf\xC3\xA9/Am\xC3\xA9lie"};
    ASSERT_EQ(lfs.createDirs(utf8Dir), tfm::file::FileError::Ok);
    EXPECT_TRUE(lfs.exists(utf8Dir));

    // 5. Existing regular file collision must fail without overwriting the file.
    const std::string filePath{tmp.utf8() + "/existing_file.bin"};
    const std::vector<std::uint8_t> payload{0x42U, 0x43U};
    ASSERT_EQ(lfs.writeAtomic(filePath, payload), tfm::file::FileError::Ok);
    EXPECT_NE(lfs.createDirs(filePath), tfm::file::FileError::Ok);
    std::vector<std::uint8_t> readBack{};
    ASSERT_EQ(lfs.readBytes(filePath, readBack), tfm::file::FileError::Ok);
    EXPECT_EQ(readBack, payload);

    // 6. Invalid paths: empty and embedded NUL.
    EXPECT_EQ(lfs.createDirs(""), tfm::file::FileError::InvalidPath);
    const std::string withNul{"dir\0bad", 7U};
    EXPECT_EQ(lfs.createDirs(withNul), tfm::file::FileError::InvalidPath);
}

TEST(LocalFileSystemTests, SetPrivateModeProtectsFileAndRejectsInvalidPaths) {
    const TempDirGuard tmp{};
    tfm::file::LocalFileSystem lfs{};

    // Invalid and missing paths rejected cleanly.
    EXPECT_EQ(lfs.setPrivateMode(""), tfm::file::FileError::InvalidPath);
    const std::string withNul{"sec\0bad", 7U};
    EXPECT_EQ(lfs.setPrivateMode(withNul), tfm::file::FileError::InvalidPath);
    EXPECT_EQ(lfs.setPrivateMode(tmp.utf8() + "/no_such_secret.json"),
              tfm::file::FileError::NotFound);

    // Non-ASCII UTF-8 filename succeeds.
    const std::string secretFile{tmp.utf8() + "/Caf\xC3\xA9_secret.json"};
    const std::vector<std::uint8_t> payload{'{', '}'};
    ASSERT_EQ(lfs.writeAtomic(secretFile, payload), tfm::file::FileError::Ok);
    ASSERT_EQ(lfs.setPrivateMode(secretFile), tfm::file::FileError::Ok);

#if !defined(_WIN32)
    struct stat st{};
    ASSERT_EQ(::stat(secretFile.c_str(), &st), 0);
    EXPECT_EQ(st.st_mode & 0777, 0600);
#endif
}

} // namespace
