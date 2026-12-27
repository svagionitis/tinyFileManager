/// @file TestCliParser.cpp
/// @brief MC/DC argument parsing and validation tests for tfm-cli.
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "CliOutput.h"
#include "CliParser.h"
#include "CliTypes.h"
#include "SyncTypes.h"

namespace {

using tfm::cli::CliCommandKind;
using tfm::cli::CliExitCode;
using tfm::cli::CliParseResult;
using tfm::cli::CliParser;
using tfm::cli::LibraryKind;
using tfm::cli::NfoAction;
using tfm::cli::NfoTargetKind;
using tfm::sync::ConflictPolicy;
using tfm::sync::SyncChannelKind;
using tfm::sync::SyncVariant;

TEST(TestCliParser, ParsesHelpVersionAndInit) {
    const CliParseResult empty{CliParser::parse({})};
    EXPECT_EQ(empty.code, CliExitCode::Ok);
    EXPECT_EQ(empty.request.command, CliCommandKind::Help);

    const CliParseResult ver{CliParser::parse({"--version"})};
    EXPECT_EQ(ver.code, CliExitCode::Ok);
    EXPECT_EQ(ver.request.command, CliCommandKind::Version);

    const CliParseResult init{CliParser::parse({"init", "/media/music", "--type", "music", "--json"})};
    EXPECT_EQ(init.code, CliExitCode::Ok);
    EXPECT_EQ(init.request.command, CliCommandKind::Init);
    EXPECT_EQ(init.request.libraryKind, LibraryKind::Music);
    EXPECT_EQ(init.request.targetDir, "/media/music");
    EXPECT_TRUE(init.request.jsonOutput);

    // TinyFM multi-line banner: plain (0 ANSI), 16-color ANSI, and 24-bit TrueColor.
    const std::string plain{tfm::cli::CliOutput::formatHeader(false, false)};
    EXPECT_EQ(plain.find('\x1B'), std::string::npos);
    EXPECT_NE(plain.find("tinyFileManager CLI 0.1.0"), std::string::npos);
    EXPECT_NE(plain.find("/____/"), std::string::npos);

    const std::string ansi16{tfm::cli::CliOutput::formatHeader(true, false)};
    EXPECT_NE(ansi16.find("\x1B[96m"), std::string::npos);
    EXPECT_NE(ansi16.find("\x1B[1;33m"), std::string::npos);

    const std::string rgb{tfm::cli::CliOutput::formatHeader(true, true)};
    EXPECT_NE(rgb.find("\x1B[38;2;56;189;248m"), std::string::npos);
    EXPECT_NE(rgb.find("\x1B[1;38;2;245;158;11m"), std::string::npos);

    // Status prefixes: plain and colorized.
    EXPECT_EQ(tfm::cli::CliOutput::formatStatus(tfm::cli::CliStatusKind::Ok, "done", false),
              "[OK] done");
    EXPECT_EQ(tfm::cli::CliOutput::formatStatus(tfm::cli::CliStatusKind::DryRun, "sim", false),
              "[DRY] sim");
    EXPECT_EQ(tfm::cli::CliOutput::formatStatus(tfm::cli::CliStatusKind::Warn, "skip", false),
              "[WARN] skip");
    EXPECT_EQ(tfm::cli::CliOutput::formatStatus(tfm::cli::CliStatusKind::Error, "fail", false),
              "[ERR] fail");
    EXPECT_NE(tfm::cli::CliOutput::formatStatus(tfm::cli::CliStatusKind::Ok, "done", true)
                  .find("\x1B[36m[OK]\x1B[0m done"),
              std::string::npos);
}

TEST(TestCliParser, ParsesSyncTransportsVariantsAndConflicts) {
    const CliParseResult r{CliParser::parse({
        "sync", "once",
        "--local", "/libA",
        "--target", "/libB",
        "--transport", "tcp",
        "--variant", "mirror",
        "--conflict", "keepboth",
        "--json"})};
    EXPECT_EQ(r.code, CliExitCode::Ok);
    EXPECT_EQ(r.request.command, CliCommandKind::Sync);
    EXPECT_EQ(r.request.transport, SyncChannelKind::DirectTcp);
    EXPECT_EQ(r.request.syncVariant, SyncVariant::Mirror);
    EXPECT_EQ(r.request.conflictPolicy, ConflictPolicy::KeepBoth);
    EXPECT_TRUE(r.request.jsonOutput);
}

TEST(TestCliParser, ParsesNfoAndRejectsInvalidFlagsOrMissingValues) {
    const CliParseResult nfo{CliParser::parse({"nfo", "validate", "/a/album.nfo", "--kind", "album"})};
    EXPECT_EQ(nfo.code, CliExitCode::Ok);
    EXPECT_EQ(nfo.request.nfoAction, NfoAction::Validate);
    EXPECT_EQ(nfo.request.nfoKind, NfoTargetKind::Album);

    EXPECT_EQ(CliParser::parse({"unknown"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"scan", "/dir", "--bogus"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"init", "/dir", "--type"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"init", "/dir", "--type", "invalid"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"rename", "/dir"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"sync", "once", "--local", "/a"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"scrape", "--title", "Dune", "--year", "99999"}).code,
              CliExitCode::UsageError);
}

TEST(TestCliParser, ParsesDupFilesAndMediaFlagsAndRejectsInvalidValues) {
    const CliParseResult f{CliParser::parse(
        {"dup", "files", "/a", "/b", "--verify", "hash", "--min-size", "1024",
         "--include-hardlinks", "--json"})};
    EXPECT_EQ(f.code, CliExitCode::Ok);
    EXPECT_EQ(f.request.command, CliCommandKind::Dup);
    EXPECT_EQ(f.request.dupMode, tfm::cli::DupMode::ExactFiles);
    EXPECT_EQ(f.request.scanDirs.size(), 2U);
    EXPECT_EQ(f.request.dupVerify, tfm::file::ExactCompareStrategy::HashOnly);
    EXPECT_EQ(f.request.dupMinBytes, 1024U);
    EXPECT_EQ(f.request.dupHardlinkPolicy, tfm::file::HardlinkPolicy::IncludeSameInode);
    EXPECT_TRUE(f.request.jsonOutput);

    const CliParseResult m{CliParser::parse(
        {"dup", "media", "/movies", "--kind", "video", "--threshold", "0.85",
         "--decoder", "gstreamer", "--ffmpeg", "/bin/ffmpeg", "--gst-launch", "/bin/gst"})};
    EXPECT_EQ(m.code, CliExitCode::Ok);
    EXPECT_EQ(m.request.dupMode, tfm::cli::DupMode::PerceptualMedia);
    EXPECT_EQ(m.request.dupMediaFilter, tfm::media::MediaDupFilter::VideoOnly);
    EXPECT_NEAR(m.request.dupThreshold, 0.85F, 0.001F);
    EXPECT_EQ(m.request.dupDecoder, tfm::media::MediaDecoderBackend::GStreamer);
    EXPECT_EQ(m.request.ffmpegPath, "/bin/ffmpeg");
    EXPECT_EQ(m.request.gstLaunchPath, "/bin/gst");

    EXPECT_EQ(CliParser::parse({"dup"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"dup", "files"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"dup", "bogus", "/a"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"dup", "files", "/a", "--verify", "nope"}).code,
              CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"dup", "media", "/a", "--kind", "nope"}).code,
              CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"dup", "media", "/a", "--threshold", "1.5"}).code,
              CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"dup", "media", "/a", "--decoder", "nope"}).code,
              CliExitCode::UsageError);

    const CliParseResult u{CliParser::parse(
        {"usage", "/lib", "--layout", "sunburst", "--depth", "5", "--top", "10", "--json"})};
    EXPECT_EQ(u.code, CliExitCode::Ok);
    EXPECT_EQ(u.request.command, CliCommandKind::Usage);
    EXPECT_EQ(u.request.usageAlgo, tfm::file::LayoutAlgorithm::Sunburst);
    EXPECT_EQ(u.request.usageDepth, 5U);
    EXPECT_EQ(u.request.usageTop, 10U);
    EXPECT_TRUE(u.request.jsonOutput);
    EXPECT_EQ(CliParser::parse({"usage"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"usage", "/lib", "--layout", "bogus"}).code,
              CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"usage", "/lib", "--depth", "99"}).code,
              CliExitCode::UsageError);

    const CliParseResult sh{CliParser::parse({"subs", "hash", "/v/movie.mkv", "--json"})};
    EXPECT_EQ(sh.code, CliExitCode::Ok);
    EXPECT_EQ(sh.request.command, CliCommandKind::Subs);
    EXPECT_EQ(sh.request.subsAction, tfm::cli::SubsAction::Hash);
    EXPECT_EQ(sh.request.filePath, "/v/movie.mkv");

    const CliParseResult sd{CliParser::parse(
        {"subs", "download", "/v/show.mkv", "--lang", "el", "--mode", "hash",
         "--season", "2", "--episode", "5", "--hi", "exclude", "--overwrite", "--hi-suffix"})};
    EXPECT_EQ(sd.code, CliExitCode::Ok);
    EXPECT_EQ(sd.request.subsAction, tfm::cli::SubsAction::Download);
    EXPECT_EQ(sd.request.subsMode, tfm::scraper::SubtitleSearchMode::HashOnly);
    EXPECT_EQ(sd.request.subsHiPolicy, tfm::scraper::HearingImpairedPolicy::Exclude);
    EXPECT_EQ(sd.request.subsSeason, 2U);
    EXPECT_EQ(sd.request.subsEpisode, 5U);
    EXPECT_TRUE(sd.request.subsOverwrite);
    EXPECT_TRUE(sd.request.subsHiSuffix);
    EXPECT_EQ(CliParser::parse({"subs", "bogus", "/v/a.mkv"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"subs", "search", "/v/a.mkv", "--mode", "bad"}).code,
              CliExitCode::UsageError);

    const CliParseResult sg{CliParser::parse(
        {"subs", "generate", "/v/a.mkv", "--model", "/m/ggml-base.bin", "--lang", "el",
         "--translate", "--backend", "whisper-cli", "--chunk-sec", "15", "--json"})};
    EXPECT_EQ(sg.code, CliExitCode::Ok);
    EXPECT_EQ(sg.request.subsAction, tfm::cli::SubsAction::Generate);
    EXPECT_EQ(sg.request.asrModelPath, "/m/ggml-base.bin");
    EXPECT_EQ(sg.request.asrTaskMode, tfm::media::AsrTaskMode::TranslateToEnglish);
    EXPECT_EQ(sg.request.asrBackend, tfm::media::AsrBackend::WhisperCli);
    EXPECT_EQ(sg.request.asrChunkSec, 15U);
    EXPECT_EQ(CliParser::parse({"subs", "generate", "/v/a.mkv"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse(
                  {"subs", "generate", "/v/a.mkv", "--model", "/m/b.bin", "--backend", "bad"})
                  .code,
              CliExitCode::UsageError);

    const CliParseResult doc{CliParser::parse({"doctor", "--json"})};
    EXPECT_EQ(doc.code, CliExitCode::Ok);
    EXPECT_EQ(doc.request.command, CliCommandKind::Doctor);
    EXPECT_TRUE(doc.request.jsonOutput);
    EXPECT_EQ(CliParser::parse({"doctor", "extra"}).code, CliExitCode::UsageError);

    const CliParseResult pr{CliParser::parse({"probe", "/movies/dune.mkv", "--json"})};
    EXPECT_EQ(pr.code, CliExitCode::Ok);
    EXPECT_EQ(pr.request.command, CliCommandKind::Probe);
    EXPECT_EQ(pr.request.filePath, "/movies/dune.mkv");
    EXPECT_TRUE(pr.request.jsonOutput);
    EXPECT_EQ(CliParser::parse({"probe"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"probe", "/a.mkv", "/b.mkv"}).code, CliExitCode::UsageError);

    const CliParseResult art{CliParser::parse(
        {"artwork", "search", "/movies/Dune", "--art-kind", "clearlogo", "--stem", "Dune", "--json"})};
    EXPECT_EQ(art.code, CliExitCode::Ok);
    EXPECT_EQ(art.request.command, CliCommandKind::Artwork);
    EXPECT_EQ(art.request.artworkKind, tfm::media::ArtworkKind::ClearLogo);
    EXPECT_EQ(art.request.artworkStem, "Dune");
    EXPECT_EQ(CliParser::parse({"artwork", "save", "/movies/Dune"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"artwork", "search", "/d", "--art-kind", "bogus"}).code,
              CliExitCode::UsageError);

    const CliParseResult tr{CliParser::parse(
        {"trailer", "save", "/movies/Dune", "--url", "https://www.youtube.com/watch?v=abc",
         "--stem", "Dune", "--json"})};
    EXPECT_EQ(tr.code, CliExitCode::Ok);
    EXPECT_EQ(tr.request.command, CliCommandKind::Trailer);
    EXPECT_EQ(tr.request.artworkAction, tfm::cli::ArtworkAction::Save);
    EXPECT_EQ(CliParser::parse({"trailer", "bogus", "/d"}).code, CliExitCode::UsageError);

    const CliParseResult flt{CliParser::parse(
        {"filter", "/movies", "--missing", "nfo", "--watched", "no",
         "--year-min", "2000", "--year-max", "2024", "--res", "4k",
         "--hdr", "hdr10", "--codec", "hevc", "--duplicates", "--probe", "--json"})};
    EXPECT_EQ(flt.code, CliExitCode::Ok);
    EXPECT_EQ(flt.request.command, CliCommandKind::Filter);
    EXPECT_EQ(flt.request.filterCriteria.hasNfo, tfm::media::TriFilter::OnlyNo);
    EXPECT_EQ(flt.request.filterCriteria.watched, tfm::media::TriFilter::OnlyNo);
    EXPECT_EQ(flt.request.filterCriteria.minYear, 2000U);
    EXPECT_EQ(flt.request.filterCriteria.maxYear, 2024U);
    EXPECT_EQ(flt.request.filterCriteria.resolution, tfm::media::ResolutionFilter::Uhd4K);
    EXPECT_EQ(flt.request.filterCriteria.hdr, tfm::media::HdrFilter::Hdr10);
    EXPECT_EQ(flt.request.filterCriteria.videoCodec, "hevc");
    EXPECT_EQ(flt.request.filterCriteria.isDuplicate, tfm::media::TriFilter::OnlyYes);
    EXPECT_EQ(CliParser::parse({"filter"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"filter", "/m", "--missing", "bogus"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"filter", "/m", "--res", "bogus"}).code, CliExitCode::UsageError);

    const CliParseResult sf{CliParser::parse(
        {"sync", "once", "--local", "/a", "--target", "/b",
         "--include", "*.mkv", "--exclude", "*.tmp",
         "--min-size", "100", "--max-size", "9000", "--max-age-days", "7",
         "--bandwidth-mbps", "25", "--chunk-kb", "128", "--no-resume",
         "--no-lock", "--lock-stale-sec", "120", "--no-space-check", "--space-margin-mb", "64"})};
    EXPECT_EQ(sf.code, CliExitCode::Ok);
    ASSERT_EQ(sf.request.syncFilter.includePatterns.size(), 1U);
    ASSERT_EQ(sf.request.syncFilter.excludePatterns.size(), 1U);
    EXPECT_EQ(sf.request.syncFilter.minSizeBytes, 100U);
    EXPECT_EQ(sf.request.syncFilter.maxSizeBytes, 9000U);
    EXPECT_EQ(sf.request.syncFilter.timeSpanUnit, tfm::sync::TimeSpanUnit::Days);
    EXPECT_EQ(sf.request.syncFilter.timeSpanValue, 7U);
    EXPECT_EQ(sf.request.syncBandwidthBps, 25ULL * 1024ULL * 1024ULL);
    EXPECT_EQ(sf.request.syncChunkBytes, 128U * 1024U);
    EXPECT_FALSE(sf.request.syncEnableResume);
    EXPECT_FALSE(sf.request.syncEnableLockfiles);
    EXPECT_EQ(sf.request.syncLockStaleMs, 120000);
    EXPECT_FALSE(sf.request.syncEnableFreeSpace);
    EXPECT_EQ(sf.request.syncSpaceMarginBytes, 64ULL * 1024ULL * 1024ULL);
    EXPECT_EQ(CliParser::parse({"sync", "once", "--local", "/a", "--target", "/b",
                                "--chunk-kb", "1"}).code,
              CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"sync", "once", "--local", "/a", "--target", "/b",
                                "--lock-stale-sec", "999999"}).code,
              CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"sync", "once", "--local", "/a", "--target", "/b",
                                "--max-age-days", "0"}).code,
              CliExitCode::UsageError);

    const CliParseResult bat{CliParser::parse(
        {"batch", "/movies", "--add-genre", "Sci-Fi", "--add-tag", "4K",
         "--mark-watched", "--rating", "8.5", "--write-nfo", "--apply", "--json"})};
    EXPECT_EQ(bat.code, CliExitCode::Ok);
    EXPECT_EQ(bat.request.command, CliCommandKind::Batch);
    EXPECT_EQ(bat.request.batchPatch.genresMode, tfm::media::ListEditMode::Add);
    EXPECT_EQ(bat.request.batchPatch.tagsMode, tfm::media::ListEditMode::Add);
    EXPECT_EQ(bat.request.batchPatch.watchedEdit, tfm::media::WatchedEdit::MarkWatched);
    ASSERT_TRUE(bat.request.batchPatch.ratingScore.has_value());
    EXPECT_FLOAT_EQ(bat.request.batchPatch.ratingScore->value(), 8.5F);
    EXPECT_TRUE(bat.request.batchWriteNfo);
    EXPECT_TRUE(bat.request.applyChanges);
    EXPECT_EQ(CliParser::parse({"batch", "/movies", "--rating", "11.5"}).code,
              CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"batch"}).code, CliExitCode::UsageError);

    const CliParseResult exp{CliParser::parse(
        {"export", "/movies", "--kind", "movies", "--format", "md",
         "--template", "${title}", "--out", "/exports/out.md"})};
    EXPECT_EQ(exp.code, CliExitCode::Ok);
    EXPECT_EQ(exp.request.command, CliCommandKind::Export);
    EXPECT_EQ(exp.request.exportFormat, tfm::media::ExportFormat::Markdown);
    EXPECT_EQ(exp.request.exportOutPath, "/exports/out.md");
    EXPECT_EQ(CliParser::parse({"export", "/movies", "--format", "bogus"}).code,
              CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"export"}).code, CliExitCode::UsageError);

    // Visual aspect ratio detection (`aspect`).
    const CliParseResult asp{CliParser::parse(
        {"aspect", "/v/film.mkv", "--backend", "ffmpeg-cli", "--mode", "thorough",
         "--luma-limit", "32", "--ffmpeg", "/bin/ffmpeg", "--gst-launch", "/bin/gst", "--json"})};
    EXPECT_EQ(asp.code, CliExitCode::Ok);
    EXPECT_EQ(asp.request.command, CliCommandKind::Aspect);
    EXPECT_EQ(asp.request.filePath, "/v/film.mkv");
    EXPECT_EQ(asp.request.aspectBackend, tfm::media::AspectDetectBackend::ExternalFfmpeg);
    EXPECT_EQ(asp.request.aspectMode, tfm::media::AspectDetectMode::Thorough);
    EXPECT_EQ(asp.request.aspectLumaLimit, 32U);
    EXPECT_EQ(asp.request.ffmpegPath, "/bin/ffmpeg");
    EXPECT_EQ(asp.request.gstLaunchPath, "/bin/gst");
    EXPECT_TRUE(asp.request.jsonOutput);
    EXPECT_EQ(CliParser::parse({"aspect"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"aspect", "/v/a.mkv", "--backend", "bogus"}).code,
              CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"aspect", "/v/a.mkv", "--mode", "bogus"}).code,
              CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"aspect", "/v/a.mkv", "--luma-limit", "256"}).code,
              CliExitCode::UsageError);

    // Still / thumbnail frame grabber (`still`).
    const CliParseResult stl{CliParser::parse(
        {"still", "/v/film.mkv", "--out", "/thumbs/shot.png", "--at-ms", "15000",
         "--format", "png", "--max-width", "640", "--max-height", "360",
         "--quality", "90", "--backend", "gstreamer-cli", "--overwrite", "--json"})};
    EXPECT_EQ(stl.code, CliExitCode::Ok);
    EXPECT_EQ(stl.request.command, CliCommandKind::Still);
    EXPECT_EQ(stl.request.filePath, "/v/film.mkv");
    EXPECT_EQ(stl.request.exportOutPath, "/thumbs/shot.png");
    EXPECT_TRUE(stl.request.stillHasAtMs);
    EXPECT_EQ(stl.request.stillAtMs, 15000U);
    EXPECT_EQ(stl.request.stillFormat, tfm::media::StillImageFormat::Png);
    EXPECT_EQ(stl.request.stillMaxWidth, 640U);
    EXPECT_EQ(stl.request.stillMaxHeight, 360U);
    EXPECT_EQ(stl.request.stillQuality, 90U);
    EXPECT_EQ(stl.request.stillBackend, tfm::media::StillGrabBackend::ExternalGStreamer);
    EXPECT_TRUE(stl.request.subsOverwrite);
    EXPECT_TRUE(stl.request.jsonOutput);

    const CliParseResult stlBatch{CliParser::parse(
        {"still", "/v/film.mkv", "--out", "/thumbs", "--count", "4", "--stem", "film"})};
    EXPECT_EQ(stlBatch.code, CliExitCode::Ok);
    EXPECT_EQ(stlBatch.request.stillCount, 4U);
    EXPECT_EQ(stlBatch.request.artworkStem, "film");

    EXPECT_EQ(CliParser::parse({"still", "/v/a.mkv"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"still", "/v/a.mkv", "--out", "/thumbs/../evil.jpg"}).code,
              CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"still", "/v/a.mkv", "--out", "/t.jpg", "--quality", "0"}).code,
              CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"still", "/v/a.mkv", "--out", "/t.jpg", "--quality", "101"}).code,
              CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"still", "/v/a.mkv", "--out", "/t", "--count", "0"}).code,
              CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"still", "/v/a.mkv", "--out", "/t", "--count", "21"}).code,
              CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"still", "/v/a.mkv", "--out", "/t.bmp", "--format", "bmp"}).code,
              CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"still", "/v/a.mkv", "--out", "/t.jpg", "--backend", "bad"}).code,
              CliExitCode::UsageError);

    // Multi-dialect NFO convert & batch --dialect parsing.
    const CliParseResult nfoConv{CliParser::parse(
        {"nfo", "convert", "/m/a.nfo", "--dialect", "emby", "--lock-data", "--out", "/m/out.nfo"})};
    EXPECT_EQ(nfoConv.code, CliExitCode::Ok);
    EXPECT_EQ(nfoConv.request.command, CliCommandKind::Nfo);
    EXPECT_EQ(nfoConv.request.nfoAction, tfm::cli::NfoAction::Convert);
    EXPECT_EQ(nfoConv.request.nfoDialect, tfm::media::NfoDialect::Jellyfin);
    EXPECT_TRUE(nfoConv.request.nfoLockData);
    EXPECT_EQ(nfoConv.request.exportOutPath, "/m/out.nfo");
    EXPECT_EQ(CliParser::parse({"nfo", "convert", "/m/a.nfo", "--dialect", "bogus"}).code,
              CliExitCode::UsageError);
    const CliParseResult batMp{CliParser::parse(
        {"batch", "/m", "--write-nfo", "--dialect", "mp", "--apply"})};
    EXPECT_EQ(batMp.code, CliExitCode::Ok);
    EXPECT_EQ(batMp.request.nfoDialect, tfm::media::NfoDialect::MediaPortal);

    // Trailer yt-dlp mode & binary override parsing.
    const CliParseResult trYt{CliParser::parse(
        {"trailer", "save", "/m", "--url", "https://www.youtube.com/watch?v=abc",
         "--mode", "yt-dlp", "--yt-dlp", "/bin/yt-dlp", "--stem", "Dune"})};
    EXPECT_EQ(trYt.code, CliExitCode::Ok);
    EXPECT_EQ(trYt.request.trailerMode, tfm::scraper::TrailerSaveMode::ExternalYtDlp);
    EXPECT_EQ(trYt.request.ytDlpPath, "/bin/yt-dlp");
    EXPECT_EQ(CliParser::parse(
                  {"trailer", "save", "/m", "--url", "https://example.com/a", "--mode", "bogus"})
                  .code,
              CliExitCode::UsageError);

    // OS folder watcher (`watch`) parsing & bounds rejection.
    const CliParseResult wt{CliParser::parse(
        {"watch", "/movies", "/tv", "--debounce-ms", "500", "--max-events", "2",
         "--timeout-ms", "1000", "--json"})};
    EXPECT_EQ(wt.code, CliExitCode::Ok);
    EXPECT_EQ(wt.request.command, CliCommandKind::Watch);
    EXPECT_EQ(wt.request.scanDirs.size(), 2U);
    EXPECT_EQ(wt.request.watchDebounceMs, 500U);
    EXPECT_EQ(wt.request.watchMaxEvents, 2U);
    EXPECT_EQ(wt.request.watchTimeoutMs, 1000U);
    EXPECT_TRUE(wt.request.jsonOutput);
    EXPECT_EQ(CliParser::parse({"watch"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"watch", "/movies", "--debounce-ms", "50"}).code,
              CliExitCode::UsageError);
}

