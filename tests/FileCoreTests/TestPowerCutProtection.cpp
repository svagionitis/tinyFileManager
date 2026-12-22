/// @file TestPowerCutProtection.cpp
/// @brief Barrier-ordering, fault-injection, crash-journal recovery, and orphan-sweep tests.
#include <cstdint>

#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "CancelToken.h"
#include "ContentHasher.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "LocalFileSystem.h"
#include "MockFileSystem.h"
#include "RenameJournal.h"
#include "RenamerEngine.h"
#include "StreamingCopier.h"
#include "TempFileCleaner.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::file::CancelToken;
using tfm::file::CopyError;
using tfm::file::FileError;
using tfm::file::JournalRecoveryMode;
using tfm::file::LocalFileSystem;
using tfm::file::RecoveryReport;
using tfm::file::RelativePath;
using tfm::file::RenameError;
using tfm::file::RenameItem;
using tfm::file::RenameJournal;
using tfm::file::RenameJournalEntry;
using tfm::file::RenameJournalStore;
using tfm::file::RenamePlan;
using tfm::file::RenameResult;
using tfm::file::RenamerEngine;
using tfm::file::StreamCopyOptions;
using tfm::file::StreamCopyResult;
using tfm::file::StreamingCopier;
using tfm::file::SweepReport;
using tfm::file::TempFileCleaner;
using tfm::test::MockFileSystem;

std::vector<std::uint8_t> toBytes(std::string_view s) {
    std::vector<std::uint8_t> out{};
    out.reserve(s.size());
    for (const char ch : s) {
        out.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return out;
}

TEST(TestPowerCutProtection, WriteAtomicEnforcesBarrierOrderAndProtectsTargetOnSyncFailure) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/cfg"), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/cfg/app.json", toBytes("original")), FileError::Ok);

    fs.clearBarrierLog();
    ASSERT_EQ(fs.writeAtomic("/cfg/app.json", toBytes("updated")), FileError::Ok);
    const std::vector<std::string> log{fs.barrierLog()};
    ASSERT_EQ(log.size(), 4U);
    EXPECT_EQ(log[0U], "writeTemp:/cfg/app.json");
    EXPECT_EQ(log[1U], "syncFile:/cfg/app.json");
    EXPECT_EQ(log[2U], "replace:/cfg/app.json");
    EXPECT_EQ(log[3U], "syncDir:/cfg");
    EXPECT_EQ(fs.syncFileCount(), 1U);
    EXPECT_EQ(fs.syncDirCount(), 1U);

    // Fault-inject SyncFailed on file barrier: destination bytes must stay intact.
    fs.setNextSyncFileError(FileError::SyncFailed);
    EXPECT_EQ(fs.writeAtomic("/cfg/app.json", toBytes("corrupt-candidate")), FileError::SyncFailed);

    std::vector<std::uint8_t> readBack{};
    ASSERT_EQ(fs.readBytes("/cfg/app.json", readBack), FileError::Ok);
    EXPECT_EQ(readBack, toBytes("updated"));
}

TEST(TestPowerCutProtection, StreamingCopierSyncsPartFileBeforePromotion) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/src"), FileError::Ok);
    ASSERT_EQ(fs.createDirs("/dst"), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/src/video.mkv", toBytes("0123456789ABCDEF")), FileError::Ok);

    StreamCopyOptions opts{};
    opts.chunkBytes = 4096U;
    opts.verifyHash = true;
    CancelToken cancel{};

    // First writeAtomic(meta) will consume 1 syncFile; inject SyncFailed right before promotion.
    // Run a clean copy first and verify syncFile(.tfm-part) occurred before rename.
    fs.clearBarrierLog();
    const StreamCopyResult okRes{
        StreamingCopier::copyFile(fs, "/src/video.mkv", fs, "/dst/video.mkv",
                                  tfm::file::ContentHash{}, opts, cancel)};
    EXPECT_EQ(okRes.error, CopyError::Ok);

    const std::vector<std::string> log{fs.barrierLog()};
    bool sawPartSync{false};
    bool sawRenameAfterSync{false};
    for (const std::string& entry : log) {
        if (entry == "syncFile:/dst/video.mkv.tfm-part") {
            sawPartSync = true;
        } else if (sawPartSync && (entry == "rename:/dst/video.mkv.tfm-part->/dst/video.mkv")) {
            sawRenameAfterSync = true;
        }
    }
    EXPECT_TRUE(sawPartSync);
    EXPECT_TRUE(sawRenameAfterSync);
}

