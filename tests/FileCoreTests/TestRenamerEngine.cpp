/// @file TestRenamerEngine.cpp
/// @brief Unit tests for RenamerEngine templates, sanitization, collisions, and rollback.

#include <cstddef>
#include <cstdint>

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "FileTypes.h"
#include "FileValueObjects.h"
#include "MockFileSystem.h"
#include "RenamerEngine.h"
#include "RenamerPresets.h"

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

TEST(RenamerEngineTests, PrunesEmptySourceDirsPreservesRootAndNonEmptyAndSkipsOnRollback) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/lib/Old/Sub"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/lib/KeepDir"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/other/empty"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/Old/Sub/movie.mkv", {1U, 2U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/KeepDir/movie.mkv", {3U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/KeepDir/notes.txt", {4U}), tfm::file::FileError::Ok);

    // 1. Nested empty dirs Sub/ and Old/ pruned while /lib root is preserved.
    tfm::file::RenamePlan plan{};
    plan.items.push_back(tfm::file::RenameItem{"/lib/Old/Sub/movie.mkv", "/lib/New/movie.mkv"});
    tfm::file::RenameApplyOptions opts{};
    opts.cleanupEmptyDirs = true;
    opts.rootDir = "/lib";
    const tfm::file::RenameResult res{tfm::file::RenamerEngine::applyPlanWithOpts(plan, fs, opts)};
    EXPECT_EQ(res.error, tfm::file::RenameError::Ok);
    EXPECT_EQ(res.appliedCount, 1U);
    EXPECT_EQ(res.removedDirs, 2U);
    EXPECT_TRUE(fs.exists("/lib"));
    EXPECT_TRUE(fs.exists("/lib/New/movie.mkv"));
    EXPECT_FALSE(fs.exists("/lib/Old/Sub"));
    EXPECT_FALSE(fs.exists("/lib/Old"));

    // 2. Non-empty sibling preserves parent directory.
    tfm::file::RenamePlan keepPlan{};
    keepPlan.items.push_back(tfm::file::RenameItem{"/lib/KeepDir/movie.mkv", "/lib/Moved/movie.mkv"});
    const tfm::file::RenameResult keepRes{
        tfm::file::RenamerEngine::applyPlanWithOpts(keepPlan, fs, opts)};
    EXPECT_EQ(keepRes.error, tfm::file::RenameError::Ok);
    EXPECT_EQ(keepRes.removedDirs, 0U);
    EXPECT_TRUE(fs.exists("/lib/KeepDir"));

    // 3. Boundary escape guard never deletes directories outside rootDir.
    EXPECT_EQ(tfm::file::RenamerEngine::pruneEmptyDirs(fs, "/lib", {"/other/empty", "/lib"}), 0U);
    EXPECT_TRUE(fs.exists("/other/empty"));

    // 4. Failed rename rollback never prunes source directories.
    ASSERT_EQ(fs.createDirs("/lib/FailSrc"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/FailSrc/a.mkv", {5U}), tfm::file::FileError::Ok);
    tfm::file::RenamePlan failPlan{};
    failPlan.items.push_back(tfm::file::RenameItem{"/lib/FailSrc/a.mkv", "/lib/FailDst/a.mkv"});
    failPlan.items.push_back(tfm::file::RenameItem{"/lib/FailSrc/missing.mkv", "/lib/FailDst/b.mkv"});
    const tfm::file::RenameResult failRes{
        tfm::file::RenamerEngine::applyPlanWithOpts(failPlan, fs, opts)};
    EXPECT_NE(failRes.error, tfm::file::RenameError::Ok);
    EXPECT_EQ(failRes.removedDirs, 0U);
    EXPECT_TRUE(fs.exists("/lib/FailSrc/a.mkv"));
}

TEST(RenamerEngineTests, RenamerPresetsRoundTripBuiltInsCapsAndCorruptRejection) {
    const auto builtins{tfm::file::RenamerPresets::builtInPresets()};
    ASSERT_GE(builtins.size(), 4U);
    ASSERT_NE(tfm::file::RenamerPresets::findPreset(builtins, "kodi movie"), nullptr);

    tfm::test::MockFileSystem fs{};
    const std::string path{tfm::file::RenamerPresets::defaultPath("/cfg_ren")};
    std::vector<tfm::file::RenamerPreset> user{};
    EXPECT_EQ(tfm::file::RenamerPresets::load(fs, path, user), tfm::file::FileError::Ok);
    EXPECT_TRUE(user.empty());

    // Empty name / empty template rejected.
    EXPECT_FALSE(tfm::file::RenamerPresets::upsertPreset(
        user, tfm::file::RenamerPreset{"   ", "", "${title}", false, false}));
    EXPECT_FALSE(tfm::file::RenamerPresets::upsertPreset(
        user, tfm::file::RenamerPreset{"Bad", "", "", false, false}));

    // Upsert, update, save, load, and remove round-trip.
    ASSERT_TRUE(tfm::file::RenamerPresets::upsertPreset(
        user, tfm::file::RenamerPreset{"Custom", "${title}", "${title} [${codec}]", true, false}));
    ASSERT_TRUE(tfm::file::RenamerPresets::upsertPreset(
        user, tfm::file::RenamerPreset{"custom", "${title} (${year})", "${title} [${hdr}]", false, false}));
    EXPECT_EQ(user.size(), 1U);
    ASSERT_EQ(tfm::file::RenamerPresets::save(fs, path, user), tfm::file::FileError::Ok);

    std::vector<tfm::file::RenamerPreset> loaded{};
    ASSERT_EQ(tfm::file::RenamerPresets::load(fs, path, loaded), tfm::file::FileError::Ok);
    ASSERT_EQ(loaded.size(), 1U);
    EXPECT_EQ(loaded[0U].dirTemplate, "${title} (${year})");
    EXPECT_EQ(loaded[0U].fileTemplate, "${title} [${hdr}]");
    EXPECT_FALSE(loaded[0U].cleanupEmptyDirs);
    EXPECT_TRUE(tfm::file::RenamerPresets::removePreset(loaded, "CUSTOM"));
    EXPECT_TRUE(loaded.empty());

    // Cap enforcement (> kMaxPresets) and corrupt-file rejection.
    user.clear();
    for (std::size_t i{0U}; i < tfm::file::RenamerPresets::kMaxPresets; ++i) {
        ASSERT_TRUE(tfm::file::RenamerPresets::upsertPreset(
            user, tfm::file::RenamerPreset{"P" + std::to_string(i), "", "${title}", false, false}));
    }
    EXPECT_FALSE(tfm::file::RenamerPresets::upsertPreset(
        user, tfm::file::RenamerPreset{"Overflow", "", "${title}", false, false}));

    const std::string badPath{"/cfg_ren/bad_presets.json"};
    ASSERT_EQ(fs.writeAtomic(badPath, {static_cast<std::uint8_t>('B'), static_cast<std::uint8_t>('A')}),
              tfm::file::FileError::Ok);
    EXPECT_EQ(tfm::file::RenamerPresets::load(fs, badPath, loaded), tfm::file::FileError::IoError);
    EXPECT_TRUE(loaded.empty());
}

TEST(RenamerEngineTests, SupportsConfigAlignedTvAndMusicTokens) {
    tfm::file::RenameMetadata tvMeta{};
    tvMeta.title = "Fallback Title";
    tvMeta.showTitle = "Andor";
    tvMeta.episodeTitle = "Rix Road";
    tvMeta.year = 2022U;
    tvMeta.season = 1U;
    tvMeta.episode = 12U;

    std::string out{};
    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  "${showTitle} - S${season02}E${episode02} - ${episodeTitle}", tvMeta, "mkv", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out, "Andor - S01E12 - Rix Road");

    // Empty showTitle falls back to title.
    tvMeta.showTitle.clear();
    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate("${showTitle} (${year})", tvMeta, "mkv", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out, "Fallback Title (2022)");

    // Legacy season:02 / episode:02 remain equivalent to season02 / episode02.
    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  "S${season:02}E${episode:02}", tvMeta, "mkv", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out, "S01E12");

    // Music tokens and zero-padding boundaries (0, 7, 12, 105).
    tfm::file::RenameMetadata musicMeta{};
    musicMeta.title = "Time";
    musicMeta.artist = "Pink Floyd";
    musicMeta.album = "The Dark Side of the Moon";
    musicMeta.year = 1973U;
    musicMeta.track = 0U;
    musicMeta.disc = 0U;

    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate("${disc:02}-${track02}", musicMeta, "flac", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out, "00-00");

    musicMeta.track = 7U;
    musicMeta.disc = 2U;
    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  "${artist}/${album} (${year})/${disc:02}-${track02} - ${title}",
                  musicMeta, "flac", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out, "Pink Floyd/The Dark Side of the Moon (1973)/02-07 - Time");

    musicMeta.track = 12U;
    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate("${track}/${track:02}/${disc}",
                                                       musicMeta, "flac", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out, "12/12/2");

    musicMeta.track = 105U;
    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate("${track02}", musicMeta, "flac", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out, "105");

    // Empty optional episodeTitle/artist/album render empty without failing.
    tfm::file::RenameMetadata emptyMeta{};
    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  "A${episodeTitle}B${artist}C${album}D", emptyMeta, "mkv", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out, "ABCD");

    // Unknown and near-miss tokens still return InvalidTemplate.
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate("${bogus}", musicMeta, "flac", out),
              tfm::file::RenameError::InvalidTemplate);
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate("${disc02}", musicMeta, "flac", out),
              tfm::file::RenameError::InvalidTemplate);
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate("${showtitle}", tvMeta, "mkv", out),
              tfm::file::RenameError::InvalidTemplate);
}