TEST(TestCliParser, ParsesSourcesSubcommandsAndRejectsInvalidArguments) {
    const CliParseResult listRes{
        CliParser::parse({"sources", "list", "--data-dir", "/cfg", "--json"})};
    EXPECT_EQ(listRes.code, CliExitCode::Ok);
    EXPECT_EQ(listRes.request.command, CliCommandKind::Sources);
    EXPECT_EQ(listRes.request.sourcesAction, tfm::cli::SourcesAction::List);
    EXPECT_EQ(listRes.request.dataDir, "/cfg");
    EXPECT_TRUE(listRes.request.jsonOutput);

    const CliParseResult addRes{
        CliParser::parse({"sources", "add", "/lib/tv", "--kind", "tv", "--data-dir", "/cfg"})};
    EXPECT_EQ(addRes.code, CliExitCode::Ok);
    EXPECT_EQ(addRes.request.sourcesAction, tfm::cli::SourcesAction::Add);
    EXPECT_EQ(addRes.request.targetDir, "/lib/tv");
    EXPECT_EQ(addRes.request.libraryKind, LibraryKind::TvShows);

    const CliParseResult rmRes{CliParser::parse({"sources", "remove", "2"})};
    EXPECT_EQ(rmRes.code, CliExitCode::Ok);
    EXPECT_EQ(rmRes.request.sourcesAction, tfm::cli::SourcesAction::Remove);
    EXPECT_EQ(rmRes.request.sourceIndex, 2U);

    const CliParseResult togRes{CliParser::parse({"sources", "toggle", "0"})};
    EXPECT_EQ(togRes.code, CliExitCode::Ok);
    EXPECT_EQ(togRes.request.sourcesAction, tfm::cli::SourcesAction::Toggle);
    EXPECT_EQ(togRes.request.sourceIndex, 0U);

    const CliParseResult scanRes{CliParser::parse({"sources", "scan", "--json"})};
    EXPECT_EQ(scanRes.code, CliExitCode::Ok);
    EXPECT_EQ(scanRes.request.sourcesAction, tfm::cli::SourcesAction::Scan);

    // Negative / boundary cases must return UsageError.
    EXPECT_EQ(CliParser::parse({"sources"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"sources", "bogus"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"sources", "list", "extra"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"sources", "scan", "extra"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"sources", "add"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"sources", "add", "/a", "--kind", "invalid"}).code,
              CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"sources", "remove"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"sources", "remove", "-1"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"sources", "remove", "abc"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"sources", "toggle", "999999999999999999999999"}).code,
              CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"sources", "list", "--data-dir"}).code, CliExitCode::UsageError);
}