TEST(TestPowerCutProtection, RenameJournalRecoversMidBatchPowerCutViaRollbackAndResume) {
    // 1. Simulate mid-batch power cut after move 1 of 3 (both move 2 and rollback fail -> journal remains).
    {
        MockFileSystem fs{};
        ASSERT_EQ(fs.createDirs("/lib"), FileError::Ok);
        ASSERT_EQ(fs.createDirs("/cfg"), FileError::Ok);
        ASSERT_EQ(fs.writeAtomic("/lib/a.mkv", toBytes("A")), FileError::Ok);
        ASSERT_EQ(fs.writeAtomic("/lib/a.nfo", toBytes("N")), FileError::Ok);
        ASSERT_EQ(fs.writeAtomic("/lib/a.srt", toBytes("S")), FileError::Ok);

        RenamePlan plan{};
        plan.items = {
            RenameItem{"/lib/a.mkv", "/lib/b.mkv"},
            RenameItem{"/lib/a.nfo", "/lib/b.nfo"},
            RenameItem{"/lib/a.srt", "/lib/b.srt"}
        };

        // Allow exactly 1 rename to succeed, then fail all subsequent renames (simulating sudden power cut).
        fs.setRenameFailAfter(1U, FileError::IoError);
        const RenameResult res{RenamerEngine::applyPlan(plan, fs, "/cfg/rename_journal.json")};
        EXPECT_EQ(res.error, RenameError::IoError);
        EXPECT_FALSE(res.rolledBack);
        EXPECT_TRUE(fs.exists("/cfg/rename_journal.json"));
        EXPECT_TRUE(fs.exists("/lib/b.mkv"));
        EXPECT_FALSE(fs.exists("/lib/a.mkv"));
        EXPECT_TRUE(fs.exists("/lib/a.nfo"));

        // Power restored -> Rollback mode reverts b.mkv -> a.mkv and removes journal.
        fs.clearRenameFail();
        const RecoveryReport rb{
            RenameJournalStore::recover(fs, "/cfg/rename_journal.json", JournalRecoveryMode::Rollback)};
        EXPECT_TRUE(rb.ok);
        EXPECT_TRUE(rb.foundJournal);
        EXPECT_EQ(rb.reverted, 1U);
        EXPECT_EQ(rb.conflicts, 0U);
        EXPECT_TRUE(fs.exists("/lib/a.mkv"));
        EXPECT_FALSE(fs.exists("/lib/b.mkv"));
        EXPECT_FALSE(fs.exists("/cfg/rename_journal.json"));

        // Second recovery call is cleanly idempotent.
        const RecoveryReport idem{
            RenameJournalStore::recover(fs, "/cfg/rename_journal.json", JournalRecoveryMode::Rollback)};
        EXPECT_TRUE(idem.ok);
        EXPECT_FALSE(idem.foundJournal);
    }

    // 2. Resume mode completes remaining 2 moves forward.
    {
        MockFileSystem fs{};
        ASSERT_EQ(fs.createDirs("/lib"), FileError::Ok);
        ASSERT_EQ(fs.createDirs("/cfg"), FileError::Ok);
        ASSERT_EQ(fs.writeAtomic("/lib/b.mkv", toBytes("A")), FileError::Ok);
        ASSERT_EQ(fs.writeAtomic("/lib/a.nfo", toBytes("N")), FileError::Ok);
        ASSERT_EQ(fs.writeAtomic("/lib/a.srt", toBytes("S")), FileError::Ok);

        RenameJournal j{};
        j.createdEpochMs = 1700000000000ULL;
        j.moves = {
            RenameJournalEntry{"/lib/a.mkv", "/lib/b.mkv"},
            RenameJournalEntry{"/lib/a.nfo", "/lib/b.nfo"},
            RenameJournalEntry{"/lib/a.srt", "/lib/b.srt"}
        };
        ASSERT_EQ(RenameJournalStore::save(fs, "/cfg/rename_journal.json", j), FileError::Ok);

        const RecoveryReport res{
            RenameJournalStore::recover(fs, "/cfg/rename_journal.json", JournalRecoveryMode::Resume)};
        EXPECT_TRUE(res.ok);
        EXPECT_EQ(res.resumed, 2U);
        EXPECT_EQ(res.conflicts, 0U);
        EXPECT_TRUE(fs.exists("/lib/b.mkv"));
        EXPECT_TRUE(fs.exists("/lib/b.nfo"));
        EXPECT_TRUE(fs.exists("/lib/b.srt"));
        EXPECT_FALSE(fs.exists("/cfg/rename_journal.json"));
    }
}

