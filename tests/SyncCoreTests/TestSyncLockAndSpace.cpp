/// @file TestSyncLockAndSpace.cpp
/// @brief Unit, MC/DC boundary, zero-heap, and fault-injection tests for DirectoryLock and FreeSpaceChecker.
#include <cstdint>

#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "DirectoryLock.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "FreeSpaceChecker.h"
#include "LocalFolderSyncChannel.h"
#include "MockFileSystem.h"
#include "SyncTypes.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::file::FileError;
using tfm::file::FileSize;
using tfm::file::FileTimestamp;
using tfm::file::RelativePath;
using tfm::sync::ConflictKind;
using tfm::sync::ConflictPolicy;
using tfm::sync::DeletionPolicy;
using tfm::sync::DirectoryLock;
using tfm::sync::FreeSpaceChecker;
using tfm::sync::LocalFolderConfig;
using tfm::sync::LocalFolderSyncChannel;
using tfm::sync::LockMetadata;
using tfm::sync::SpaceRequirement;
using tfm::sync::SyncAction;
using tfm::sync::SyncActionKind;
using tfm::sync::SyncConfig;
using tfm::sync::SyncEntry;
using tfm::sync::SyncError;
using tfm::sync::SyncPlan;
using tfm::test::MockFileSystem;

std::vector<std::uint8_t> toBytes(std::string_view text) {
    std::vector<std::uint8_t> out{};
    out.reserve(text.size());
    for (const char ch : text) {
        out.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return out;
}

SyncEntry makeEntry(std::string_view path, std::uint64_t sizeBytes, std::int64_t mtimeMs) {
    SyncEntry entry{};
    entry.path = RelativePath::create(path).value();
    entry.size = FileSize{sizeBytes};
    entry.mtime = FileTimestamp{mtimeMs};
    return entry;
}

TEST(TestSyncLockAndSpace, AcquireReleaseMoveAndDoubleAcquireContention) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/sync"), FileError::Ok);

    {
        DirectoryLock lock1{};
        ASSERT_EQ(DirectoryLock::acquire(fs, "/sync", "nodeA", 10000, 60000, lock1), SyncError::Ok);
        EXPECT_TRUE(lock1.isLocked());
        EXPECT_FALSE(lock1.wasReclaimed());
        EXPECT_EQ(lock1.lockPath(), "/sync/.tfm.lock");
        EXPECT_TRUE(fs.exists("/sync/.tfm.lock"));

        // Verify serialized metadata round-trips cleanly.
        std::vector<std::uint8_t> raw{};
        ASSERT_EQ(fs.readBytes("/sync/.tfm.lock", raw), FileError::Ok);
        LockMetadata meta{};
        ASSERT_TRUE(DirectoryLock::parseMetadata(
            std::string_view{reinterpret_cast<const char*>(raw.data()), raw.size()}, meta));
        EXPECT_EQ(meta.nodeId, "nodeA");
        EXPECT_EQ(meta.acquiredMs, 10000);
        EXPECT_EQ(meta.staleAfterMs, 60000);

        // Concurrent peer cannot acquire while lock is active.
        DirectoryLock lock2{};
        EXPECT_EQ(DirectoryLock::acquire(fs, "/sync", "nodeB", 10500, 60000, lock2),
                  SyncError::Locked);
        EXPECT_FALSE(lock2.isLocked());

        // Move ownership preserves lockfile until moved-to guard exits scope.
        DirectoryLock moved{std::move(lock1)};
        EXPECT_FALSE(lock1.isLocked());
        EXPECT_TRUE(moved.isLocked());
        EXPECT_TRUE(fs.exists("/sync/.tfm.lock"));
    }

    // RAII destructor removed .tfm.lock cleanly.
    EXPECT_FALSE(fs.exists("/sync/.tfm.lock"));

    // Subsequent acquisition succeeds.
    DirectoryLock lock3{};
    ASSERT_EQ(DirectoryLock::acquire(fs, "/sync", "nodeB", 11000, 60000, lock3), SyncError::Ok);
    EXPECT_TRUE(lock3.isLocked());
}

