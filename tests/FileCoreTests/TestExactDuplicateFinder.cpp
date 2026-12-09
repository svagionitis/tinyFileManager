/// @file TestExactDuplicateFinder.cpp
/// @brief MC/DC, strategy, fault-injection, hardlink, and concurrency tests for ExactDuplicateFinder.

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "CancelToken.h"
#include "ContentHasher.h"
#include "ExactDuplicateFinder.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "MockFileSystem.h"
#include "ScanSettings.h"

namespace {

std::vector<std::uint8_t> makePattern(std::size_t size, std::uint8_t seed) {
    std::vector<std::uint8_t> out(size, 0U);
    for (std::size_t idx{0U}; idx < size; ++idx) {
        out[idx] = static_cast<std::uint8_t>((idx * 17U + seed) & 0xFFU);
    }
    return out;
}

tfm::file::ExactDupInput makeInput(const tfm::test::MockFileSystem& fs,
                                   std::string_view rootDir,
                                   std::string_view rel) {
    const auto relPath{tfm::file::RelativePath::create(rel)};
    EXPECT_TRUE(relPath.has_value());
    tfm::file::FileStat st{};
    const std::string full{std::string{rootDir} + "/" + std::string{rel}};
    EXPECT_EQ(fs.stat(full, st), tfm::file::FileError::Ok);
    return tfm::file::ExactDupInput{std::string{rootDir}, relPath.value(), st};
}

TEST(ExactDuplicateFinderTests, DirectByteByByteDefaultSkipsHashingAndEarlyExits) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/data"), tfm::file::FileError::Ok);

    const std::vector<std::uint8_t> dupA{makePattern(20000U, 3U)};
    std::vector<std::uint8_t> diffEarly{dupA};
    diffEarly[0U] ^= 0xFFU; // Differs on first byte -> early exit in first chunk.

    ASSERT_EQ(fs.writeAtomic("/data/a.bin", dupA), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/data/b.bin", dupA), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/data/c.bin", diffEarly), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/data/unique.bin", makePattern(123U, 9U)), tfm::file::FileError::Ok);

    // Fault mid-file on c.bin: DirectByteByByte must early-exit on byte 0 and never hit chunk 2!
    fs.setReadRangeFault("/data/c.bin", 4096U, tfm::file::FileError::IoError);

    const std::vector<tfm::file::ExactDupInput> inputs{
        makeInput(fs, "/data", "a.bin"),
        makeInput(fs, "/data", "b.bin"),
        makeInput(fs, "/data", "c.bin"),
        makeInput(fs, "/data", "unique.bin")};

    tfm::file::ExactDupOptions opts{};
    EXPECT_EQ(opts.strategy, tfm::file::ExactCompareStrategy::DirectByteByByte);
    opts.streamChunkBytes = 4096U;

    const tfm::file::CancelSource cancel{};
    tfm::file::ExactDupReport report{};
    ASSERT_EQ(tfm::file::ExactDuplicateFinder::find(fs, inputs, opts, cancel.token(), report),
              tfm::file::FileError::Ok);

    EXPECT_EQ(report.filesScanned, 4U);
    EXPECT_EQ(report.filesHashedPartial, 0U);
    EXPECT_EQ(report.filesHashedFull, 0U);
    EXPECT_EQ(report.filesByteVerified, 3U);
    EXPECT_TRUE(report.skipped.empty());
    ASSERT_EQ(report.groups.size(), 1U);
    EXPECT_TRUE(report.groups[0U].byteVerified);
    EXPECT_FALSE(report.groups[0U].sha256.has_value());
    EXPECT_EQ(report.groups[0U].wastedBytes(), 20000U);
    EXPECT_EQ(report.totalWastedBytes, 20000U);
    ASSERT_EQ(report.groups[0U].items.size(), 2U);
    EXPECT_EQ(report.groups[0U].items[0U].fullPath, "/data/a.bin");
    EXPECT_EQ(report.groups[0U].items[1U].fullPath, "/data/b.bin");