TEST(TestPowerCutProtection, RenameJournalRejectsCorruptTraversalAndPreservesConflicts) {
    RenameJournal parsed{};
    EXPECT_FALSE(RenameJournalStore::parse("", parsed));
    EXPECT_FALSE(RenameJournalStore::parse("WRONG_HEADER\n", parsed));
    EXPECT_FALSE(RenameJournalStore::parse("TFM_RENAME_JOURNAL_V1\nMOVE\t/a/../evil\t/b\n", parsed));
    EXPECT_FALSE(RenameJournalStore::parse("TFM_RENAME_JOURNAL_V1\nMOVE\t/a\t/b\textra\n", parsed));
    const std::string oversized(RenameJournal::kMaxJournalBytes + 16U, 'A');
    EXPECT_FALSE(RenameJournalStore::parse(oversized, parsed));

    // Conflict (both from and to exist): recovery leaves journal intact and reports conflict.
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/lib"), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/a.mkv", toBytes("A")), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/b.mkv", toBytes("B")), FileError::Ok);
    RenameJournal j{};
    j.moves = {RenameJournalEntry{"/lib/a.mkv", "/lib/b.mkv"}};
    ASSERT_EQ(RenameJournalStore::save(fs, "/lib/rename_journal.json", j), FileError::Ok);

    const RecoveryReport rep{
        RenameJournalStore::recover(fs, "/lib/rename_journal.json", JournalRecoveryMode::Rollback)};
    EXPECT_FALSE(rep.ok);
    EXPECT_EQ(rep.conflicts, 1U);
    EXPECT_TRUE(fs.exists("/lib/rename_journal.json"));
}

TEST(TestPowerCutProtection, TempFileCleanerIsZeroHeapAndSweepsOnlyStaleOrphans) {
    static_assert(noexcept(TempFileCleaner::isTempFileName(".tfm-tmp-1-2", *static_cast<std::uint64_t*>(nullptr))),
                  "isTempFileName must be noexcept");
    {
        tfm::test::ZeroHeapGuard guard{};
        std::uint64_t pid{0U};
        EXPECT_TRUE(TempFileCleaner::isTempFileName(".tfm-tmp-42-7", pid));
        EXPECT_EQ(pid, 42U);
        EXPECT_FALSE(TempFileCleaner::isTempFileName(".tmmignore", pid));
        EXPECT_FALSE(TempFileCleaner::isTempFileName(".tfm-tmp-abc-1", pid));
        EXPECT_FALSE(TempFileCleaner::isTempFileName(".tfm-tmp-42-", pid));
        EXPECT_EQ(guard.allocCount(), 0U);
    }

    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/data"), FileError::Ok);

    const std::int64_t nowMs{1700010000000};
    // 1. Stale orphan from dead PID 111 (2 hours old) -> MUST be removed.
    fs.setClockMs(nowMs - 7200000);
    ASSERT_EQ(fs.writeAtomic("/data/.tfm-tmp-111-1", toBytes("stale-data")), FileError::Ok);
    // 2. Stale temp from LIVE PID 999 -> MUST be skipped.
    ASSERT_EQ(fs.writeAtomic("/data/.tfm-tmp-999-2", toBytes("live-pid")), FileError::Ok);
    // 3. Recent temp from dead PID 222 (10 seconds old) -> MUST be skipped.
    fs.setClockMs(nowMs - 10000);
    ASSERT_EQ(fs.writeAtomic("/data/.tfm-tmp-222-3", toBytes("recent")), FileError::Ok);
    // 4. Normal config file -> MUST be untouched.
    ASSERT_EQ(fs.writeAtomic("/data/app.json", toBytes("{}")), FileError::Ok);

    const SweepReport rep{TempFileCleaner::sweep(fs, "/data", nowMs, 3600000, 999U)};
    EXPECT_EQ(rep.removedFiles, 1U);
    EXPECT_EQ(rep.skippedActive, 2U);
    EXPECT_EQ(rep.reclaimedBytes, 10U);
    EXPECT_FALSE(fs.exists("/data/.tfm-tmp-111-1"));
    EXPECT_TRUE(fs.exists("/data/.tfm-tmp-999-2"));
    EXPECT_TRUE(fs.exists("/data/.tfm-tmp-222-3"));
    EXPECT_TRUE(fs.exists("/data/app.json"));
}

