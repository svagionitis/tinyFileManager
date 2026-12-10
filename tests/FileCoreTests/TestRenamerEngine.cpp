/// @file TestRenamerEngine.cpp
/// @brief Unit tests for RenamerEngine templates, sanitization, collisions, and rollback.

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "FileTypes.h"
#include "FileValueObjects.h"
#include "MockFileSystem.h"
#include "RenamerEngine.h"

namespace {

TEST(RenamerEngineTests, SanitizesIllegalCharsAndWindowsReservedNames) {
    EXPECT_EQ(tfm::file::RenamerEngine::sanitizeSegment("Alien: Covenant?"), "Alien_ Covenant_");
    EXPECT_EQ(tfm::file::RenamerEngine::sanitizeSegment("  trailing...  "), "trailing");
    EXPECT_EQ(tfm::file::RenamerEngine::sanitizeSegment("CON"), "CON_");
    EXPECT_EQ(tfm::file::RenamerEngine::sanitizeSegment("nul.txt"), "nul.txt_");
}

TEST(RenamerEngineTests, RejectsMalformedTemplates) {
    tfm::file::RenameMetadata meta{};
    meta.title = "The Matrix";
    meta.year = 1999U;

    std::string out{};
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate("${title} (${year", meta, "mkv", out),
              tfm::file::RenameError::InvalidTemplate);
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate("${title} ${", meta, "mkv", out),
              tfm::file::RenameError::InvalidTemplate);
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate("${unknown}", meta, "mkv", out),
              tfm::file::RenameError::InvalidTemplate);
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate("", meta, "mkv", out),
              tfm::file::RenameError::InvalidTemplate);
}

TEST(RenamerEngineTests, DryRunAndApplyCouplesSidecarsAndRollsBackOnError) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/lib/raw"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/raw/matrix.mkv", {1U, 2U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/raw/matrix.en.srt", {3U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/raw/movie.nfo", {4U}), tfm::file::FileError::Ok);

    auto primary{tfm::file::RelativePath::create("raw/matrix.mkv")};
    auto sub{tfm::file::RelativePath::create("raw/matrix.en.srt")};
    auto nfo{tfm::file::RelativePath::create("raw/movie.nfo")};
    ASSERT_TRUE(primary.has_value() && sub.has_value() && nfo.has_value());

    tfm::file::RenameRequest req{
        "/lib",
        "${title} (${year})",
        "${title} (${year}) [${resolution}]",
        *primary,
        {*sub, *nfo},
        {"The Matrix", "1080p", "x265", 1999U, 0U, 0U}
    };

    const tfm::file::RenamePlan plan{tfm::file::RenamerEngine::buildPlan(req, fs)};
    ASSERT_EQ(plan.error, tfm::file::RenameError::Ok);
    ASSERT_EQ(plan.items.size(), 3U);

    // Dry-run must perform zero filesystem mutations.
    EXPECT_TRUE(fs.exists("/lib/raw/matrix.mkv"));
    EXPECT_FALSE(fs.exists("/lib/The Matrix (1999)/The Matrix (1999) [1080p].mkv"));

    // Apply cleanly.
    const tfm::file::RenameResult res{tfm::file::RenamerEngine::applyPlan(plan, fs)};
    EXPECT_EQ(res.error, tfm::file::RenameError::Ok);
    EXPECT_EQ(res.appliedCount, 3U);
    EXPECT_TRUE(fs.exists("/lib/The Matrix (1999)/The Matrix (1999) [1080p].mkv"));
    EXPECT_TRUE(fs.exists("/lib/The Matrix (1999)/The Matrix (1999) [1080p].en.srt"));
    EXPECT_TRUE(fs.exists("/lib/The Matrix (1999)/movie.nfo"));
}

