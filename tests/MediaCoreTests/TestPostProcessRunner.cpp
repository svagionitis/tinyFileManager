/// @file TestPostProcessRunner.cpp
/// @brief Unit, edge-case, zero-heap, security, and MC/DC tests for PostProcessRunner.

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "CancelToken.h"
#include "FileTypes.h"
#include "IMediaDecoder.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MockFileSystem.h"
#include "PostProcessRunner.h"
#include "ProcessPipe.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::media::DecodeError;
using tfm::media::ExternalId;
using tfm::media::ExternalProvider;
using tfm::media::IProcessRunner;
using tfm::media::MediaFile;
using tfm::media::Movie;
using tfm::media::PostProcessAction;
using tfm::media::PostProcessContext;
using tfm::media::PostProcessMode;
using tfm::media::PostProcessResult;
using tfm::media::PostProcessRunner;
using tfm::media::PostProcessScope;
using tfm::media::PostProcessStore;
using tfm::media::PostProcessTrigger;
using tfm::media::ProcessPipeOpts;

class FakeProcessRunner final : public IProcessRunner {
public:
    DecodeError nextStatus{DecodeError::Ok};
    std::string nextOutput{"ok\n"};
    std::vector<std::vector<std::string>> callLog{};
    ProcessPipeOpts lastOpts{};

    DecodeError run(const std::vector<std::string>& argv,
                    const ProcessPipeOpts& opts,
                    const tfm::file::CancelToken&,
                    std::vector<std::uint8_t>& outBytes) override {
        callLog.push_back(argv);
        lastOpts = opts;
        outBytes.clear();
        for (const char ch : nextOutput) {
            outBytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
        }
        return nextStatus;
    }
};

TEST(PostProcessRunnerTest, SlugParsersAndMatchesActionAreZeroHeapNoexcept) {
    PostProcessAction act{};
    act.enabled = true;
    act.trigger = PostProcessTrigger::AfterNfoWrite;
    act.scope = PostProcessScope::Movies;

    static_assert(noexcept(PostProcessRunner::matchesAction(
                      act, PostProcessTrigger::AfterNfoWrite, PostProcessScope::Movies)),
                  "matchesAction must be noexcept");

    tfm::test::ZeroHeapGuard guard{};
    PostProcessMode m{PostProcessMode::DirectCommand};
    EXPECT_TRUE(PostProcessRunner::parseMode("sh", m));
    EXPECT_EQ(m, PostProcessMode::InlinePosixShell);
    EXPECT_TRUE(PostProcessRunner::parseMode("pwsh", m));
    EXPECT_EQ(m, PostProcessMode::InlinePowerShell);
    EXPECT_FALSE(PostProcessRunner::parseMode("bogus", m));

    PostProcessTrigger t{PostProcessTrigger::Manual};
    EXPECT_TRUE(PostProcessRunner::parseTrigger("after-nfo", t));
    EXPECT_EQ(t, PostProcessTrigger::AfterNfoWrite);
    EXPECT_FALSE(PostProcessRunner::parseTrigger("bogus", t));

    PostProcessScope s{PostProcessScope::All};
    EXPECT_TRUE(PostProcessRunner::parseScope("movies", s));
    EXPECT_EQ(s, PostProcessScope::Movies);
    EXPECT_FALSE(PostProcessRunner::parseScope("bogus", s));

    // MC/DC on matchesAction(enabled, trigger, scope).
    EXPECT_TRUE(PostProcessRunner::matchesAction(
        act, PostProcessTrigger::AfterNfoWrite, PostProcessScope::Movies));
    EXPECT_FALSE(PostProcessRunner::matchesAction(
        act, PostProcessTrigger::AfterScrape, PostProcessScope::Movies));
    EXPECT_FALSE(PostProcessRunner::matchesAction(
        act, PostProcessTrigger::AfterNfoWrite, PostProcessScope::Music));
    act.scope = PostProcessScope::All;
    EXPECT_TRUE(PostProcessRunner::matchesAction(
        act, PostProcessTrigger::AfterNfoWrite, PostProcessScope::Music));
    act.enabled = false;
    EXPECT_FALSE(PostProcessRunner::matchesAction(
        act, PostProcessTrigger::AfterNfoWrite, PostProcessScope::Music));
    EXPECT_EQ(guard.allocCount(), 0U);
}