TEST(TestSyncLockAndSpace, StaleLockBoundaryAndReclaim) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/sync"), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic(
                  "/sync/.tfm.lock",
                  toBytes("nodeId=crashedNode\nacquiredMs=10000\nstaleAfterMs=5000\n")),
              FileError::Ok);

    DirectoryLock lock{};
    // staleAfterMs <= 0 disables stale breaking.
    EXPECT_EQ(DirectoryLock::acquire(fs, "/sync", "nodeB", 999999, 0, lock), SyncError::Locked);
    // Clock skew (now <= acquiredMs) never breaks lock.
    EXPECT_EQ(DirectoryLock::acquire(fs, "/sync", "nodeB", 10000, 5000, lock), SyncError::Locked);
    EXPECT_EQ(DirectoryLock::acquire(fs, "/sync", "nodeB", 9000, 5000, lock), SyncError::Locked);
    // Age == staleAfterMs - 1 is still fresh.
    EXPECT_EQ(DirectoryLock::acquire(fs, "/sync", "nodeB", 14999, 5000, lock), SyncError::Locked);

    // Age == staleAfterMs reclaims stale lock atomically.
    ASSERT_EQ(DirectoryLock::acquire(fs, "/sync", "nodeB", 15000, 5000, lock), SyncError::Ok);
    EXPECT_TRUE(lock.isLocked());
    EXPECT_TRUE(lock.wasReclaimed());

    std::vector<std::uint8_t> raw{};
    ASSERT_EQ(fs.readBytes("/sync/.tfm.lock", raw), FileError::Ok);
    LockMetadata meta{};
    ASSERT_TRUE(DirectoryLock::parseMetadata(
        std::string_view{reinterpret_cast<const char*>(raw.data()), raw.size()}, meta));
    EXPECT_EQ(meta.nodeId, "nodeB");
    EXPECT_EQ(meta.acquiredMs, 15000);
}

TEST(TestSyncLockAndSpace, MalformedOversizedAndErrorEdges) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/sync"), FileError::Ok);

    DirectoryLock lock{};
    EXPECT_EQ(DirectoryLock::acquire(fs, "", "nodeA", 1000, 5000, lock), SyncError::InvalidArg);
    EXPECT_EQ(DirectoryLock::acquire(fs, "/sync", "", 1000, 5000, lock), SyncError::InvalidArg);
    EXPECT_EQ(DirectoryLock::acquire(fs, "/missing", "nodeA", 1000, 5000, lock),
              SyncError::NotFound);

    // Malformed / truncated / oversized lockfile is conservatively treated as Locked.
    ASSERT_EQ(fs.writeAtomic("/sync/.tfm.lock", toBytes("corrupt_payload")), FileError::Ok);
    EXPECT_EQ(DirectoryLock::acquire(fs, "/sync", "nodeA", 999999, 5000, lock), SyncError::Locked);

    const std::string huge(DirectoryLock::kMaxLockBytes + 16U, 'x');
    ASSERT_EQ(fs.writeAtomic("/sync/.tfm.lock", toBytes(huge)), FileError::Ok);
    EXPECT_EQ(DirectoryLock::acquire(fs, "/sync", "nodeA", 999999, 5000, lock), SyncError::Locked);

    // Fault injection on createFileExclusive propagates IoError.
    ASSERT_EQ(fs.removeFile("/sync/.tfm.lock"), FileError::Ok);
    fs.setNextError(FileError::IoError);
    EXPECT_EQ(DirectoryLock::acquire(fs, "/sync", "nodeA", 1000, 5000, lock), SyncError::IoError);
}