TEST(TestPowerCutProtection, LocalFileSystemRealOsBarriersSucceedCleanly) {
    namespace fs = std::filesystem;
    const auto stamp{std::chrono::steady_clock::now().time_since_epoch().count()};
    const fs::path root{fs::temp_directory_path() / ("tfm_powercut_test_" + std::to_string(stamp))};
    fs::create_directories(root);

    LocalFileSystem lfs{};
    const std::string rootStr{root.u8string()};
    const std::string fileA{rootStr + "/config.json"};
    const std::string fileB{rootStr + "/config_renamed.json"};
    const std::string lockF{rootStr + "/sync.lock"};

    EXPECT_EQ(lfs.writeAtomic(fileA, toBytes("{\"v\":1}")), FileError::Ok);
    EXPECT_EQ(lfs.syncFile(fileA), FileError::Ok);
    EXPECT_EQ(lfs.syncDir(rootStr), FileError::Ok);
    EXPECT_EQ(lfs.createFileExclusive(lockF, toBytes("lock")), FileError::Ok);
    EXPECT_EQ(lfs.renameFile(fileA, fileB), FileError::Ok);
    EXPECT_EQ(lfs.removeFile(lockF), FileError::Ok);

    std::vector<std::uint8_t> readBack{};
    ASSERT_EQ(lfs.readBytes(fileB, readBack), FileError::Ok);
    EXPECT_EQ(readBack, toBytes("{\"v\":1}"));

    std::error_code ec{};
    fs::remove_all(root, ec);
}

TEST(PowerCutProtectionTests, RenameJournalDefaultPathAutoCreateDirsAndCollisionGuard) {
    EXPECT_EQ(RenameJournalStore::defaultPath(""), "");
    EXPECT_EQ(RenameJournalStore::defaultPath("/"), "");
    EXPECT_EQ(RenameJournalStore::defaultPath("/cfg"), "/cfg/rename_journal.json");
    EXPECT_EQ(RenameJournalStore::defaultPath("/cfg/"), "/cfg/rename_journal.json");
    EXPECT_EQ(RenameJournalStore::defaultPath("C:\\cfg\\"), "C:\\cfg/rename_journal.json");

    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/lib"), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/a.mkv", {1U, 2U}), FileError::Ok);

    // 1. save() auto-creates missing parent directory /new_cfg.
    RenameJournal j{};
    j.moves.push_back(RenameJournalEntry{"/lib/a.mkv", "/lib/b.mkv"});
    const std::string jPath{RenameJournalStore::defaultPath("/new_cfg")};
    EXPECT_EQ(RenameJournalStore::save(fs, jPath, j), FileError::Ok);
    EXPECT_TRUE(fs.exists(jPath));

    // 2. applyPlan() refuses with RenameError::Collision when unrecovered journal exists.
    RenamePlan plan{};
    plan.items.push_back(RenameItem{"/lib/a.mkv", "/lib/c.mkv"});
    const RenameResult blocked{RenamerEngine::applyPlan(plan, fs, jPath)};
    EXPECT_EQ(blocked.error, RenameError::Collision);
    EXPECT_EQ(blocked.appliedCount, 0U);
    EXPECT_TRUE(fs.exists("/lib/a.mkv"));
    EXPECT_FALSE(fs.exists("/lib/c.mkv"));
    EXPECT_TRUE(fs.exists(jPath));

    // 3. Removing the stale journal allows applyPlan() to proceed and clean up after itself.
    ASSERT_EQ(fs.removeFile(jPath), FileError::Ok);
    const RenameResult okRes{RenamerEngine::applyPlan(plan, fs, jPath)};
    EXPECT_EQ(okRes.error, RenameError::Ok);
    EXPECT_EQ(okRes.appliedCount, 1U);
    EXPECT_TRUE(fs.exists("/lib/c.mkv"));
    EXPECT_FALSE(fs.exists(jPath));
}