TEST(RenamerEngineTests, EvaluatesJmteConditionalsNestingNegationAndRejectsMalformed) {
    tfm::file::RenameMetadata meta{};
    meta.title = "Dune";
    meta.year = 2021U;
    meta.hdr = "HDR10";
    meta.rating = "0.0";

    std::string out{};
    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  "${title}${if year} (${year})${end}${if hdr} [${hdr}]${else} [SDR]${end}",
                  meta, "mkv", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out, "Dune (2021) [HDR10]");

    meta.hdr.clear();
    meta.year = 0U;
    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  "${title}${if year} (${year})${end}${if !hdr} [SDR]${end}${if rating} R${rating}${end}",
                  meta, "mkv", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out, "Dune [SDR]");

    // Rating "8.7" is truthy; else branch picks fallback.
    meta.rating = "8.7";
    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  "${if rating}${title} (${rating})${else}${title}${end}", meta, "mkv", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out, "Dune (8.7)");

    // Nested conditionals at exactly kMaxIfDepth (8) succeed.
    meta.hdr = "DV";
    std::string nestedOk{};
    for (std::size_t i{0U}; i < tfm::file::RenamerEngine::kMaxIfDepth; ++i) {
        nestedOk.append("${if hdr}");
    }
    nestedOk.append("${title}");
    for (std::size_t i{0U}; i < tfm::file::RenamerEngine::kMaxIfDepth; ++i) {
        nestedOk.append("${end}");
    }
    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate(nestedOk, meta, "mkv", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out, "Dune");

    // Depth kMaxIfDepth + 1 (9) must be rejected.
    const std::string nestedTooDeep{"${if hdr}" + nestedOk + "${end}"};
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate(nestedTooDeep, meta, "mkv", out),
              tfm::file::RenameError::InvalidTemplate);

    // Malformed conditionals: unclosed, orphan else/end, duplicate else, empty token, unknown token.
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate("${if hdr}HDR", meta, "mkv", out),
              tfm::file::RenameError::InvalidTemplate);
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate("${else}${title}", meta, "mkv", out),
              tfm::file::RenameError::InvalidTemplate);
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate("${title}${end}", meta, "mkv", out),
              tfm::file::RenameError::InvalidTemplate);
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  "${if hdr}a${else}b${else}c${end}", meta, "mkv", out),
              tfm::file::RenameError::InvalidTemplate);
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate("${if !}x${end}", meta, "mkv", out),
              tfm::file::RenameError::InvalidTemplate);
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate("${if nope}x${end}", meta, "mkv", out),
              tfm::file::RenameError::InvalidTemplate);

    // Template whose only branch evaluates false yields empty -> InvalidTemplate.
    meta.hdr.clear();
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate("${if hdr}${title}${end}", meta, "mkv", out),
              tfm::file::RenameError::InvalidTemplate);
}

