/// @file TestParallelScannerConcurrency.cpp
/// @brief Concurrency, device-budget, fault-injection, and CompareVariant tests for FileScanner.

#include <cstdint>

#include <atomic>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "CancelToken.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "MockFileSystem.h"
#include "ScanSettings.h"

namespace {

TEST(ParallelScannerTests, RespectsPerDeviceConcurrencyCapsAndProducesDeterministicOrder) {
    tfm::test::MockFileSystem fs{};
    fs.setDeviceRoot("/hdd", {"vol:hdd", tfm::file::StorageKind::LocalHdd});
    fs.setDeviceRoot("/nas", {"smb:nas/media", tfm::file::StorageKind::NetworkShare});

    // Build nested subtrees on both devices so workers have plenty of parallel work.
    for (int i{0}; i < 6; ++i) {
        const std::string sub{"/dir_" + std::to_string(i)};
        ASSERT_EQ(fs.createDirs("/hdd" + sub), tfm::file::FileError::Ok);
        ASSERT_EQ(fs.writeAtomic("/hdd" + sub + "/f.mkv", {1U, 2U}), tfm::file::FileError::Ok);

        ASSERT_EQ(fs.createDirs("/nas" + sub), tfm::file::FileError::Ok);
        ASSERT_EQ(fs.writeAtomic("/nas" + sub + "/f.mkv", {3U, 4U}), tfm::file::FileError::Ok);
    }

    fs.setListDirDelayMs(15U);
    fs.resetPeakStats();

    tfm::file::ScanSettings settings{};
    settings.concurrencyMode = tfm::file::ConcurrencyMode::AutoByDevice;
    settings.hddParallelOps = 1U;
    settings.networkParallelOps = 4U;

    std::vector<tfm::file::ScanRootResult> results{};
    std::atomic<std::uint64_t> progressCalls{0U};
    std::atomic<bool> sawCurrentFile{false};
    std::atomic<int> maxPercent{0};
    const tfm::file::FileError err{tfm::file::FileScanner::scanMulti(
        fs,
        {"/hdd", "/nas"},
        settings,
        tfm::file::CancelToken{},
        results,
        [&progressCalls, &sawCurrentFile, &maxPercent](const tfm::file::ScanProgress& prog) {
            progressCalls.fetch_add(1U, std::memory_order_relaxed);
            if (!prog.currentFile.empty()) {
                sawCurrentFile.store(true, std::memory_order_relaxed);
            }
            const int pct{prog.percentComplete()};
            if (pct > maxPercent.load(std::memory_order_relaxed)) {
                maxPercent.store(pct, std::memory_order_relaxed);
            }
        })};

    ASSERT_EQ(err, tfm::file::FileError::Ok);
    ASSERT_EQ(results.size(), 2U);
    EXPECT_EQ(results[0U].error, tfm::file::FileError::Ok);
    EXPECT_EQ(results[1U].error, tfm::file::FileError::Ok);
    EXPECT_EQ(results[0U].entries.size(), 6U);
    EXPECT_EQ(results[1U].entries.size(), 6U);
    EXPECT_GT(progressCalls.load(), 0U);
    EXPECT_TRUE(sawCurrentFile.load());
    EXPECT_EQ(maxPercent.load(), 100);

    // Verify percentComplete() with estimatedTotalFiles.
    tfm::file::ScanProgress mid{2U, 4U, 50U, "/nas/dir_1", "/nas/dir_1/f.mkv"};
    EXPECT_EQ(mid.percentComplete(100U), 50);
    EXPECT_EQ(mid.percentComplete(0U), 50);

    // HDD cap=1 must never exceed 1 concurrent listDir; Network cap=4 must run concurrently.
    EXPECT_EQ(fs.peakListOps("vol:hdd"), 1U);
    EXPECT_GE(fs.peakListOps("smb:nas/media"), 2U);
    EXPECT_LE(fs.peakListOps("smb:nas/media"), 4U);

    // Output must match sequential FileScanner::scan identically.
    std::vector<tfm::file::ScannedEntry> seqNas{};
    ASSERT_EQ(tfm::file::FileScanner::scan(fs, "/nas", {}, {}, seqNas), tfm::file::FileError::Ok);
    ASSERT_EQ(results[1U].entries.size(), seqNas.size());
    for (std::size_t i{0U}; i < seqNas.size(); ++i) {
        EXPECT_EQ(results[1U].entries[i].path.view(), seqNas[i].path.view());
    }
}

TEST(ParallelScannerTests, IsolatesSubdirectoryFaultsAndHandlesCancellation) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/root/ok_a"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/root/denied"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/root/ok_b"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/root/ok_a/a.mkv", {1U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/root/denied/secret.mkv", {2U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/root/ok_b/b.mkv", {3U}), tfm::file::FileError::Ok);
    fs.setDirError("/root/denied", tfm::file::FileError::PermissionDenied);

    tfm::file::ScanSettings settings{};
    settings.concurrencyMode = tfm::file::ConcurrencyMode::Fixed;
    settings.fixedParallelOps = 4U;

    std::vector<tfm::file::ScannedEntry> entries{};
    ASSERT_EQ(tfm::file::FileScanner::scanWithSettings(
                  fs, "/root", settings, tfm::file::CancelToken{}, entries),
              tfm::file::FileError::Ok);
    ASSERT_EQ(entries.size(), 2U);
    EXPECT_EQ(entries[0U].path.view(), "ok_a/a.mkv");
    EXPECT_EQ(entries[1U].path.view(), "ok_b/b.mkv");

    // Pre-canceled parallel scan must return IoError promptly.
    tfm::file::CancelSource cancel{};
    cancel.cancel();
    EXPECT_EQ(tfm::file::FileScanner::scanWithSettings(
                  fs, "/root", settings, cancel.token(), entries),
              tfm::file::FileError::IoError);
}

