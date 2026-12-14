/// @file TestSyncPlanOverrides.cpp
/// @brief Zero-heap, MC/DC override validation, and SyncEngine planOnce/executePlan tests.
#include <cstddef>
#include <cstdint>

#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "FileTypes.h"
#include "FileValueObjects.h"
#include "LocalFolderSyncChannel.h"
#include "MockFileSystem.h"
#include "SyncEngine.h"
#include "SyncPlanOverrides.h"
#include "SyncTypes.h"
#include "SyncValueObjects.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::file::FileError;
using tfm::file::FileSize;
using tfm::file::FileTimestamp;
using tfm::file::RelativePath;
using tfm::sync::ConflictKind;
using tfm::sync::ConflictPolicy;
using tfm::sync::LocalFolderConfig;
using tfm::sync::LocalFolderSyncChannel;
using tfm::sync::NodeId;
using tfm::sync::SyncAction;
using tfm::sync::SyncActionKind;
using tfm::sync::SyncActionOverride;
using tfm::sync::SyncConfig;
using tfm::sync::SyncEngine;
using tfm::sync::SyncEntry;
using tfm::sync::SyncError;
using tfm::sync::SyncPlan;
using tfm::sync::SyncPlanOverrides;
using tfm::sync::SyncSummary;
using tfm::sync::SyncVariant;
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

TEST(TestSyncPlanOverrides, CanOverrideAndApplySingleAreZeroHeapAndEnforcePreconditions) {
    SyncAction localOnly{};
    localOnly.kind = SyncActionKind::PushFile;
    localOnly.localEntry = makeEntry("local.mkv", 100U, 10);

    SyncAction remoteOnly{};
    remoteOnly.kind = SyncActionKind::PullFile;
    remoteOnly.remoteEntry = makeEntry("remote.mkv", 200U, 20);

    SyncAction conflict{};
    conflict.kind = SyncActionKind::Conflict;
    conflict.conflictKind = ConflictKind::BothModified;
    conflict.localEntry = makeEntry("both.mkv", 300U, 30);
    conflict.remoteEntry = makeEntry("both.mkv", 400U, 40);

    tfm::test::ZeroHeapGuard guard{};

    // Local-only: Push/Skip/Default valid; Pull invalid.
    EXPECT_TRUE(SyncPlanOverrides::canOverride(localOnly, SyncActionOverride::Default));
    EXPECT_TRUE(SyncPlanOverrides::canOverride(localOnly, SyncActionOverride::Push));
    EXPECT_TRUE(SyncPlanOverrides::canOverride(localOnly, SyncActionOverride::Skip));
    EXPECT_FALSE(SyncPlanOverrides::canOverride(localOnly, SyncActionOverride::Pull));
    EXPECT_FALSE(SyncPlanOverrides::applySingle(localOnly, SyncActionOverride::Pull));
    EXPECT_EQ(localOnly.kind, SyncActionKind::PushFile);

    // Remote-only: Pull/Skip/Default valid; Push invalid.
    EXPECT_TRUE(SyncPlanOverrides::canOverride(remoteOnly, SyncActionOverride::Pull));
    EXPECT_FALSE(SyncPlanOverrides::canOverride(remoteOnly, SyncActionOverride::Push));
    EXPECT_FALSE(SyncPlanOverrides::applySingle(remoteOnly, SyncActionOverride::Push));
    EXPECT_EQ(remoteOnly.kind, SyncActionKind::PullFile);

    // Conflict overridden to Push clears conflictKind and becomes PushFile.
    EXPECT_TRUE(SyncPlanOverrides::applySingle(conflict, SyncActionOverride::Push));
    EXPECT_EQ(conflict.kind, SyncActionKind::PushFile);
    EXPECT_EQ(conflict.conflictKind, ConflictKind::None);

    // Skip turns any action into NoOp.
    EXPECT_TRUE(SyncPlanOverrides::applySingle(localOnly, SyncActionOverride::Skip));
    EXPECT_EQ(localOnly.kind, SyncActionKind::NoOp);
}