TEST(TestPowerCutProtection, CaseOnlyRenameJournalRecoveryHandlesStrandedCaseTmp) {
    // 1. Rollback recovers stranded <fromPath>.tfm-case-tmp back to fromPath.
    {
        MockFileSystem fs{};
        ASSERT_EQ(fs.createDirs("/c_lib"), FileError::Ok);
        ASSERT_EQ(fs.writeAtomic("/c_lib/movie.mkv.tfm-case-tmp", toBytes("video")), FileError::Ok);
        RenameJournal j{};
        j.moves.push_back(RenameJournalEntry{"/c_lib/movie.mkv", "/c_lib/Movie.mkv"});
        ASSERT_EQ(RenameJournalStore::save(fs, "/c_lib/rename_journal.json", j), FileError::Ok);

        const RecoveryReport rep{
            RenameJournalStore::recover(fs, "/c_lib/rename_journal.json", JournalRecoveryMode::Rollback)};
        EXPECT_TRUE(rep.ok);
        EXPECT_EQ(rep.reverted, 1U);
        EXPECT_EQ(rep.conflicts, 0U);
        EXPECT_TRUE(fs.exists("/c_lib/movie.mkv"));
        EXPECT_FALSE(fs.exists("/c_lib/movie.mkv.tfm-case-tmp"));
        EXPECT_FALSE(fs.exists("/c_lib/rename_journal.json"));
    }

    // 2. Resume completes stranded <fromPath>.tfm-case-tmp forward to toPath.
    {
        MockFileSystem fs{};
        ASSERT_EQ(fs.createDirs("/c_lib"), FileError::Ok);
        ASSERT_EQ(fs.writeAtomic("/c_lib/movie.mkv.tfm-case-tmp", toBytes("video")), FileError::Ok);
        RenameJournal j{};
        j.moves.push_back(RenameJournalEntry{"/c_lib/movie.mkv", "/c_lib/Movie.mkv"});
        ASSERT_EQ(RenameJournalStore::save(fs, "/c_lib/rename_journal.json", j), FileError::Ok);

        const RecoveryReport rep{
            RenameJournalStore::recover(fs, "/c_lib/rename_journal.json", JournalRecoveryMode::Resume)};
        EXPECT_TRUE(rep.ok);
        EXPECT_EQ(rep.resumed, 1U);
        EXPECT_EQ(rep.conflicts, 0U);
        EXPECT_TRUE(fs.exists("/c_lib/Movie.mkv"));
        EXPECT_FALSE(fs.exists("/c_lib/movie.mkv.tfm-case-tmp"));
        EXPECT_FALSE(fs.exists("/c_lib/rename_journal.json"));
    }

    // 3. Ambiguous state (both fromPath and .tfm-case-tmp exist) reports conflict and keeps journal.
    {
        MockFileSystem fs{};
        ASSERT_EQ(fs.createDirs("/c_lib"), FileError::Ok);
        ASSERT_EQ(fs.writeAtomic("/c_lib/movie.mkv", toBytes("orig")), FileError::Ok);
        ASSERT_EQ(fs.writeAtomic("/c_lib/movie.mkv.tfm-case-tmp", toBytes("tmp")), FileError::Ok);
        RenameJournal j{};
        j.moves.push_back(RenameJournalEntry{"/c_lib/movie.mkv", "/c_lib/Movie.mkv"});
        ASSERT_EQ(RenameJournalStore::save(fs, "/c_lib/rename_journal.json", j), FileError::Ok);

        const RecoveryReport rep{
            RenameJournalStore::recover(fs, "/c_lib/rename_journal.json", JournalRecoveryMode::Rollback)};
        EXPECT_FALSE(rep.ok);
        EXPECT_EQ(rep.conflicts, 1U);
        EXPECT_TRUE(fs.exists("/c_lib/rename_journal.json"));
    }
}