TEST(RenamerEngineTests, DetectsCaseInsensitiveCollisionAndRollsBackMidBatch) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/lib/src"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/src/a.mkv", {1U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/src/a.srt", {2U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/src/Existing.mkv", {9U}), tfm::file::FileError::Ok);

    auto primary{tfm::file::RelativePath::create("src/a.mkv")};
    ASSERT_TRUE(primary.has_value());

    // Destination already exists on disk -> Collision.
    tfm::file::RenameRequest collideReq{
        "/lib", "", "Existing", *primary, {}, {"Existing", "", "", 0U, 0U, 0U}};
    const tfm::file::RenamePlan collidePlan{tfm::file::RenamerEngine::buildPlan(collideReq, fs)};
    EXPECT_EQ(collidePlan.error, tfm::file::RenameError::Collision);

    // Inject I/O error on second item to verify rollback of first item.
    tfm::file::RenamePlan rollbackPlan{};
    rollbackPlan.items.push_back({"/lib/src/a.mkv", "/lib/src/b.mkv"});
    rollbackPlan.items.push_back({"/lib/src/missing.srt", "/lib/src/b.srt"});

    const tfm::file::RenameResult rollbackRes{tfm::file::RenamerEngine::applyPlan(rollbackPlan, fs)};
    EXPECT_EQ(rollbackRes.error, tfm::file::RenameError::IoError);
    EXPECT_TRUE(rollbackRes.rolledBack);
    EXPECT_TRUE(fs.exists("/lib/src/a.mkv"));
    EXPECT_FALSE(fs.exists("/lib/src/b.mkv"));
}

TEST(RenamerEngineTests, HandlesCaseOnlyRenameTemplateLimitsAndCreateDirFault) {
    tfm::file::RenameMetadata meta{};
    meta.title = "Matrix";

    // Exceed kMaxTemplateLen (512) and kMaxTokenCount (64).
    std::string out{};
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate(std::string(513U, 'a'), meta, "mkv", out),
              tfm::file::RenameError::InvalidTemplate);
    std::string tooManyTokens{};
    for (int i{0}; i < 65; ++i) {
        tooManyTokens.append("${ext}");
    }
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate(tooManyTokens, meta, "mkv", out),
              tfm::file::RenameError::InvalidTemplate);

    // Case-only rename must succeed via intermediate temp path.
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/lib"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/matrix.mkv", {1U, 2U}), tfm::file::FileError::Ok);
    auto prim{tfm::file::RelativePath::create("matrix.mkv")};
    ASSERT_TRUE(prim.has_value());

    tfm::file::RenameRequest caseReq{"/lib", "", "${title}", *prim, {}, meta};
    const tfm::file::RenamePlan casePlan{tfm::file::RenamerEngine::buildPlan(caseReq, fs)};
    ASSERT_EQ(casePlan.error, tfm::file::RenameError::Ok);
    const tfm::file::RenameResult caseRes{tfm::file::RenamerEngine::applyPlan(casePlan, fs)};
    EXPECT_EQ(caseRes.error, tfm::file::RenameError::Ok);
    EXPECT_TRUE(fs.exists("/lib/Matrix.mkv"));
    EXPECT_FALSE(fs.exists("/lib/matrix.mkv"));

    // Fault-injected createDirs failure must abort cleanly without partial moves.
    fs.setNextError(tfm::file::FileError::PermissionDenied);
    tfm::file::RenamePlan dirFailPlan{};
    dirFailPlan.items.push_back({"/lib/Matrix.mkv", "/lib/newdir/Matrix.mkv"});
    const tfm::file::RenameResult dirFailRes{tfm::file::RenamerEngine::applyPlan(dirFailPlan, fs)};
    EXPECT_EQ(dirFailRes.error, tfm::file::RenameError::IoError);
    EXPECT_TRUE(fs.exists("/lib/Matrix.mkv"));

    // Extended stream tokens: hdr, bitdepth, audiocodec, audiochannels, audiolangs, sublangs.
    tfm::file::RenameMetadata extMeta{};
    extMeta.title = "Dune";
    extMeta.year = 2021U;
    extMeta.resolution = "4K";
    extMeta.codec = "HEVC";
    extMeta.hdr = "HDR10";
    extMeta.bitDepth = "10bit";
    extMeta.audioCodec = "TrueHD";
    extMeta.audioChannels = "7.1";
    extMeta.audioLangs = "en-el";
    extMeta.subLangs = "en-el";

    std::string rendered{};
    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  "${title} (${year}) [${resolution} ${hdr} ${bitdepth} ${codec} "
                  "${audiocodec} ${audiochannels} ${audiolangs} sub-${sublangs}]",
                  extMeta, "mkv", rendered),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(rendered, "Dune (2021) [4K HDR10 10bit HEVC TrueHD 7.1 en-el sub-en-el]");
}

} // namespace