TEST(RenamerEngineTests, AppliesJmteRenderersChainingRichTokensAndBounds) {
    tfm::file::RenameMetadata meta{};
    meta.title = "The Am\xC3\xA9lie Story";
    meta.originalTitle = "Le Fabuleux Destin";
    meta.movieSet = "Favorites";
    meta.edition = "Director's Cut";
    meta.mediaSource = "BluRay";
    meta.imdb = "tt0211915";
    meta.tmdb = "194";
    meta.certification = "R";
    meta.rating = "8.3";
    meta.season = 3U;
    meta.episode = 7U;

    std::string out{};
    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  "${title;stripArticle;ascii;lower;underscore}", meta, "mkv", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out, "amelie_story");

    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  "${title;ascii;sortable}", meta, "mkv", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out, "Amelie Story, The");

    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  "${title;ascii;upper;dot}", meta, "mkv", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out, "THE.AMELIE.STORY");

    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  "${title;ascii;dash}", meta, "mkv", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out, "The-Amelie-Story");

    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  "${title;ascii;lower;title}", meta, "mkv", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out, "The Amelie Story");

    // Additional UTF-8 Latin folding: Uber, Strasse, AEon.
    meta.title = "\xC3\x9C" "ber Stra\xC3\x9F" "e \xC3\x86" "on";
    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate("${title;ascii}", meta, "mkv", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out, "Uber Strasse AEon");

    // first renderer: alpha -> uppercase, digit -> '#', empty -> empty.
    meta.title = "Blade Runner";
    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate("${title;first}", meta, "mkv", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out, "B");
    meta.title = "2001";
    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate("${title;first}", meta, "mkv", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out, "#");

    // stripArticle/sortable must NOT alter "Theme" or standalone "The".
    meta.title = "Theme";
    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate("${title;stripArticle}", meta, "mkv", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out, "Theme");
    meta.title = "The";
    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate("${title;sortable}", meta, "mkv", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out, "The");

    // trim, replace(a,b), 02/03 padding, and rich tokens including sortTitle fallback.
    meta.title = "  A:  B  ";
    ASSERT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  "${title;trim;replace(:, -)} S${season;02}E${episode;03} "
                  "${sortTitle;trim} ${movieSet} ${edition} ${mediaSource} "
                  "${imdb} ${tmdb} ${certification} ${rating} ${originalTitle}",
                  meta, "mkv", out),
              tfm::file::RenameError::Ok);
    EXPECT_EQ(out,
              "A - B S03E007 A: B Favorites Director's Cut BluRay "
              "tt0211915 194 R 8.3 Le Fabuleux Destin");

    // Malformed renderer chains rejected cleanly.
    meta.title = "Dune";
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate("${title;bogus}", meta, "mkv", out),
              tfm::file::RenameError::InvalidTemplate);
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate("${title;replace(,x)}", meta, "mkv", out),
              tfm::file::RenameError::InvalidTemplate);
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate("${title;replace(a,b}", meta, "mkv", out),
              tfm::file::RenameError::InvalidTemplate);
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  "${title;lower;upper;lower;upper;lower;upper;lower;upper;lower}",
                  meta, "mkv", out),
              tfm::file::RenameError::InvalidTemplate);

    // Output expansion exceeding kMaxOutputLen (1024) returns InvalidTemplate.
    meta.title = std::string(100U, 'a');
    EXPECT_EQ(tfm::file::RenamerEngine::renderTemplate(
                  "${title;replace(a,bbbbbbbbbbbb)}", meta, "mkv", out),
              tfm::file::RenameError::InvalidTemplate);
}

} // namespace