TEST(TestSyncLockAndSpace, FreeSpaceComputeRequiredIsZeroHeapAndSaturatesOverflow) {
    SyncPlan plan{};
    {
        SyncAction push{};
        push.kind = SyncActionKind::PushFile;
        push.localEntry = makeEntry("a.bin", 1000U, 100);
        plan.actions.push_back(push);
    }
    {
        SyncAction pull{};
        pull.kind = SyncActionKind::PullFile;
        pull.remoteEntry = makeEntry("b.bin", 2500U, 200);
        plan.actions.push_back(pull);
    }
    {
        SyncAction conflict{};
        conflict.kind = SyncActionKind::Conflict;
        conflict.conflictKind = ConflictKind::BothModified;
        conflict.localEntry = makeEntry("c.bin", 300U, 500);
        conflict.remoteEntry = makeEntry("c.bin", 700U, 400);
        plan.actions.push_back(conflict);
    }

    SyncPlan hugePlan{};
    {
        SyncAction big1{};
        big1.kind = SyncActionKind::PushFile;
        big1.localEntry = makeEntry("big1.bin", std::numeric_limits<std::uint64_t>::max() - 10U, 1);
        hugePlan.actions.push_back(big1);

        SyncAction big2{};
        big2.kind = SyncActionKind::PushFile;
        big2.localEntry = makeEntry("big2.bin", 100U, 2);
        hugePlan.actions.push_back(big2);
    }

    tfm::test::ZeroHeapGuard guard{};

    const SpaceRequirement manualReq{FreeSpaceChecker::computeRequired(
        plan, DeletionPolicy::Versioning, ConflictPolicy::ManualQueue, 100U)};
    EXPECT_EQ(manualReq.localBytes, 2600U);
    EXPECT_EQ(manualReq.remoteBytes, 1100U);

    const SpaceRequirement keepBothReq{FreeSpaceChecker::computeRequired(
        plan, DeletionPolicy::Versioning, ConflictPolicy::KeepBoth, 0U)};
    EXPECT_EQ(keepBothReq.localBytes, 3200U);
    EXPECT_EQ(keepBothReq.remoteBytes, 1000U);

    const SpaceRequirement newestReq{FreeSpaceChecker::computeRequired(
        plan, DeletionPolicy::Permanent, ConflictPolicy::NewestMtime, 0U)};
    // c.bin local mtime (500) > remote mtime (400) -> pushed to remote (+300).
    EXPECT_EQ(newestReq.localBytes, 2500U);
    EXPECT_EQ(newestReq.remoteBytes, 1300U);

    // Overflow saturation: remoteBytes clamps at UINT64_MAX; localBytes remains 0 (no margin added).
    const SpaceRequirement satReq{FreeSpaceChecker::computeRequired(
        hugePlan, DeletionPolicy::Permanent, ConflictPolicy::ManualQueue, 512U)};
    EXPECT_EQ(satReq.localBytes, 0U);
    EXPECT_EQ(satReq.remoteBytes, std::numeric_limits<std::uint64_t>::max());
}

TEST(TestSyncLockAndSpace, FreeSpaceVerifyChecksBoundariesAndSkipsZeroByteSides) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/local"), FileError::Ok);
    ASSERT_EQ(fs.createDirs("/remote"), FileError::Ok);

    LocalFolderConfig folderCfg{};
    folderCfg.remoteRoot = "/remote";
    LocalFolderSyncChannel channel{fs, folderCfg};
    ASSERT_EQ(channel.connect(), SyncError::Ok);

    SyncPlan pushOnly{};
    {
        SyncAction push{};
        push.kind = SyncActionKind::PushFile;
        push.localEntry = makeEntry("movie.mkv", 1000U, 100);
        pushOnly.actions.push_back(push);
    }

    SyncConfig cfg{};
    cfg.freeSpaceMarginBytes = 200U;

    // Pure push ignores low local space (0 local writes) and enforces remote space (1000 + 200).
    fs.setFreeSpaceBytes("/local", 0U);
    fs.setFreeSpaceBytes("/remote", 1200U);
    EXPECT_EQ(FreeSpaceChecker::verify(fs, "/local", channel, pushOnly, cfg), SyncError::Ok);

    fs.setFreeSpaceBytes("/remote", 1199U);
    EXPECT_EQ(FreeSpaceChecker::verify(fs, "/local", channel, pushOnly, cfg),
              SyncError::InsufficientSpace);

    // Pure pull enforces local space and ignores low remote space.
    SyncPlan pullOnly{};
    {
        SyncAction pull{};
        pull.kind = SyncActionKind::PullFile;
        pull.remoteEntry = makeEntry("episode.mkv", 500U, 100);
        pullOnly.actions.push_back(pull);
    }
    fs.setFreeSpaceBytes("/remote", 0U);
    fs.setFreeSpaceBytes("/local", 700U);
    EXPECT_EQ(FreeSpaceChecker::verify(fs, "/local", channel, pullOnly, cfg), SyncError::Ok);

    fs.setFreeSpaceBytes("/local", 699U);
    EXPECT_EQ(FreeSpaceChecker::verify(fs, "/local", channel, pullOnly, cfg),
              SyncError::InsufficientSpace);
}

} // namespace