TEST(TestPowerCutProtection, TempFileCleanerRecursiveMultiPatternAndDepthCap) {
    static_assert(noexcept(TempFileCleaner::isArtifactFileName("a.tfm-part", true, true)),
                  "isArtifactFileName must be noexcept");
    {
        tfm::test::ZeroHeapGuard guard{};
        EXPECT_TRUE(TempFileCleaner::isArtifactFileName("movie.mkv.tfm-part", true, false));
        EXPECT_TRUE(TempFileCleaner::isArtifactFileName("movie.mkv.tfm-part.meta", true, false));
        EXPECT_FALSE(TempFileCleaner::isArtifactFileName(".tfm-part", true, false));
        EXPECT_TRUE(TempFileCleaner::isArtifactFileName("movie.mkv.tfm-case-tmp", false, true));
        EXPECT_FALSE(TempFileCleaner::isArtifactFileName("movie.mkv.tfm-case-tmp", true, false));
        EXPECT_FALSE(TempFileCleaner::isArtifactFileName("movie.mkv", true, true));
        EXPECT_EQ(guard.allocCount(), 0U);
    }

    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/root/sub1/sub2"), FileError::Ok);
    const std::int64_t nowMs{1700020000000};
    fs.setClockMs(nowMs - 7200000); // 2 hours old (stale)
    ASSERT_EQ(fs.writeAtomic("/root/.tfm-tmp-111-1", toBytes("a")), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/root/sub1/vid.mkv.tfm-part", toBytes("bb")), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/root/sub1/vid.mkv.tfm-part.meta", toBytes("ccc")), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/root/sub1/old.mkv.tfm-case-tmp", toBytes("dddd")), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/root/sub1/sub2/deep.mkv.tfm-part", toBytes("eeeee")), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/root/sub1/keep.mkv", toBytes("keep")), FileError::Ok);

    // Recent artifact must be skipped by minAgeMs.
    fs.setClockMs(nowMs - 5000);
    ASSERT_EQ(fs.writeAtomic("/root/sub1/fresh.mkv.tfm-part", toBytes("fresh")), FileError::Ok);

    // maxDepth = 1 cleans /root and /root/sub1, but stops before /root/sub1/sub2.
    tfm::file::SweepOptions opts{};
    opts.minAgeMs = 3600000;
    opts.livePid = 999U;
    opts.recursive = true;
    opts.maxDepth = 1U;
    opts.includePartFiles = true;
    opts.includeCaseTmp = true;
    const SweepReport rep{TempFileCleaner::sweepWithOptions(fs, "/root", nowMs, opts)};
    EXPECT_EQ(rep.removedFiles, 4U);
    EXPECT_EQ(rep.skippedActive, 1U);
    EXPECT_EQ(rep.reclaimedBytes, 10U);
    EXPECT_FALSE(fs.exists("/root/.tfm-tmp-111-1"));
    EXPECT_FALSE(fs.exists("/root/sub1/vid.mkv.tfm-part"));
    EXPECT_FALSE(fs.exists("/root/sub1/vid.mkv.tfm-part.meta"));
    EXPECT_FALSE(fs.exists("/root/sub1/old.mkv.tfm-case-tmp"));
    EXPECT_TRUE(fs.exists("/root/sub1/sub2/deep.mkv.tfm-part"));
    EXPECT_TRUE(fs.exists("/root/sub1/fresh.mkv.tfm-part"));
    EXPECT_TRUE(fs.exists("/root/sub1/keep.mkv"));
}

TEST(TestPowerCutProtection, RenameJournalIntegritySentinelRejectsTruncationBitFlipAndTrailing) {
    RenameJournal orig{};
    orig.createdEpochMs = 1700030000000U;
    orig.moves.push_back(RenameJournalEntry{"/lib/a.mkv", "/lib/A.mkv"});
    orig.moves.push_back(RenameJournalEntry{"/lib/b.mkv", "/lib/B.mkv"});

    const std::string validText{RenameJournalStore::serialize(orig)};
    EXPECT_NE(validText.find("\nEND\t2\t"), std::string::npos);

    // 1. Valid serialized payload round-trips cleanly.
    RenameJournal parsed{};
    ASSERT_TRUE(RenameJournalStore::parse(validText, parsed));
    EXPECT_EQ(parsed.createdEpochMs, orig.createdEpochMs);
    ASSERT_EQ(parsed.moves.size(), 2U);

    // 2. Truncated payload missing END footer must be rejected.
    const std::size_t endPos{validText.find("END\t")};
    ASSERT_NE(endPos, std::string::npos);
    EXPECT_FALSE(RenameJournalStore::parse(validText.substr(0U, endPos), parsed));

    // 3. Single-character bit flip in a MOVE path fails SHA-256 verification.
    std::string flipped{validText};
    const std::size_t pathPos{flipped.find("/lib/a.mkv")};
    ASSERT_NE(pathPos, std::string::npos);
    flipped[pathPos + 5U] = 'z';
    EXPECT_FALSE(RenameJournalStore::parse(flipped, parsed));

    // 4. Move-count mismatch in END sentinel fails verification.
    std::string badCount{validText};
    badCount[endPos + 4U] = '9';
    EXPECT_FALSE(RenameJournalStore::parse(badCount, parsed));

    // 5. Trailing non-empty line after END sentinel fails verification.
    EXPECT_FALSE(RenameJournalStore::parse(validText + "MOVE\t/lib/c.mkv\t/lib/C.mkv\n", parsed));
}

} // namespace