TEST(TestCliParser, ScrapeSelectiveFieldsAndFillEmptyFlags) {
    const CliParseResult okRes{CliParser::parse(
        {"scrape", "--title", "Dune", "--fields", "title,plot,genres", "--fill-empty"})};
    ASSERT_EQ(okRes.code, CliExitCode::Ok);
    EXPECT_EQ(okRes.request.command, CliCommandKind::Scrape);
    EXPECT_TRUE(okRes.request.scrapeMask.title);
    EXPECT_TRUE(okRes.request.scrapeMask.plot);
    EXPECT_TRUE(okRes.request.scrapeMask.genres);
    EXPECT_FALSE(okRes.request.scrapeMask.year);
    EXPECT_EQ(okRes.request.scrapeMask.selectedCount(), 3U);
    EXPECT_EQ(okRes.request.scrapeOverwriteMode, tfm::scraper::OverwriteMode::FillEmptyOnly);

    // Invalid or empty --fields rejected with UsageError.
    EXPECT_EQ(CliParser::parse({"scrape", "--title", "Dune", "--fields", "bogus_key"}).code,
              CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"scrape", "--title", "Dune", "--fields", ",,,"}).code,
              CliExitCode::UsageError);
}

TEST(TestCliParser, ExtendedArtworkKindFlagsAcceptedAndInvalidRejected) {
    const CliParseResult r1{CliParser::parse(
        {"artwork", "save", "/m", "--art-kind", "clearart", "--url", "https://example.invalid/c.png"})};
    EXPECT_EQ(r1.code, CliExitCode::Ok);
    EXPECT_EQ(r1.request.artworkKind, tfm::media::ArtworkKind::ClearArt);

    const CliParseResult r2{CliParser::parse(
        {"artwork", "save", "/m", "--art-kind", "season-poster", "--url", "https://example.invalid/s.jpg"})};
    EXPECT_EQ(r2.code, CliExitCode::Ok);
    EXPECT_EQ(r2.request.artworkKind, tfm::media::ArtworkKind::SeasonPoster);

    const CliParseResult r3{CliParser::parse(
        {"artwork", "save", "/m", "--art-kind", "extrafanart", "--url", "https://example.invalid/f.jpg"})};
    EXPECT_EQ(r3.code, CliExitCode::Ok);
    EXPECT_EQ(r3.request.artworkKind, tfm::media::ArtworkKind::ExtraFanart);

    EXPECT_EQ(CliParser::parse(
                  {"artwork", "save", "/m", "--art-kind", "notakind", "--url", "https://example.invalid/f.jpg"})
                  .code,
              CliExitCode::UsageError);
}