    // Enabling GroupHashPolicy::Compute populates SHA-256 on confirmed duplicate groups only.
    opts.groupHash = tfm::file::GroupHashPolicy::Compute;
    tfm::file::ExactDupReport hashedReport{};
    ASSERT_EQ(tfm::file::ExactDuplicateFinder::find(fs, inputs, opts, cancel.token(), hashedReport),
              tfm::file::FileError::Ok);
    ASSERT_EQ(hashedReport.groups.size(), 1U);
    ASSERT_TRUE(hashedReport.groups[0U].sha256.has_value());
    EXPECT_EQ(hashedReport.filesHashedFull, 1U);

    tfm::file::ContentHash expected{};
    ASSERT_EQ(tfm::file::ContentHasher::hashFile(fs, "/data/a.bin", cancel.token(), expected),
              tfm::file::FileError::Ok);
    EXPECT_EQ(hashedReport.groups[0U].sha256.value(), expected);
}

TEST(ExactDuplicateFinderTests, HashStrategiesPruneSizePartialAndFullHash) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/lib"), tfm::file::FileError::Ok);

    // 20 KiB files (> 2 * 4 KiB partial slice) exercising all 4 funnel stages.
    const std::vector<std::uint8_t> base{makePattern(20000U, 5U)};
    std::vector<std::uint8_t> diffHead{base};
    diffHead[10U] ^= 0x01U; // Pruned at Stage 2 (partial hash).
    std::vector<std::uint8_t> diffMid{base};
    diffMid[10000U] ^= 0x01U; // Same head+tail -> pruned at Stage 3 (full SHA-256).

    ASSERT_EQ(fs.writeAtomic("/lib/dup1.bin", base), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/dup2.bin", base), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/diff_head.bin", diffHead), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/diff_mid.bin", diffMid), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/unique.bin", makePattern(500U, 1U)), tfm::file::FileError::Ok);

    const std::vector<tfm::file::ExactDupInput> inputs{
        makeInput(fs, "/lib", "dup1.bin"),
        makeInput(fs, "/lib", "dup2.bin"),
        makeInput(fs, "/lib", "diff_head.bin"),
        makeInput(fs, "/lib", "diff_mid.bin"),
        makeInput(fs, "/lib", "unique.bin")};

    const tfm::file::CancelSource cancel{};

    // HashThenByteVerify: 4 files partial-hashed, 3 full-hashed (diff_head pruned), 2 byte-verified.
    tfm::file::ExactDupOptions verifyOpts{};
    verifyOpts.strategy = tfm::file::ExactCompareStrategy::HashThenByteVerify;
    tfm::file::ExactDupReport verifyReport{};
    ASSERT_EQ(tfm::file::ExactDuplicateFinder::find(fs, inputs, verifyOpts, cancel.token(), verifyReport),
              tfm::file::FileError::Ok);
    EXPECT_EQ(verifyReport.filesHashedPartial, 4U);
    EXPECT_EQ(verifyReport.filesHashedFull, 3U);
    EXPECT_EQ(verifyReport.filesByteVerified, 2U);
    ASSERT_EQ(verifyReport.groups.size(), 1U);
    EXPECT_TRUE(verifyReport.groups[0U].byteVerified);
    EXPECT_TRUE(verifyReport.groups[0U].sha256.has_value());

    // HashOnly: skips Stage 4 byte verification.
    tfm::file::ExactDupOptions hashOpts{};
    hashOpts.strategy = tfm::file::ExactCompareStrategy::HashOnly;
    tfm::file::ExactDupReport hashReport{};
    ASSERT_EQ(tfm::file::ExactDuplicateFinder::find(fs, inputs, hashOpts, cancel.token(), hashReport),
              tfm::file::FileError::Ok);
    EXPECT_EQ(hashReport.filesHashedPartial, 4U);
    EXPECT_EQ(hashReport.filesHashedFull, 3U);
    EXPECT_EQ(hashReport.filesByteVerified, 0U);
    ASSERT_EQ(hashReport.groups.size(), 1U);
    EXPECT_FALSE(hashReport.groups[0U].byteVerified);
    EXPECT_TRUE(hashReport.groups[0U].sha256.has_value());
}