TEST(TestSyncPlanOverrides, ApplyAllHandlesMismatchedOverrideVectorLengthsSafely) {
    SyncPlan base{};
    SyncAction a1{};
    a1.kind = SyncActionKind::PushFile;
    a1.localEntry = makeEntry("a.bin", 10U, 1);
    SyncAction a2{};
    a2.kind = SyncActionKind::PullFile;
    a2.remoteEntry = makeEntry("b.bin", 20U, 2);
    base.actions = {a1, a2};

    // Shorter override vector: only index 0 overridden.
    const SyncPlan shorter{SyncPlanOverrides::applyAll(base, {SyncActionOverride::Skip})};
    ASSERT_EQ(shorter.actions.size(), 2U);
    EXPECT_EQ(shorter.actions[0].kind, SyncActionKind::NoOp);
    EXPECT_EQ(shorter.actions[1].kind, SyncActionKind::PullFile);

    // Longer override vector: extra trailing elements safely ignored.
    const SyncPlan longer{SyncPlanOverrides::applyAll(
        base, {SyncActionOverride::Default, SyncActionOverride::Skip, SyncActionOverride::Push})};
    ASSERT_EQ(longer.actions.size(), 2U);
    EXPECT_EQ(longer.actions[0].kind, SyncActionKind::PushFile);
    EXPECT_EQ(longer.actions[1].kind, SyncActionKind::NoOp);
}

TEST(TestSyncPlanOverrides, PlanOnceIsReadOnlyAndExecutePlanRespectsOverridesAndSpace) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/local"), FileError::Ok);
    ASSERT_EQ(fs.createDirs("/remote"), FileError::Ok);

    // Local has a small file (4 bytes) and a large file (100 bytes), plus a conflict file.
    ASSERT_EQ(fs.writeAtomic("/local/small.txt", toBytes("tiny")), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/local/huge.bin", std::vector<std::uint8_t>(100U, 0x55U)),
              FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/local/note.txt", toBytes("local-v2")), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/remote/note.txt", toBytes("remote-v2-longer")), FileError::Ok);

    LocalFolderConfig fCfg{};
    fCfg.remoteRoot = "/remote";
    LocalFolderSyncChannel channel{fs, fCfg};

    SyncConfig cfg{};
    cfg.variant = SyncVariant::TwoWay;
    cfg.conflictPolicy = ConflictPolicy::ManualQueue;
    cfg.enableLockfiles = true;
    cfg.enableFreeSpaceCheck = true;

    SyncEngine engine{fs, "/local", channel, NodeId::create("nodeA").value(), cfg};

    // 1. planOnce() is strictly read-only: no files copied, no .tfm.lock left behind.
    SyncPlan plan{};
    std::size_t filtered{0U};
    ASSERT_EQ(engine.planOnce(plan, filtered), SyncError::Ok);
    EXPECT_FALSE(fs.exists("/remote/small.txt"));
    EXPECT_FALSE(fs.exists("/remote/huge.bin"));
    EXPECT_FALSE(fs.exists("/local/.tfm.lock"));
    EXPECT_FALSE(fs.exists("/remote/.tfm.lock"));

    // 2. Restrict remote free space to 32 bytes: unmodified plan would fail (104 bytes > 32).
    fs.setFreeSpaceBytes("/remote", 32U);
    SyncSummary failSummary{};
    EXPECT_EQ(engine.executePlan(plan, failSummary), SyncError::InsufficientSpace);
    EXPECT_FALSE(fs.exists("/remote/small.txt"));
    EXPECT_FALSE(fs.exists("/local/.tfm.lock"));
    EXPECT_FALSE(fs.exists("/remote/.tfm.lock"));

    // 3. Override huge.bin -> Skip and note.txt (Conflict) -> Push (8 bytes).
    //    Total remote required becomes 4 + 8 = 12 bytes <= 32 bytes -> succeeds!
    std::vector<SyncActionOverride> ovrs(plan.actions.size(), SyncActionOverride::Default);
    for (std::size_t i{0U}; i < plan.actions.size(); ++i) {
        if (plan.actions[i].localEntry.has_value()) {
            const std::string_view p{plan.actions[i].localEntry->path.view()};
            if (p == "huge.bin") {
                ovrs[i] = SyncActionOverride::Skip;
            } else if (p == "note.txt") {
                ovrs[i] = SyncActionOverride::Push;
            }
        }
    }

    const SyncPlan effective{SyncPlanOverrides::applyAll(plan, ovrs)};
    SyncSummary okSummary{};
    ASSERT_EQ(engine.executePlan(effective, okSummary), SyncError::Ok);
    EXPECT_EQ(okSummary.pushedFiles, 2U);
    EXPECT_TRUE(okSummary.unresolvedConflicts.empty());
    EXPECT_TRUE(fs.exists("/remote/small.txt"));
    EXPECT_FALSE(fs.exists("/remote/huge.bin"));

    std::vector<std::uint8_t> noteBytes{};
    ASSERT_EQ(fs.readBytes("/remote/note.txt", noteBytes), FileError::Ok);
    EXPECT_EQ(noteBytes, toBytes("local-v2"));
    EXPECT_FALSE(fs.exists("/local/.tfm.lock"));
    EXPECT_FALSE(fs.exists("/remote/.tfm.lock"));
}

} // namespace