TEST(PostProcessRunnerTest, TemplateRenderingSecurityAndModes) {
    Movie dvd{};
    dvd.title = "Movie $(rm -rf /)";  // Untrusted metacharacters must stay literal argv element!
    dvd.year = tfm::media::ReleaseYear::create(2021U);
    dvd.externalIds.push_back(ExternalId{"tt1160419", ExternalProvider::Imdb, true});
    MediaFile mf{};
    mf.relativePath = "Alien (1979)/VIDEO_TS/VTS_01_1.VOB";
    mf.kind = tfm::file::MediaFileKind::Video;
    dvd.files.push_back(mf);

    const PostProcessContext ctx{PostProcessContext::fromMovie("/lib", dvd)};
    EXPECT_EQ(ctx.dir, "/lib/Alien (1979)");
    EXPECT_EQ(ctx.imdb, "tt1160419");

    // 1. DirectCommand mode: zero shell invocation, literal argv.
    PostProcessAction direct{};
    direct.name = "Notify";
    direct.mode = PostProcessMode::DirectCommand;
    direct.command = "/usr/bin/notify";
    direct.args = {"--title", "${title}", "--dir", "${dir}", "--imdb", "${imdb}"};

    std::vector<std::string> argv{};
    std::string err{};
    ASSERT_TRUE(PostProcessRunner::buildArgv(direct, ctx, argv, err));
    ASSERT_EQ(argv.size(), 7U);
    EXPECT_EQ(argv[0U], "/usr/bin/notify");
    EXPECT_EQ(argv[2U], "Movie $(rm -rf /)");
    EXPECT_EQ(argv[4U], "/lib/Alien (1979)");
    EXPECT_EQ(argv[6U], "tt1160419");

    // 2. InlinePosixShell passes args after `--` as positional $1, $2 (never interpolated into script).
    PostProcessAction shAct{direct};
    shAct.mode = PostProcessMode::InlinePosixShell;
    shAct.command = "echo \"$1\"";
    shAct.args = {"${title}"};
    ASSERT_TRUE(PostProcessRunner::buildArgv(shAct, ctx, argv, err));
    ASSERT_EQ(argv.size(), 5U);
    EXPECT_EQ(argv[0U], "/bin/sh");
    EXPECT_EQ(argv[1U], "-c");
    EXPECT_EQ(argv[2U], "echo \"$1\"");
    EXPECT_EQ(argv[3U], "--");
    EXPECT_EQ(argv[4U], "Movie $(rm -rf /)");

    // 3. InlinePowerShell uses -NoProfile -NonInteractive -Command.
    PostProcessAction psAct{direct};
    psAct.mode = PostProcessMode::InlinePowerShell;
    psAct.command = "Write-Output $args[0]";
    psAct.args = {"${imdb}"};
    ASSERT_TRUE(PostProcessRunner::buildArgv(psAct, ctx, argv, err));
    ASSERT_EQ(argv.size(), 6U);
    EXPECT_EQ(argv[1U], "-NoProfile");
    EXPECT_EQ(argv[2U], "-NonInteractive");
    EXPECT_EQ(argv[3U], "-Command");
    EXPECT_EQ(argv[5U], "tt1160419");

    // 4. Rejects unknown token, unterminated token, NUL byte, and > 4096 byte arg.
    std::string outArg{};
    EXPECT_FALSE(PostProcessRunner::renderArg("${unknown}", ctx, outArg, err));
    EXPECT_FALSE(PostProcessRunner::renderArg("${title", ctx, outArg, err));
    const std::string withNul{"abc\0def", 7U};
    EXPECT_FALSE(PostProcessRunner::renderArg(withNul, ctx, outArg, err));
    const std::string huge(PostProcessRunner::kMaxRenderedArgBytes + 10U, 'x');
    EXPECT_FALSE(PostProcessRunner::renderArg(huge, ctx, outArg, err));
}

TEST(PostProcessRunnerTest, ExecuteDryRunTimeoutCancelAndStoreRoundTrip) {
    FakeProcessRunner runner{};
    PostProcessAction act{};
    act.name = "Tag";
    act.mode = PostProcessMode::DirectCommand;
    act.trigger = PostProcessTrigger::AfterNfoWrite;
    act.scope = PostProcessScope::Movies;
    act.command = "tool";
    act.args = {"${title}"};
    act.timeoutMs = 50U;  // Below min -> clamped to 1000 ms.

    PostProcessContext ctx{};
    ctx.title = "Dune";
    tfm::file::CancelToken cancel{};

    // Dry-run builds argv without invoking runner.
    const PostProcessResult dryRes{PostProcessRunner::execute(runner, act, ctx, cancel, true)};
    EXPECT_EQ(dryRes.status, DecodeError::Ok);
    EXPECT_TRUE(dryRes.dryRun);
    EXPECT_TRUE(runner.callLog.empty());
    ASSERT_EQ(dryRes.argv.size(), 2U);

    // Real run invokes runner with clamped timeout and captures output.
    const PostProcessResult realRes{PostProcessRunner::execute(runner, act, ctx, cancel, false)};
    EXPECT_EQ(realRes.status, DecodeError::Ok);
    EXPECT_EQ(realRes.output, "ok\n");
    EXPECT_EQ(runner.lastOpts.timeoutMs, PostProcessAction::kMinTimeoutMs);
    EXPECT_EQ(runner.callLog.size(), 1U);

    // Pre-canceled token aborts cleanly.
    tfm::file::CancelSource cancelSrc{};
    cancelSrc.cancel();
    const PostProcessResult cancRes{
        PostProcessRunner::execute(runner, act, ctx, cancelSrc.token(), false)};
    EXPECT_EQ(cancRes.status, DecodeError::Canceled);

    // PostProcessStore JSON round-trip & corrupt/oversized rejection.
    tfm::test::MockFileSystem fs{};
    const std::string path{"/cfg/post_process.json"};
    PostProcessStore store{};
    EXPECT_TRUE(store.upsertAction(act));
    EXPECT_EQ(PostProcessStore::save(fs, path, store), tfm::file::FileError::Ok);

    PostProcessStore loaded{};
    EXPECT_EQ(PostProcessStore::load(fs, path, loaded), tfm::file::FileError::Ok);
    ASSERT_NE(loaded.findAction("tag"), nullptr);
    EXPECT_EQ(loaded.findAction("tag")->command, "tool");
    EXPECT_EQ(loaded.findAction("tag")->trigger, PostProcessTrigger::AfterNfoWrite);
    EXPECT_TRUE(loaded.removeAction("TAG"));
    EXPECT_EQ(loaded.findAction("tag"), nullptr);

    PostProcessStore bad{};
    EXPECT_FALSE(PostProcessStore::fromJson("{bad", bad));
    const std::string huge(PostProcessStore::kMaxConfigBytes + 16U, ' ');
    EXPECT_FALSE(PostProcessStore::fromJson(huge, bad));
}

} // namespace