TEST(TestCliParser, ParsesSetsListAndShowAndRejectsInvalid) {
    const CliParseResult listRes{CliParser::parse({"sets", "list", "--json"})};
    ASSERT_EQ(listRes.code, CliExitCode::Ok);
    EXPECT_EQ(listRes.request.command, CliCommandKind::Sets);
    EXPECT_EQ(listRes.request.setAction, "list");
    EXPECT_TRUE(listRes.request.jsonOutput);
    EXPECT_EQ(listRes.request.targetDir, ".");

    const CliParseResult showRes{
        CliParser::parse({"sets", "show", "The Matrix Collection", "--root", "/movies"})};
    ASSERT_EQ(showRes.code, CliExitCode::Ok);
    EXPECT_EQ(showRes.request.setAction, "show");
    EXPECT_EQ(showRes.request.setName, "The Matrix Collection");
    EXPECT_EQ(showRes.request.targetDir, "/movies");

    EXPECT_EQ(CliParser::parse({"sets"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"sets", "badaction"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"sets", "show"}).code, CliExitCode::UsageError);
}

TEST(TestCliParser, ParsesServeFlagsAndRejectsInvalidPort) {
    const CliParseResult ok{
        CliParser::parse({"serve", "--host", "127.0.0.1", "--port", "8080", "--api-key", "sec"})};
    ASSERT_EQ(ok.code, CliExitCode::Ok);
    EXPECT_EQ(ok.request.command, CliCommandKind::Serve);
    EXPECT_EQ(ok.request.apiHost, "127.0.0.1");
    EXPECT_EQ(ok.request.apiPort, 8080U);
    EXPECT_EQ(ok.request.apiKey, "sec");

    EXPECT_EQ(CliParser::parse({"serve", "--port", "0"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"serve", "--port", "70000"}).code, CliExitCode::UsageError);
}