TEST(ExactDuplicateFinderTests, HandlesEmptyFilesHardlinksAndMinSize) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/pol"), tfm::file::FileError::Ok);

    ASSERT_EQ(fs.writeAtomic("/pol/e1.txt", {}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/pol/e2.txt", {}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/pol/small1.bin", {1U, 2U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/pol/small2.bin", {1U, 2U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/pol/real.bin", makePattern(128U, 2U)), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createHardlink("/pol/real.bin", "/pol/hardlink.bin"), tfm::file::FileError::Ok);

    const std::vector<tfm::file::ExactDupInput> inputs{
        makeInput(fs, "/pol", "e1.txt"),
        makeInput(fs, "/pol", "e2.txt"),
        makeInput(fs, "/pol", "small1.bin"),
        makeInput(fs, "/pol", "small2.bin"),
        makeInput(fs, "/pol", "real.bin"),
        makeInput(fs, "/pol", "real.bin"), // Duplicate path input must be ignored.
        makeInput(fs, "/pol", "hardlink.bin")};

    const tfm::file::CancelSource cancel{};

    // Default: SkipEmpty + SkipSameInode + minFileBytes=10 -> 0 groups, 1 hardlink skipped.
    tfm::file::ExactDupOptions skipOpts{};
    skipOpts.minFileBytes = 10U;
    tfm::file::ExactDupReport skipReport{};
    ASSERT_EQ(tfm::file::ExactDuplicateFinder::find(fs, inputs, skipOpts, cancel.token(), skipReport),
              tfm::file::FileError::Ok);
    EXPECT_EQ(skipReport.filesScanned, 6U);
    EXPECT_EQ(skipReport.hardlinksSkipped, 1U);
    EXPECT_TRUE(skipReport.groups.empty());

    // GroupEmpty + IncludeSameInode + minFileBytes=1 -> 3 groups (real+hardlink, small, empty).
    tfm::file::ExactDupOptions incOpts{};
    incOpts.emptyPolicy = tfm::file::EmptyFilePolicy::GroupEmpty;
    incOpts.hardlinkPolicy = tfm::file::HardlinkPolicy::IncludeSameInode;
    incOpts.minFileBytes = 1U;
    tfm::file::ExactDupReport incReport{};
    ASSERT_EQ(tfm::file::ExactDuplicateFinder::find(fs, inputs, incOpts, cancel.token(), incReport),
              tfm::file::FileError::Ok);
    EXPECT_EQ(incReport.hardlinksSkipped, 0U);
    ASSERT_EQ(incReport.groups.size(), 3U);
    EXPECT_EQ(incReport.groups[0U].fileSize.value(), 128U);
    EXPECT_EQ(incReport.groups[1U].fileSize.value(), 2U);
    EXPECT_EQ(incReport.groups[2U].fileSize.value(), 0U);
    EXPECT_TRUE(incReport.groups[2U].byteVerified);
    EXPECT_EQ(incReport.totalWastedBytes, 130U);
}