TEST(ParallelScannerTests, DiffSnapshotsSupportsTimeToleranceSizeAndContentModes) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/old"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/new"), tfm::file::FileError::Ok);

    fs.setClockMs(1700000000000);
    ASSERT_EQ(fs.writeAtomic("/old/same.mkv", {1U, 2U, 3U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/old/diff_bytes.mkv", {1U, 2U, 3U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/old/diff_size.mkv", {1U, 2U}), tfm::file::FileError::Ok);

    // Shift mtime by +1500ms (within 2000ms FAT/SMB tolerance).
    fs.setClockMs(1700000001500);
    ASSERT_EQ(fs.writeAtomic("/new/same.mkv", {1U, 2U, 3U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/new/diff_bytes.mkv", {9U, 9U, 9U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/new/diff_size.mkv", {1U, 2U, 3U, 4U}), tfm::file::FileError::Ok);

    std::vector<tfm::file::ScannedEntry> oldSnap{};
    std::vector<tfm::file::ScannedEntry> newSnap{};
    ASSERT_EQ(tfm::file::FileScanner::scan(fs, "/old", {}, {}, oldSnap), tfm::file::FileError::Ok);
    ASSERT_EQ(tfm::file::FileScanner::scan(fs, "/new", {}, {}, newSnap), tfm::file::FileError::Ok);

    // 1. FileTimeAndSize with tolerance=2000ms: only diff_size.mkv is Modified (1500ms <= 2000ms).
    tfm::file::CompareOptions tsTol{};
    tsTol.variant = tfm::file::CompareVariant::FileTimeAndSize;
    tsTol.mtimeToleranceMs = 2000;
    const auto dTol{tfm::file::FileScanner::diffSnapshots(oldSnap, newSnap, tsTol)};
    ASSERT_EQ(dTol.size(), 1U);
    EXPECT_EQ(dTol[0U].path.view(), "diff_size.mkv");

    // 2. FileTimeAndSize with tolerance=1000ms: all 3 are Modified (1500ms > 1000ms).
    tsTol.mtimeToleranceMs = 1000;
    const auto dStrict{tfm::file::FileScanner::diffSnapshots(oldSnap, newSnap, tsTol)};
    EXPECT_EQ(dStrict.size(), 3U);

    // 3. FileSize: only diff_size.mkv is Modified.
    tfm::file::CompareOptions szOpts{};
    szOpts.variant = tfm::file::CompareVariant::FileSize;
    const auto dSize{tfm::file::FileScanner::diffSnapshots(oldSnap, newSnap, szOpts)};
    ASSERT_EQ(dSize.size(), 1U);
    EXPECT_EQ(dSize[0U].path.view(), "diff_size.mkv");

    // 4. FileContent: diff_bytes.mkv (same size, different bytes) + diff_size.mkv are Modified;
    //    same.mkv (same bytes despite +1500ms mtime) is NOT Modified.
    tfm::file::CompareOptions contentOpts{};
    contentOpts.variant = tfm::file::CompareVariant::FileContent;
    contentOpts.oldFs = &fs;
    contentOpts.oldRootDir = "/old";
    contentOpts.newFs = &fs;
    contentOpts.newRootDir = "/new";
    contentOpts.parallelOps = 2U;
    const auto dContent{tfm::file::FileScanner::diffSnapshots(oldSnap, newSnap, contentOpts)};
    ASSERT_EQ(dContent.size(), 2U);
    EXPECT_EQ(dContent[0U].path.view(), "diff_bytes.mkv");
    EXPECT_EQ(dContent[1U].path.view(), "diff_size.mkv");
}

} // namespace