TEST(TestCliParser, TableDrivenFlagsEdgeCasesAndBounds) {
    // Unknown prefixed flags fail with UsageError without requiring a value.
    EXPECT_EQ(CliParser::parse({"kodi", "--kodi-bogus"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"server", "--server-bogus"}).code, CliExitCode::UsageError);

    // String table flags reject missing values cleanly.
    EXPECT_EQ(CliParser::parse({"kodi", "ping", "--kodi-url"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"server", "plex", "--server-key"}).code, CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"trakt", "auth", "--client-id"}).code, CliExitCode::UsageError);

    // Bool table flags flip true/false fields accurately.
    const CliParseResult nfoLock{
        CliParser::parse({"nfo", "read", "/m/a.nfo", "--lock-data", "--json"})};
    ASSERT_EQ(nfoLock.code, CliExitCode::Ok);
    EXPECT_TRUE(nfoLock.request.nfoLockData);
    EXPECT_TRUE(nfoLock.request.jsonOutput);

    const CliParseResult trFlags{CliParser::parse(
        {"trakt", "sync", "/m", "--no-collection", "--no-watched", "--no-ratings", "--dry-run"})};
    ASSERT_EQ(trFlags.code, CliExitCode::Ok);
    EXPECT_FALSE(trFlags.request.traktOpts.syncCollection);
    EXPECT_FALSE(trFlags.request.traktOpts.syncWatched);
    EXPECT_FALSE(trFlags.request.traktOpts.syncRatings);
    EXPECT_TRUE(trFlags.request.traktOpts.dryRun);
    EXPECT_FALSE(trFlags.request.applyChanges);

    // U64 flag parser rejects empty, non-digit, and overflow values.
    EXPECT_EQ(CliParser::parse({"dup", "files", "/a", "--min-size", ""}).code,
              CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"dup", "files", "/a", "--min-size", "12a"}).code,
              CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"dup", "files", "/a", "--min-size", "999999999999999999999"}).code,
              CliExitCode::UsageError);
    EXPECT_EQ(CliParser::parse({"sync", "once", "--local", "/a", "--target", "/b",
                                "--max-size", "999999999999999999999"}).code,
              CliExitCode::UsageError);

    // Duplicate table entries stay consistent: --root aliases targetDir.
    const CliParseResult rootRes{CliParser::parse({"sets", "list", "--root", "/lib"})};
    ASSERT_EQ(rootRes.code, CliExitCode::Ok);
    EXPECT_EQ(rootRes.request.targetDir, "/lib");

    // --api-key routes to subsApiKey for `subs` and apiKey for other commands (`serve`).
    const CliParseResult subKey{
        CliParser::parse({"subs", "search", "/v/a.mkv", "--api-key", "sub-sec"})};
    ASSERT_EQ(subKey.code, CliExitCode::Ok);
    EXPECT_EQ(subKey.request.subsApiKey, "sub-sec");
    EXPECT_TRUE(subKey.request.apiKey.empty());

    const CliParseResult srvKey{
        CliParser::parse({"serve", "--port", "8080", "--api-key", "srv-sec"})};
    ASSERT_EQ(srvKey.code, CliExitCode::Ok);
    EXPECT_EQ(srvKey.request.apiKey, "srv-sec");
    EXPECT_TRUE(srvKey.request.subsApiKey.empty());
}

} // namespace
