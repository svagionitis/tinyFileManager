/// @file TestSyncPlannerAndConflicts.cpp
/// @brief Unit and MC/DC tests for FreeFileSync-inspired SyncPlanner and ConflictResolver.
#include <cstdint>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "ConflictResolver.h"
#include "ContentHasher.h"
#include "SyncPlanner.h"

namespace {

using tfm::file::ContentHash;
using tfm::file::ContentHasher;
using tfm::file::FileSize;
using tfm::file::FileTimestamp;
using tfm::file::RelativePath;
using tfm::sync::ConflictDecision;
using tfm::sync::ConflictKind;
using tfm::sync::ConflictPolicy;
using tfm::sync::ConflictResolver;
using tfm::sync::SyncAction;
using tfm::sync::SyncActionKind;
using tfm::sync::SyncEntry;
using tfm::sync::SyncPlan;
using tfm::sync::SyncPlanner;
using tfm::sync::SyncRevision;
using tfm::sync::SyncVariant;

[[nodiscard]] SyncEntry makeEntry(std::string_view rel,
                                  std::string_view content,
                                  std::int64_t mtimeMs) {
    ContentHasher h{};
    if (!content.empty()) {
        h.update(reinterpret_cast<const std::uint8_t*>(content.data()), content.size());
    }
    SyncEntry e{};
    e.path = RelativePath::create(rel).value();
    e.hash = h.finalize();
    e.size = FileSize{content.size()};
    e.mtime = FileTimestamp{mtimeMs};
    e.revision = SyncRevision{1U};
    return e;
}

TEST(TestSyncPlannerAndConflicts, TwoWayDetectsCreateDeleteModifyAndConflicts) {
    const SyncEntry baseA{makeEntry("a.txt", "v1", 1000)};
    const SyncEntry baseB{makeEntry("b.txt", "v1", 1000)};
    const SyncEntry baseC{makeEntry("c.txt", "v1", 1000)};

    // a.txt: remote deleted (local unchanged) -> DeleteLocal
    // b.txt: both modified differently -> Conflict (BothModified)
    // c.txt: local modified, remote deleted -> Conflict (ModifyDelete)
    // d.txt: new local -> PushFile
    // e.txt: new remote -> PullFile
    const std::vector<SyncEntry> baseline{baseA, baseB, baseC};
    const std::vector<SyncEntry> local{
        baseA,
        makeEntry("b.txt", "v2-local", 2000),
        makeEntry("c.txt", "v2-local", 2000),
        makeEntry("d.txt", "new-local", 2000)};
    const std::vector<SyncEntry> remote{
        makeEntry("b.txt", "v2-remote", 3000),
        makeEntry("e.txt", "new-remote", 2000)};

    const SyncPlan plan{SyncPlanner::plan(baseline, local, remote, SyncVariant::TwoWay)};
    ASSERT_EQ(plan.actions.size(), 5U);

    EXPECT_EQ(plan.actions[0U].kind, SyncActionKind::DeleteLocal);
    EXPECT_EQ(plan.actions[1U].kind, SyncActionKind::Conflict);
    EXPECT_EQ(plan.actions[1U].conflictKind, ConflictKind::BothModified);
    EXPECT_EQ(plan.actions[2U].kind, SyncActionKind::Conflict);
    EXPECT_EQ(plan.actions[2U].conflictKind, ConflictKind::ModifyDelete);
    EXPECT_EQ(plan.actions[3U].kind, SyncActionKind::PushFile);
    EXPECT_EQ(plan.actions[4U].kind, SyncActionKind::PullFile);
}

TEST(TestSyncPlannerAndConflicts, DetectsMovesBySha256WithoutReTransfer) {
    const SyncEntry orig{makeEntry("Movies/old.mkv", "big-video-payload", 1000)};
    const SyncEntry renamed{makeEntry("Movies/new.mkv", "big-video-payload", 1000)};

    // Local renamed old.mkv -> new.mkv; remote still has old.mkv.
    const SyncPlan moveRem{SyncPlanner::plan({orig}, {renamed}, {orig}, SyncVariant::TwoWay)};
    ASSERT_EQ(moveRem.actions.size(), 1U);
    EXPECT_EQ(moveRem.actions[0U].kind, SyncActionKind::MoveRemote);
    ASSERT_TRUE(moveRem.actions[0U].moveFromPath.has_value());
    EXPECT_EQ(moveRem.actions[0U].moveFromPath->view(), "Movies/old.mkv");
    EXPECT_EQ(moveRem.actions[0U].localEntry->path.view(), "Movies/new.mkv");

    // Remote renamed old.mkv -> new.mkv; local still has old.mkv.
    const SyncPlan moveLoc{SyncPlanner::plan({orig}, {orig}, {renamed}, SyncVariant::TwoWay)};
    ASSERT_EQ(moveLoc.actions.size(), 1U);
    EXPECT_EQ(moveLoc.actions[0U].kind, SyncActionKind::MoveLocal);
    EXPECT_EQ(moveLoc.actions[0U].moveFromPath->view(), "Movies/old.mkv");
    EXPECT_EQ(moveLoc.actions[0U].remoteEntry->path.view(), "Movies/new.mkv");
}

TEST(TestSyncPlannerAndConflicts, MirrorAndUpdateVariantsFollowFreeFileSyncRules) {
    const SyncEntry locOnly{makeEntry("loc.txt", "L", 5000)};
    const SyncEntry remOnly{makeEntry("rem.txt", "R", 5000)};

    const SyncPlan mirrorPlan{SyncPlanner::plan({}, {locOnly}, {remOnly}, SyncVariant::Mirror)};
    ASSERT_EQ(mirrorPlan.actions.size(), 2U);
    EXPECT_EQ(mirrorPlan.actions[0U].kind, SyncActionKind::PushFile);
    EXPECT_EQ(mirrorPlan.actions[1U].kind, SyncActionKind::DeleteRemote);

    const SyncPlan updatePlan{SyncPlanner::plan({}, {locOnly}, {remOnly}, SyncVariant::Update)};
    ASSERT_EQ(updatePlan.actions.size(), 1U);
    EXPECT_EQ(updatePlan.actions[0U].kind, SyncActionKind::PushFile);
}

TEST(TestSyncPlannerAndConflicts, ConflictResolverPoliciesAndPathBuilder) {
    SyncAction act{};
    act.kind = SyncActionKind::Conflict;
    act.conflictKind = ConflictKind::BothModified;
    act.localEntry = makeEntry("Movies/m.nfo", "L", 1000);
    act.remoteEntry = makeEntry("Movies/m.nfo", "R", 5000);

    EXPECT_EQ(ConflictResolver::resolve(act, ConflictPolicy::ManualQueue),
              ConflictDecision::QueueManual);
    EXPECT_EQ(ConflictResolver::resolve(act, ConflictPolicy::KeepBoth),
              ConflictDecision::KeepBoth);
    EXPECT_EQ(ConflictResolver::resolve(act, ConflictPolicy::LocalWins),
              ConflictDecision::UseLocal);
    EXPECT_EQ(ConflictResolver::resolve(act, ConflictPolicy::RemoteWins),
              ConflictDecision::UseRemote);
    EXPECT_EQ(ConflictResolver::resolve(act, ConflictPolicy::NewestMtime),
              ConflictDecision::UseRemote);

    // Tie on mtime -> KeepBoth
    act.localEntry->mtime = FileTimestamp{5000};
    EXPECT_EQ(ConflictResolver::resolve(act, ConflictPolicy::NewestMtime),
              ConflictDecision::KeepBoth);

    const auto cPath{ConflictResolver::makeConflictPath(
        act.localEntry->path, "nodeA", 1700000000)};
    ASSERT_TRUE(cPath.has_value());
    EXPECT_EQ(cPath->view(), "Movies/m.conflict-nodeA-1700000000.nfo");

    // Filtered planning: excluded baseline+remote file must NOT trigger DeleteRemote.
    tfm::sync::SyncFilterSet global{};
    global.excludePatterns = {"*.tmp"};
    tfm::sync::FolderPairFilter pair{};
    const std::vector<SyncEntry> fBase{makeEntry("cache.tmp", "T1", 1000),
                                       makeEntry("keep.mkv", "K1", 1000)};
    const std::vector<SyncEntry> fLoc{makeEntry("keep.mkv", "K2", 5000)};
    const std::vector<SyncEntry> fRem{makeEntry("cache.tmp", "T1", 1000),
                                      makeEntry("keep.mkv", "K1", 1000)};
    std::size_t skipped{0U};
    const SyncPlan fPlan{SyncPlanner::planFiltered(
        fBase, fLoc, fRem, SyncVariant::Mirror, 2000, global, pair, 5000, &skipped)};
    EXPECT_EQ(skipped, 1U);
    ASSERT_EQ(fPlan.actions.size(), 1U);
    EXPECT_EQ(fPlan.actions[0].kind, SyncActionKind::PushFile);
    EXPECT_EQ(fPlan.actions[0].localEntry->path.view(), "keep.mkv");
}

} // namespace