TEST(ExactDuplicateFinderTests, CompareBytesAndCollisionPartitionSplit) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/cmp"), tfm::file::FileError::Ok);

    const std::vector<std::uint8_t> dataA{makePattern(10000U, 7U)};
    std::vector<std::uint8_t> dataLastDiff{dataA};
    dataLastDiff.back() ^= 0x80U;

    ASSERT_EQ(fs.writeAtomic("/cmp/a1.bin", dataA), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/cmp/a2.bin", dataA), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/cmp/b1.bin", dataLastDiff), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/cmp/short.bin", {1U, 2U}), tfm::file::FileError::Ok);

    const tfm::file::CancelSource cancel{};
    bool eq{false};
    ASSERT_EQ(tfm::file::ExactDuplicateFinder::compareBytes(
                  fs, "/cmp/a1.bin", "/cmp/a2.bin", 4096U, cancel.token(), eq),
              tfm::file::FileError::Ok);
    EXPECT_TRUE(eq);

    ASSERT_EQ(tfm::file::ExactDuplicateFinder::compareBytes(
                  fs, "/cmp/a1.bin", "/cmp/b1.bin", 4096U, cancel.token(), eq),
              tfm::file::FileError::Ok);
    EXPECT_FALSE(eq);

    ASSERT_EQ(tfm::file::ExactDuplicateFinder::compareBytes(
                  fs, "/cmp/a1.bin", "/cmp/short.bin", 4096U, cancel.token(), eq),
              tfm::file::FileError::Ok);
    EXPECT_FALSE(eq);

    EXPECT_EQ(tfm::file::ExactDuplicateFinder::compareBytes(
                  fs, "/cmp/a1.bin", "/cmp/missing.bin", 4096U, cancel.token(), eq),
              tfm::file::FileError::NotFound);

    // Simulate a theoretical hash collision passed into partitionByBytes():
    // a1 and a2 must group together while b1 splits into its own class.
    const std::vector<tfm::file::ExactDupItem> candidates{
        {"/cmp", tfm::file::RelativePath::create("a1.bin").value(), "/cmp/a1.bin", {}},
        {"/cmp", tfm::file::RelativePath::create("a2.bin").value(), "/cmp/a2.bin", {}},
        {"/cmp", tfm::file::RelativePath::create("b1.bin").value(), "/cmp/b1.bin", {}}};
    std::vector<std::vector<tfm::file::ExactDupItem>> classes{};
    std::vector<tfm::file::ExactDupSkip> skipped{};
    ASSERT_EQ(tfm::file::ExactDuplicateFinder::partitionByBytes(
                  fs, candidates, 4096U, cancel.token(), classes, skipped),
              tfm::file::FileError::Ok);
    EXPECT_TRUE(skipped.empty());
    ASSERT_EQ(classes.size(), 2U);
    EXPECT_EQ(classes[0U].size(), 2U);
    EXPECT_EQ(classes[1U].size(), 1U);
}

TEST(ExactDuplicateFinderTests, IsolatesMidStreamIoFaultsAndCancellation) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/flt"), tfm::file::FileError::Ok);

    const std::vector<std::uint8_t> payload{makePattern(20000U, 11U)};
    ASSERT_EQ(fs.writeAtomic("/flt/ok1.bin", payload), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/flt/ok2.bin", payload), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/flt/bad.bin", payload), tfm::file::FileError::Ok);
    fs.setReadRangeFault("/flt/bad.bin", 4096U, tfm::file::FileError::IoError);

    const std::vector<tfm::file::ExactDupInput> inputs{
        makeInput(fs, "/flt", "ok1.bin"),
        makeInput(fs, "/flt", "ok2.bin"),
        makeInput(fs, "/flt", "bad.bin")};

    const tfm::file::CancelSource active{};

    // Fault isolation in DirectByteByByte mode.
    tfm::file::ExactDupOptions byteOpts{};
    byteOpts.strategy = tfm::file::ExactCompareStrategy::DirectByteByByte;
    byteOpts.streamChunkBytes = 4096U;
    tfm::file::ExactDupReport byteReport{};
    ASSERT_EQ(tfm::file::ExactDuplicateFinder::find(fs, inputs, byteOpts, active.token(), byteReport),
              tfm::file::FileError::Ok);
    ASSERT_EQ(byteReport.groups.size(), 1U);
    EXPECT_EQ(byteReport.groups[0U].items.size(), 2U);
    ASSERT_EQ(byteReport.skipped.size(), 1U);
    EXPECT_EQ(byteReport.skipped[0U].fullPath, "/flt/bad.bin");
    EXPECT_EQ(byteReport.skipped[0U].error, tfm::file::FileError::IoError);

    // Fault isolation in HashThenByteVerify mode.
    tfm::file::ExactDupOptions hashOpts{};
    hashOpts.strategy = tfm::file::ExactCompareStrategy::HashThenByteVerify;
    tfm::file::ExactDupReport hashReport{};
    ASSERT_EQ(tfm::file::ExactDuplicateFinder::find(fs, inputs, hashOpts, active.token(), hashReport),
              tfm::file::FileError::Ok);
    ASSERT_EQ(hashReport.groups.size(), 1U);
    ASSERT_EQ(hashReport.skipped.size(), 1U);
    EXPECT_EQ(hashReport.skipped[0U].fullPath, "/flt/bad.bin");

    // Pre-canceled token returns FileError::IoError immediately.
    tfm::file::CancelSource canceled{};
    canceled.cancel();
    tfm::file::ExactDupReport cancelReport{};
    EXPECT_EQ(tfm::file::ExactDuplicateFinder::find(
                  fs, inputs, byteOpts, canceled.token(), cancelReport),
              tfm::file::FileError::IoError);
}

TEST(ExactDuplicateFinderTests, ParallelMultiRootMatchesSingleThreadOrder) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/rootA"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/rootB"), tfm::file::FileError::Ok);

    for (std::uint8_t idx{0U}; idx < 6U; ++idx) {
        const std::vector<std::uint8_t> data{makePattern(9000U + static_cast<std::size_t>(idx) * 256U, idx)};
        const std::string name{"file_" + std::to_string(idx) + ".bin"};
        ASSERT_EQ(fs.writeAtomic("/rootA/" + name, data), tfm::file::FileError::Ok);
        ASSERT_EQ(fs.writeAtomic("/rootB/" + name, data), tfm::file::FileError::Ok);
    }

    const tfm::file::CancelSource cancel{};
    std::vector<tfm::file::ScanRootResult> scanResults{};
    ASSERT_EQ(tfm::file::FileScanner::scanMulti(
                  fs, {"/rootA", "/rootB"}, tfm::file::ScanSettings{}, cancel.token(), scanResults),
              tfm::file::FileError::Ok);

    const std::vector<tfm::file::ExactDupInput> inputs{
        tfm::file::ExactDuplicateFinder::fromScanResults(scanResults)};
    ASSERT_EQ(inputs.size(), 12U);

    for (const tfm::file::ExactCompareStrategy strategy :
         {tfm::file::ExactCompareStrategy::DirectByteByByte,
          tfm::file::ExactCompareStrategy::HashThenByteVerify}) {
        tfm::file::ExactDupOptions singleOpts{};
        singleOpts.strategy = strategy;
        singleOpts.parallelOps = 1U;

        tfm::file::ExactDupOptions parallelOpts{singleOpts};
        parallelOpts.parallelOps = 4U;

        tfm::file::ExactDupReport singleReport{};
        tfm::file::ExactDupReport parallelReport{};
        ASSERT_EQ(tfm::file::ExactDuplicateFinder::find(
                      fs, inputs, singleOpts, cancel.token(), singleReport),
                  tfm::file::FileError::Ok);
        ASSERT_EQ(tfm::file::ExactDuplicateFinder::find(
                      fs, inputs, parallelOpts, cancel.token(), parallelReport),
                  tfm::file::FileError::Ok);

        ASSERT_EQ(singleReport.groups.size(), 6U);
        ASSERT_EQ(parallelReport.groups.size(), singleReport.groups.size());
        EXPECT_EQ(parallelReport.totalWastedBytes, singleReport.totalWastedBytes);
        for (std::size_t g{0U}; g < singleReport.groups.size(); ++g) {
            ASSERT_EQ(parallelReport.groups[g].items.size(), singleReport.groups[g].items.size());
            for (std::size_t i{0U}; i < singleReport.groups[g].items.size(); ++i) {
                EXPECT_EQ(parallelReport.groups[g].items[i].fullPath,
                          singleReport.groups[g].items[i].fullPath);
            }
        }
    }
}

} // namespace
