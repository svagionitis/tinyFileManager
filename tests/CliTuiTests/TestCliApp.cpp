/// @file TestCliApp.cpp
/// @brief End-to-end offline tests for CliApp over MockFileSystem.
#include <cstdint>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <gtest/gtest.h>

#include "BatchRetryQueue.h"
#include "CancelToken.h"
#include "CliApp.h"
#include "CliTypes.h"
#include "MockFileSystem.h"
#include "SqliteResponseCacheStore.h"

namespace {

using tfm::cli::CliApp;
using tfm::cli::CliExitCode;
using tfm::test::MockFileSystem;

[[nodiscard]] std::vector<std::uint8_t> toBytes(std::string_view s) {
    std::vector<std::uint8_t> out{};
    out.reserve(s.size());
    for (const char ch : s) {
        out.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return out;
}

TEST(TestCliApp, InitScanNfoAndRenameWorkEndToEnd) {
    MockFileSystem fs{};
    std::ostringstream out{};
    std::ostringstream err{};
    CliApp app{fs, out, err};

    // init
    EXPECT_EQ(app.run({"init", "/lib", "--type", "movies", "--json"}), CliExitCode::Ok);
    EXPECT_TRUE(fs.exists("/lib/.tfm/config.json"));
    EXPECT_NE(out.str().find("\"ok\":true"), std::string::npos);

    // Populate a movie + NFO
    ASSERT_EQ(fs.writeAtomic("/lib/matrix.mkv", toBytes("video")), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/matrix.nfo",
                             toBytes("<movie><title>The Matrix</title><year>1999</year></movie>")),
              tfm::file::FileError::Ok);

    // scan --hash --json across multiple source directories
    ASSERT_EQ(fs.createDirs("/lib2"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib2/dune.mkv", toBytes("video2")), tfm::file::FileError::Ok);
    out.str("");
    EXPECT_EQ(app.run({"scan", "/lib", "/lib2", "--hash", "--json"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"sources\":2"), std::string::npos);
    EXPECT_NE(out.str().find("matrix.mkv"), std::string::npos);
    EXPECT_NE(out.str().find("dune.mkv"), std::string::npos);
    EXPECT_NE(out.str().find("\"sha256\":"), std::string::npos);

    // nfo validate
    out.str("");
    EXPECT_EQ(app.run({"nfo", "validate", "/lib/matrix.nfo", "--kind", "movie", "--json"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("The Matrix"), std::string::npos);

    // rename --dry-run then --apply
    out.str("");
    EXPECT_EQ(app.run({"rename", "/lib", "--template", "${title} (${year})",
                       "--title", "The Matrix", "--year", "1999", "--dry-run", "--json"}),
              CliExitCode::Ok);
    EXPECT_TRUE(fs.exists("/lib/matrix.mkv"));

    out.str("");
    EXPECT_EQ(app.run({"rename", "/lib", "--template", "${title} (${year})",
                       "--title", "The Matrix", "--year", "1999", "--apply", "--json"}),
              CliExitCode::Ok);
    EXPECT_TRUE(fs.exists("/lib/The Matrix (1999).mkv"));
    EXPECT_TRUE(fs.exists("/lib/The Matrix (1999).nfo"));
}

TEST(TestCliApp, SyncOnceOverFolderTransportReturnsOkAndConflictExitCode) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/loc"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/rem"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/loc/a.txt", toBytes("hello")), tfm::file::FileError::Ok);

    std::ostringstream out{};
    std::ostringstream err{};
    CliApp app{fs, out, err};

    EXPECT_EQ(app.run({"sync", "once", "--local", "/loc", "--target", "/rem",
                       "--transport", "folder", "--json"}),
              CliExitCode::Ok);
    EXPECT_TRUE(fs.exists("/rem/a.txt"));

    // Create BothModified conflict under default ManualQueue -> exit code 3 (SyncConflict)
    ASSERT_EQ(fs.writeAtomic("/loc/a.txt", toBytes("local-v2")), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/rem/a.txt", toBytes("remote-v2")), tfm::file::FileError::Ok);
    out.str("");
    EXPECT_EQ(app.run({"sync", "once", "--local", "/loc", "--target", "/rem",
                       "--transport", "folder", "--conflict", "manual", "--json"}),
              CliExitCode::SyncConflict);
    EXPECT_NE(out.str().find("\"conflicts\":1"), std::string::npos);

    // Filtered sync skips excluded *.tmp and reports filteredOut.
    ASSERT_EQ(fs.createDirs("/floc"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/frem"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/floc/keep.txt", toBytes("good")), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/floc/skip.tmp", toBytes("temp")), tfm::file::FileError::Ok);
    out.str("");
    EXPECT_EQ(app.run({"sync", "once", "--local", "/floc", "--target", "/frem",
                       "--transport", "folder", "--exclude", "*.tmp", "--json"}),
              CliExitCode::Ok);
    EXPECT_TRUE(fs.exists("/frem/keep.txt"));
    EXPECT_FALSE(fs.exists("/frem/skip.tmp"));
    EXPECT_NE(out.str().find("\"filteredOut\":1"), std::string::npos);
}

TEST(TestCliApp, ScanFlagsConfigureParallelSettingsAndRejectInvalidRanges) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/p/sub"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/p/a.mkv", toBytes("aa")), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/p/skip.tmp", toBytes("tt")), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/p/sub/deep.mkv", toBytes("dd")), tfm::file::FileError::Ok);

    std::ostringstream out{};
    std::ostringstream err{};
    CliApp app{fs, out, err};

    EXPECT_EQ(app.run({"scan", "/p", "--threads", "4", "--device-threads", "default=2",
                       "--compare", "content", "--mtime-tolerance", "500",
                       "--max-depth", "0", "--ignore", "*.tmp", "--json"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("a.mkv"), std::string::npos);
    EXPECT_EQ(out.str().find("skip.tmp"), std::string::npos);
    EXPECT_EQ(out.str().find("deep.mkv"), std::string::npos);

    // Invalid ranges must return UsageError (exit code 2).
    EXPECT_EQ(app.run({"scan", "/p", "--threads", "999"}), CliExitCode::UsageError);
    EXPECT_EQ(app.run({"scan", "/p", "--compare", "bogus"}), CliExitCode::UsageError);
    EXPECT_EQ(app.run({"scan", "/p", "--device-threads", "badformat"}), CliExitCode::UsageError);

    // Human-readable text scan output shows KB/MB and formatted date-time.
    ASSERT_EQ(fs.writeAtomic("/p/big.mkv", std::vector<std::uint8_t>(2048U, 1U)),
              tfm::file::FileError::Ok);
    out.str("");
    EXPECT_EQ(app.run({"scan", "/p", "--max-depth", "0", "--ignore", "*.tmp"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("2.00 KB"), std::string::npos);

    // Grouped movie scan collapses sidecars and returns logical movie entities.
    ASSERT_EQ(fs.createDirs("/mv/Inception (2010)/subs"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/mv/Inception (2010)/Inception.mkv", toBytes("vid")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/mv/Inception (2010)/subs/en.srt", toBytes("srt")),
              tfm::file::FileError::Ok);
    out.str("");
    EXPECT_EQ(app.run({"scan", "/mv", "--type", "movies", "--group-media", "--json"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"title\":\"Inception\""), std::string::npos);
    EXPECT_NE(out.str().find("\"files\":2"), std::string::npos);
}

TEST(TestCliApp, DupFilesAndDupMediaProduceDeterministicTableAndJson) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/d"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/d/a.bin", toBytes("identical-payload")), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/d/b.bin", toBytes("identical-payload")), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/d/c.bin", toBytes("unique-content-xx")), tfm::file::FileError::Ok);

    std::ostringstream out{};
    std::ostringstream err{};
    CliApp app{fs, out, err};

    EXPECT_EQ(app.run({"dup", "files", "/d", "--json"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"mode\":\"files\""), std::string::npos);
    EXPECT_NE(out.str().find("\"groupCount\":1"), std::string::npos);
    EXPECT_NE(out.str().find("\"reclaimableBytes\":17"), std::string::npos);
    // CLI dup must be strictly read-only.
    EXPECT_TRUE(fs.exists("/d/a.bin"));
    EXPECT_TRUE(fs.exists("/d/b.bin"));

    out.str("");
    EXPECT_EQ(app.run({"dup", "files", "/d"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("[KEEP]"), std::string::npos);

    // Media deduplication in metadata-only mode (--decoder none).
    ASSERT_EQ(fs.createDirs("/m"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/m/Dune.2021.720p.x264.mp4", std::vector<std::uint8_t>(100U, 1U)),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/m/Dune.2021.1080p.HEVC.mkv", std::vector<std::uint8_t>(400U, 2U)),
              tfm::file::FileError::Ok);

    out.str("");
    EXPECT_EQ(app.run({"dup", "media", "/m", "--decoder", "none", "--json"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"mode\":\"media\""), std::string::npos);
    EXPECT_NE(out.str().find("\"groupCount\":1"), std::string::npos);
    EXPECT_NE(out.str().find("\"reclaimableBytes\":100"), std::string::npos);

    // Disk-usage treemap and sunburst JSON + table output.
    out.str("");
    EXPECT_EQ(app.run({"usage", "/m", "--layout", "squarified", "--json"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"layout\":\"squarified\""), std::string::npos);
    EXPECT_NE(out.str().find("\"totalBytes\":500"), std::string::npos);
    EXPECT_NE(out.str().find("\"rects\":["), std::string::npos);

    out.str("");
    EXPECT_EQ(app.run({"usage", "/m", "--layout", "sunburst", "--json"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"layout\":\"sunburst\""), std::string::npos);
    EXPECT_NE(out.str().find("\"arcs\":["), std::string::npos);

    out.str("");
    EXPECT_EQ(app.run({"usage", "/m"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("Disk usage (squarified):"), std::string::npos);

    // OpenSubtitles 64-bit hash and query preview via `tfm-cli subs`.
    ASSERT_EQ(fs.writeAtomic("/m/Breaking.Bad.S01E02.mkv", std::vector<std::uint8_t>(65536U, 0x01U)),
              tfm::file::FileError::Ok);
    out.str("");
    EXPECT_EQ(app.run({"subs", "hash", "/m/Breaking.Bad.S01E02.mkv", "--json"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"moviehash\":\""), std::string::npos);
    EXPECT_NE(out.str().find("\"sizeBytes\":65536"), std::string::npos);

    out.str("");
    EXPECT_EQ(app.run({"subs", "search", "/m/Breaking.Bad.S01E02.mkv", "--lang", "el", "--json"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"title\":\"Breaking Bad\""), std::string::npos);
    EXPECT_NE(out.str().find("\"season\":1,\"episode\":2"), std::string::npos);
    EXPECT_NE(out.str().find("\"language\":\"el\""), std::string::npos);

    // Environment capability diagnostic (`tfm-cli doctor`).
    out.str("");
    EXPECT_EQ(app.run({"doctor", "--json"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"native\":{"), std::string::npos);
    EXPECT_NE(out.str().find("\"cli\":{"), std::string::npos);

    out.str("");
    EXPECT_EQ(app.run({"doctor"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("Environment Doctor"), std::string::npos);

    // Extended stream probe (`tfm-cli probe`) + `rename --probe`.
    const std::vector<std::uint8_t> probeMkv{
        0x1AU, 0x45U, 0xDFU, 0xA3U, 0x80U, // EBML header
        0x18U, 0x53U, 0x80U, 0x67U, 0xFFU, // Segment (unknown size)
        0x16U, 0x54U, 0xAEU, 0x6BU, 0x97U, // Tracks (23 bytes)
        0xAEU, 0x95U,                      // TrackEntry (21 bytes)
        0x86U, 0x89U, 'V', '_', 'M', 'P', 'E', 'G', 'H', '/', '2',
        0xE0U, 0x88U, 0xB0U, 0x82U, 0x0FU, 0x00U, 0xBAU, 0x82U, 0x08U, 0x70U
    };
    ASSERT_EQ(fs.createDirs("/pdir"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/pdir/demo.mkv", probeMkv), tfm::file::FileError::Ok);

    out.str("");
    EXPECT_EQ(app.run({"probe", "/pdir/demo.mkv", "--json"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"container\":\"mkv\""), std::string::npos);
    EXPECT_NE(out.str().find("\"4K\""), std::string::npos);
    EXPECT_NE(out.str().find("\"HEVC\""), std::string::npos);

    out.str("");
    EXPECT_EQ(app.run({"probe", "/pdir/demo.mkv"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("Badges    : 4K | HEVC"), std::string::npos);
    EXPECT_EQ(app.run({"probe", "/pdir/missing.mkv"}), CliExitCode::RuntimeError);

    out.str("");
    EXPECT_EQ(app.run({"rename", "/pdir", "--template", "${title} [${resolution} ${codec}]",
                       "--title", "Demo", "--probe", "--apply", "--json"}),
              CliExitCode::Ok);
    EXPECT_TRUE(fs.exists("/pdir/Demo [4K HEVC].mkv"));

    // Artwork template preview + Trailer .strm atomic save + unsafe URL rejection.
    out.str("");
    EXPECT_EQ(app.run({"artwork", "search", "/pdir", "--art-kind", "clearlogo",
                       "--stem", "Demo", "--template", "${stem}-${kind}.${ext}", "--json"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"filename\":\"Demo-clearlogo.jpg\""), std::string::npos);

    EXPECT_EQ(app.run({"artwork", "save", "/pdir", "--url", "file:///etc/passwd"}),
              CliExitCode::RuntimeError);

    out.str("");
    EXPECT_EQ(app.run({"trailer", "save", "/pdir", "--url",
                       "https://www.youtube.com/watch?v=vKQi3bBA1y8",
                       "--stem", "Demo", "--json"}),
              CliExitCode::Ok);
    EXPECT_TRUE(fs.exists("/pdir/Demo-trailer.strm"));
    EXPECT_NE(out.str().find("Demo-trailer.strm"), std::string::npos);

    // Faceted & missing-metadata filter (`tfm-cli filter --missing nfo --probe --res 4k`).
    out.str("");
    EXPECT_EQ(app.run({"filter", "/pdir", "--missing", "nfo", "--probe", "--res", "4k", "--json"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"total\":1"), std::string::npos);
    EXPECT_NE(out.str().find("\"matched\":1"), std::string::npos);
    EXPECT_NE(out.str().find("\"missingNfo\":1"), std::string::npos);

    // Sync lockfile & pre-flight free-space rejection via CLI.
    ASSERT_EQ(fs.createDirs("/sync_loc"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/sync_rem"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/sync_loc/data.bin", std::vector<std::uint8_t>(64U, 0x41U)),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/sync_rem/.tfm.lock",
                             {'n', 'o', 'd', 'e', 'I', 'd', '=', 'x', '\n',
                              'a', 'c', 'q', 'u', 'i', 'r', 'e', 'd', 'M', 's', '=', '0', '\n'}),
              tfm::file::FileError::Ok);
    err.str("");
    EXPECT_EQ(app.run({"sync", "once", "--local", "/sync_loc", "--target", "/sync_rem"}),
              CliExitCode::RuntimeError);
    EXPECT_NE(err.str().find(".tfm.lock"), std::string::npos);

    ASSERT_EQ(fs.removeFile("/sync_rem/.tfm.lock"), tfm::file::FileError::Ok);
    fs.setFreeSpaceBytes("/sync_rem", 8U);
    err.str("");
    EXPECT_EQ(app.run({"sync", "once", "--local", "/sync_loc", "--target", "/sync_rem"}),
              CliExitCode::RuntimeError);
    EXPECT_NE(err.str().find("insufficient free disk space"), std::string::npos);

    // Bulk metadata editor & batch NFO write via `tfm-cli batch`.
    out.str("");
    EXPECT_EQ(app.run({"batch", "/pdir", "--add-genre", "Sci-Fi", "--mark-watched",
                       "--rating", "8.5", "--write-nfo", "--apply", "--json"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"modified\":1"), std::string::npos);
    EXPECT_NE(out.str().find("\"nfoWritten\":1"), std::string::npos);
    EXPECT_TRUE(fs.exists("/pdir/Demo [4K HEVC].nfo"));

    // Catalog export to stdout (Markdown) and atomic file (CSV).
    out.str("");
    EXPECT_EQ(app.run({"export", "/pdir", "--kind", "movies", "--format", "md"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("| Demo"), std::string::npos);

    out.str("");
    EXPECT_EQ(app.run({"export", "/pdir", "--kind", "movies", "--format", "csv",
                       "--out", "/pdir/catalog.csv"}),
              CliExitCode::Ok);
    EXPECT_TRUE(fs.exists("/pdir/catalog.csv"));
}

TEST(TestCliApp, AspectAndStillRuntimeEdgeCases) {
    MockFileSystem fs{};
    std::ostringstream out{};
    std::ostringstream err{};
    CliApp app{fs, out, err};

    // Missing video + unavailable explicit FFmpeg binary returns RuntimeError with stderr diagnostics.
    EXPECT_EQ(app.run({"aspect", "/no/such/video.mkv", "--backend", "ffmpeg-cli",
                       "--ffmpeg", "tfm_missing_ffmpeg_bin", "--json"}),
              CliExitCode::RuntimeError);
    EXPECT_NE(err.str().find("Aspect ratio detection failed"), std::string::npos);

    out.str("");
    err.str("");
    EXPECT_EQ(app.run({"still", "/no/such/video.mkv", "--out", "/no/such/out.jpg",
                       "--backend", "ffmpeg-cli", "--ffmpeg", "tfm_missing_ffmpeg_bin", "--json"}),
              CliExitCode::RuntimeError);
    EXPECT_NE(err.str().find("Still frame grab failed"), std::string::npos);

    // Existing source & output in MockFileSystem without --overwrite short-circuits with SkippedExisting.
    ASSERT_EQ(fs.createDirs("/v"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/out"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/v/demo.mkv", {0x1AU, 0x45U, 0xDFU, 0xA3U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/out/existing.jpg", {0xFFU, 0xD8U, 0xFFU, 0xD9U}),
              tfm::file::FileError::Ok);

    out.str("");
    err.str("");
    EXPECT_EQ(app.run({"still", "/v/demo.mkv", "--out", "/out/existing.jpg", "--json"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"skipped\":true"), std::string::npos);

    out.str("");
    EXPECT_EQ(app.run({"still", "/v/demo.mkv", "--out", "/out/existing.jpg"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("Skipped existing still:"), std::string::npos);

    // Multi-dialect NFO convert & dialect detection via `tfm-cli nfo`.
    const std::string kodiNfo{
        "<movie><title>Dune</title><uniqueid type=\"imdb\" default=\"true\">tt1160419</uniqueid>"
        "<set><name>Dune Collection</name></set></movie>"};
    std::vector<std::uint8_t> kodiBytes{};
    kodiBytes.reserve(kodiNfo.size());
    for (const char ch : kodiNfo) {
        kodiBytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    ASSERT_EQ(fs.writeAtomic("/v/dune.nfo", kodiBytes), tfm::file::FileError::Ok);

    out.str("");
    err.str("");
    EXPECT_EQ(app.run({"nfo", "convert", "/v/dune.nfo", "--dialect", "jellyfin",
                       "--lock-data", "--out", "/out/dune_jf.nfo", "--json"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"dialect\":\"jellyfin\""), std::string::npos);
    ASSERT_TRUE(fs.exists("/out/dune_jf.nfo"));

    out.str("");
    EXPECT_EQ(app.run({"nfo", "read", "/out/dune_jf.nfo", "--json"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"dialect\":\"jellyfin\""), std::string::npos);

    out.str("");
    EXPECT_EQ(app.run({"nfo", "convert", "/v/dune.nfo", "--dialect", "mediaportal"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("<sets>"), std::string::npos);
    EXPECT_NE(out.str().find("<imdb>tt1160419</imdb>"), std::string::npos);

    // Doctor reports yt-dlp CLI availability; trailer --mode yt-dlp fails cleanly on missing binary.
    out.str("");
    EXPECT_EQ(app.run({"doctor", "--json"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"yt-dlp\":"), std::string::npos);

    out.str("");
    err.str("");
    EXPECT_EQ(app.run({"trailer", "save", "/out", "--url", "https://www.youtube.com/watch?v=abc",
                       "--mode", "yt-dlp", "--yt-dlp", "tfm_missing_ytdlp_bin", "--stem", "Dune"}),
              CliExitCode::RuntimeError);
}

TEST(TestCliApp, SourcesCrudScanPersistenceAndEdgeCasesWorkEndToEnd) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/lib/movies/Dune (2021)"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/movies/Dune (2021)/Dune (2021).mkv", {1U, 2U, 3U, 4U, 5U}),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/lib/music/Artist/Album"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/music/Artist/Album/01 - Track.flac", {9U, 8U, 7U}),
              tfm::file::FileError::Ok);

    std::ostringstream out{};
    std::ostringstream err{};
    CliApp app{fs, out, err};

    // Empty list & scan with 0 configured sources.
    EXPECT_EQ(app.run({"sources", "list", "--data-dir", "/cli_cfg", "--json"}), CliExitCode::Ok);
    EXPECT_EQ(out.str(), "{\"sources\":[]}\n");
    out.str("");
    EXPECT_EQ(app.run({"sources", "scan", "--data-dir", "/cli_cfg"}), CliExitCode::RuntimeError);

    // Add two typed sources; duplicate and whitespace-only adds fail with RuntimeError.
    out.str("");
    EXPECT_EQ(app.run({"sources", "add", "/lib/movies", "--kind", "movies", "--data-dir",
                       "/cli_cfg", "--json"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"added\":true"), std::string::npos);

    EXPECT_EQ(app.run({"sources", "add", "/lib/movies", "--kind", "movies", "--data-dir",
                       "/cli_cfg"}),
              CliExitCode::RuntimeError);
    EXPECT_EQ(app.run({"sources", "add", "   ", "--data-dir", "/cli_cfg"}),
              CliExitCode::RuntimeError);

    out.str("");
    EXPECT_EQ(app.run({"sources", "add", "/lib/music", "--kind", "music", "--data-dir",
                       "/cli_cfg"}),
              CliExitCode::Ok);

    // Toggle source 1 disabled, verify JSON reflects enabled:false, then re-enable.
    out.str("");
    EXPECT_EQ(app.run({"sources", "toggle", "1", "--data-dir", "/cli_cfg", "--json"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"enabled\":false"), std::string::npos);
    EXPECT_EQ(app.run({"sources", "toggle", "99", "--data-dir", "/cli_cfg"}),
              CliExitCode::RuntimeError);
    EXPECT_EQ(app.run({"sources", "toggle", "1", "--data-dir", "/cli_cfg"}), CliExitCode::Ok);

    // Scan both enabled sources and verify Files, Movies, Songs, and totalBytes in JSON.
    out.str("");
    EXPECT_EQ(app.run({"sources", "scan", "--data-dir", "/cli_cfg", "--json"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"scannedSources\":2"), std::string::npos);
    EXPECT_NE(out.str().find("\"files\":2"), std::string::npos);
    EXPECT_NE(out.str().find("\"movies\":1"), std::string::npos);
    EXPECT_NE(out.str().find("\"songs\":1"), std::string::npos);
    EXPECT_NE(out.str().find("\"totalBytes\":8"), std::string::npos);

    // Persistence round-trip with a fresh CliApp instance sees persisted sources & item counts.
    std::ostringstream out2{};
    std::ostringstream err2{};
    CliApp app2{fs, out2, err2};
    EXPECT_EQ(app2.run({"sources", "list", "--data-dir", "/cli_cfg", "--json"}), CliExitCode::Ok);
    EXPECT_NE(out2.str().find("/lib/movies"), std::string::npos);
    EXPECT_NE(out2.str().find("/lib/music"), std::string::npos);

    // Remove out-of-range fails; removing index 0 succeeds and leaves 1 source.
    EXPECT_EQ(app2.run({"sources", "remove", "9", "--data-dir", "/cli_cfg"}),
              CliExitCode::RuntimeError);
    out2.str("");
    EXPECT_EQ(app2.run({"sources", "remove", "0", "--data-dir", "/cli_cfg", "--json"}),
              CliExitCode::Ok);
    EXPECT_NE(out2.str().find("\"remaining\":1"), std::string::npos);
}

TEST(TestCliApp, BatchNfoNamesAndDiscPlacementFlagsWorkAndValidateInput) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/nfo_cli/Alien (1979)/VIDEO_TS"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/nfo_cli/Alien (1979)/VIDEO_TS/VTS_01_1.VOB", toBytes("vob")),
              tfm::file::FileError::Ok);

    std::ostringstream out{};
    std::ostringstream err{};
    CliApp app{fs, out, err};

    // Invalid flag values return UsageError.
    EXPECT_EQ(app.run({"batch", "/nfo_cli", "--write-nfo", "--apply", "--nfo-names", "bogus"}),
              CliExitCode::UsageError);
    EXPECT_EQ(app.run({"batch", "/nfo_cli", "--write-nfo", "--apply", "--disc-nfo", "bogus"}),
              CliExitCode::UsageError);

    // Valid multi-filename + movie-root disc placement writes both VIDEO_TS.nfo and movie.nfo in movie root.
    out.str("");
    err.str("");
    EXPECT_EQ(app.run({"batch", "/nfo_cli", "--write-nfo", "--apply",
                       "--nfo-names", "disc,movie.nfo",
                       "--disc-nfo", "movie-root", "--json"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"nfoWritten\":1"), std::string::npos);
    EXPECT_TRUE(fs.exists("/nfo_cli/Alien (1979)/VIDEO_TS.nfo"));
    EXPECT_TRUE(fs.exists("/nfo_cli/Alien (1979)/movie.nfo"));
}

TEST(TestCliApp, TraktAuthStatusSyncAndLogoutCliFlow) {
    struct StubCliTraktHttp final : public tfm::scraper::IHttpClient {
        bool get(const tfm::scraper::HttpRequest&, tfm::scraper::HttpResponse& out) override {
            out = tfm::scraper::HttpResponse{"[]", 0U, 200U};
            return true;
        }
        bool post(const tfm::scraper::HttpRequest& req,
                  std::string_view,
                  tfm::scraper::HttpResponse& out) override {
            if (req.url.find("/oauth/device/code") != std::string::npos) {
                out = tfm::scraper::HttpResponse{
                    R"({"device_code":"d1","user_code":"U1","verification_url":"https://trakt.tv/activate","expires_in":600,"interval":5})",
                    0U, 200U};
                return true;
            }
            if (req.url.find("/oauth/device/token") != std::string::npos ||
                req.url.find("/oauth/token") != std::string::npos) {
                out = tfm::scraper::HttpResponse{
                    R"({"access_token":"cli_tok_1234","refresh_token":"cli_ref","created_at":0,"expires_in":0})",
                    0U, 200U};
                return true;
            }
            out = tfm::scraper::HttpResponse{"{}", 0U, 200U};
            return true;
        }
    };

    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/trakt_lib"), tfm::file::FileError::Ok);
    StubCliTraktHttp http{};
    std::ostringstream out{};
    std::ostringstream err{};
    CliApp app{fs, out, err};
    app.setHttpClient(&http);

    // Invalid flags return UsageError.
    EXPECT_EQ(app.run({"trakt", "bogus"}), CliExitCode::UsageError);
    EXPECT_EQ(app.run({"trakt", "sync", "/trakt_lib", "--direction", "bad"}), CliExitCode::UsageError);
    EXPECT_EQ(app.run({"trakt", "sync", "/trakt_lib", "--conflict", "bad"}), CliExitCode::UsageError);

    // Status before auth -> authorized:false.
    out.str("");
    EXPECT_EQ(app.run({"trakt", "status", "--data-dir", "/trakt_cli_cfg", "--json"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"authorized\":false"), std::string::npos);

    // Device code request + poll completes auth and persists trakt_auth.json.
    out.str("");
    EXPECT_EQ(app.run({"trakt", "auth", "--client-id", "cid", "--client-secret", "csec",
                       "--data-dir", "/trakt_cli_cfg", "--json"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"userCode\":\"U1\""), std::string::npos);

    out.str("");
    EXPECT_EQ(app.run({"trakt", "auth", "--device-code", "d1",
                       "--data-dir", "/trakt_cli_cfg", "--json"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"authorized\":true"), std::string::npos);
    EXPECT_NE(out.str().find("****1234"), std::string::npos);

    // Dry-run sync succeeds with JSON summary.
    out.str("");
    EXPECT_EQ(app.run({"trakt", "sync", "/trakt_lib", "--data-dir", "/trakt_cli_cfg",
                       "--direction", "both", "--conflict", "merge", "--dry-run", "--json"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"dryRun\":true"), std::string::npos);

    // Logout clears trakt_auth.json.
    out.str("");
    EXPECT_EQ(app.run({"trakt", "logout", "--data-dir", "/trakt_cli_cfg", "--json"}), CliExitCode::Ok);
    EXPECT_FALSE(fs.exists("/trakt_cli_cfg/trakt_auth.json"));
}

TEST(TestCliApp, ArtworkActorsCachesHeadshotsOffline) {
    struct StubActorCliHttp final : public tfm::scraper::IHttpClient {
        bool get(const tfm::scraper::HttpRequest&, tfm::scraper::HttpResponse& out) override {
            out = tfm::scraper::HttpResponse{
                std::string{"\xFF\xD8\xFF\xE0\x00\x10JFIF", 10U}, 0U, 200U};
            return true;
        }
    };

    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/art_lib/Dune (2021)"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/art_lib/Dune (2021)/Dune (2021).mkv", toBytes("mkv")),
              tfm::file::FileError::Ok);
    const std::string nfoXml{
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?><movie><title>Dune</title>"
        "<actor><name>Timothee Chalamet</name><role>Paul</role>"
        "<thumb>https://img.example/tc.jpg</thumb></actor></movie>"};
    ASSERT_EQ(fs.writeAtomic("/art_lib/Dune (2021)/Dune (2021).nfo", toBytes(nfoXml)),
              tfm::file::FileError::Ok);

    StubActorCliHttp http{};
    std::ostringstream out{};
    std::ostringstream err{};
    CliApp app{fs, out, err};
    app.setHttpClient(&http);

    EXPECT_EQ(app.run({"artwork", "actors", "/art_lib", "--json"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"downloaded\":1"), std::string::npos);
    EXPECT_TRUE(fs.exists("/art_lib/Dune (2021)/.actors/Timothee_Chalamet.jpg"));
}

TEST(TestCliApp, PostProcessListRunAndDryRunCliFlow) {
    struct StubCliProcRunner final : public tfm::media::IProcessRunner {
        std::vector<std::vector<std::string>> calls{};
        tfm::media::DecodeError run(const std::vector<std::string>& argv,
                                    const tfm::media::ProcessPipeOpts&,
                                    const tfm::file::CancelToken&,
                                    std::vector<std::uint8_t>& outBytes) override {
            calls.push_back(argv);
            outBytes.clear();
            return tfm::media::DecodeError::Ok;
        }
    };

    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/pp_cli_lib/Dune (2021)"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/pp_cli_lib/Dune (2021)/Dune (2021).mkv", toBytes("mkv")),
              tfm::file::FileError::Ok);

    tfm::media::PostProcessStore store{};
    tfm::media::PostProcessAction act{};
    act.name = "EchoTitle";
    act.command = "echo";
    act.args = {"${title}"};
    ASSERT_TRUE(store.upsertAction(act));
    ASSERT_EQ(tfm::media::PostProcessStore::save(fs, "/pp_cli_cfg/post_process.json", store),
              tfm::file::FileError::Ok);

    StubCliProcRunner runner{};
    std::ostringstream out{};
    std::ostringstream err{};
    CliApp app{fs, out, err};
    app.setProcessRunner(&runner);

    EXPECT_EQ(app.run({"postprocess", "bogus"}), CliExitCode::UsageError);

    out.str("");
    EXPECT_EQ(app.run({"postprocess", "list", "--data-dir", "/pp_cli_cfg", "--json"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"EchoTitle\""), std::string::npos);

    // Dry-run does not invoke runner.
    out.str("");
    EXPECT_EQ(app.run({"postprocess", "run", "EchoTitle", "/pp_cli_lib",
                       "--data-dir", "/pp_cli_cfg", "--dry-run", "--json"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"dryRun\":true"), std::string::npos);
    EXPECT_TRUE(runner.calls.empty());

    // Apply invokes runner with rendered movie title.
    out.str("");
    EXPECT_EQ(app.run({"postprocess", "run", "EchoTitle", "/pp_cli_lib",
                       "--data-dir", "/pp_cli_cfg", "--apply", "--json"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"succeeded\":1"), std::string::npos);
    ASSERT_EQ(runner.calls.size(), 1U);
    EXPECT_EQ(runner.calls[0U][1U], "Dune");
}

TEST(TestCliApp, ExtendedFacetFilterFlagsQuotedQueryAndValidation) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/ef_lib/Matrix (1999)"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/ef_lib/Indie (2022)"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/ef_lib/Matrix (1999)/Matrix.1999.UHD.BluRay.mkv", {1U, 2U}),
              tfm::file::FileError::Ok);
    const std::string matrixNfo{
        "<movie>"
        "<title>The Matrix</title>"
        "<year>1999</year>"
        "<genre>Sci-Fi</genre>"
        "<tag>Cyberpunk</tag>"
        "<mpaa>R</mpaa>"
        "<studio>Warner Bros.</studio>"
        "<set><name>The Matrix Collection</name></set>"
        "<trailer>https://example.invalid/trailer</trailer>"
        "</movie>"};
    ASSERT_EQ(fs.writeAtomic("/ef_lib/Matrix (1999)/Matrix.1999.UHD.BluRay.nfo",
                             toBytes(matrixNfo)),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/ef_lib/Indie (2022)/Indie.2022.WEB-DL.mkv", {3U, 4U}),
              tfm::file::FileError::Ok);

    std::ostringstream out{};
    std::ostringstream err{};
    CliApp app{fs, out, err};

    // Validation errors for invalid --source, --datasource, and --missing.
    EXPECT_EQ(app.run({"filter", "/ef_lib", "--source", "bogus"}), CliExitCode::UsageError);
    EXPECT_EQ(app.run({"filter", "/ef_lib", "--datasource", "0"}), CliExitCode::UsageError);
    EXPECT_EQ(app.run({"filter", "/ef_lib", "--missing", "bogus"}), CliExitCode::UsageError);

    // Explicit extended flags match Matrix only.
    out.str("");
    EXPECT_EQ(app.run({"filter", "/ef_lib", "--genre", "sci-fi", "--tag", "cyber",
                       "--cert", "R", "--studio", "Warner Bros.", "--set", "Matrix Collection",
                       "--source", "uhd-bluray", "--datasource", "1", "--json"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"total\":2"), std::string::npos);
    EXPECT_NE(out.str().find("\"matched\":1"), std::string::npos);
    EXPECT_NE(out.str().find("\"missingTrailer\":1"), std::string::npos);
    EXPECT_NE(out.str().find("\"inMovieSet\":1"), std::string::npos);
    EXPECT_NE(out.str().find("\"The Matrix\""), std::string::npos);

    // --missing trailer & --missing set match Indie only.
    out.str("");
    EXPECT_EQ(app.run({"filter", "/ef_lib", "--missing", "trailer", "--missing", "set", "--json"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"matched\":1"), std::string::npos);
    EXPECT_EQ(out.str().find("\"The Matrix\""), std::string::npos);

    // Quoted multi-word --query expression matches Matrix.
    out.str("");
    EXPECT_EQ(app.run({"filter", "/ef_lib", "--query",
                       "studio:\"Warner Bros.\" set:\"The Matrix Collection\"", "--json"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"matched\":1"), std::string::npos);
    EXPECT_NE(out.str().find("\"The Matrix\""), std::string::npos);
}

TEST(TestCliApp, DoctorRecoversPendingRenameJournalAndCleansOrphanTempFiles) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/doc_cfg"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/doc_lib"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/doc_lib/renamed.mkv", {1U, 2U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/doc_cfg/.tfm-tmp-12345-1", {3U, 4U, 5U}), tfm::file::FileError::Ok);
    tfm::file::RenameJournal j{};
    j.createdEpochMs = 1U;
    j.moves.push_back(tfm::file::RenameJournalEntry{"/doc_lib/orig.mkv", "/doc_lib/renamed.mkv"});
    ASSERT_EQ(tfm::file::RenameJournalStore::save(fs, "/doc_cfg/rename_journal.json", j),
              tfm::file::FileError::Ok);

    std::ostringstream out{};
    std::ostringstream err{};
    CliApp app{fs, out, err};

    EXPECT_EQ(app.run({"doctor", "--recover", "bogus"}), CliExitCode::UsageError);

    out.str("");
    EXPECT_EQ(app.run({"doctor", "--data-dir", "/doc_cfg", "--recover", "rollback",
                       "--clean-temp", "--json"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"pendingJournal\":false"), std::string::npos);
    EXPECT_NE(out.str().find("\"reverted\":1"), std::string::npos);
    EXPECT_NE(out.str().find("\"cleanedTempFiles\":1"), std::string::npos);
    EXPECT_NE(out.str().find("\"catalogCheck\":\"missing\""), std::string::npos);
    EXPECT_TRUE(fs.exists("/doc_lib/orig.mkv"));
    EXPECT_FALSE(fs.exists("/doc_lib/renamed.mkv"));
    EXPECT_FALSE(fs.exists("/doc_cfg/.tfm-tmp-12345-1"));
}

TEST(TestCliApp, RenameUsesDurableJournalBlocksOnPendingAndDoctorRecovers) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/ren_j_lib"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/ren_j_lib/old.mkv", toBytes("mkv")), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/ren_j_cfg"), tfm::file::FileError::Ok);

    // Seed an unrecovered crash journal: CLI rename --apply must refuse instead of clobbering it.
    tfm::file::RenameJournal pending{};
    pending.moves.push_back(tfm::file::RenameJournalEntry{"/ren_j_lib/a.mkv", "/ren_j_lib/b.mkv"});
    ASSERT_EQ(tfm::file::RenameJournalStore::save(fs, "/ren_j_cfg/rename_journal.json", pending),
              tfm::file::FileError::Ok);

    std::ostringstream out{};
    std::ostringstream err{};
    CliApp app{fs, out, err};
    EXPECT_EQ(app.run({"rename", "/ren_j_lib", "--template", "${title} (${year})",
                       "--title", "Dune", "--year", "2021", "--apply", "--data-dir", "/ren_j_cfg"}),
              CliExitCode::RuntimeError);
    EXPECT_NE(err.str().find("pending recovery journal"), std::string::npos);
    EXPECT_TRUE(fs.exists("/ren_j_lib/old.mkv"));

    // Recovering via `doctor --recover` removes the journal, allowing rename to succeed.
    out.str("");
    err.str("");
    EXPECT_EQ(app.run({"doctor", "--data-dir", "/ren_j_cfg", "--recover", "rollback", "--json"}),
              CliExitCode::Ok);
    EXPECT_FALSE(fs.exists("/ren_j_cfg/rename_journal.json"));

    out.str("");
    err.str("");
    EXPECT_EQ(app.run({"rename", "/ren_j_lib", "--template", "${title} (${year})",
                       "--title", "Dune", "--year", "2021", "--apply", "--data-dir", "/ren_j_cfg"}),
              CliExitCode::Ok);
    EXPECT_TRUE(fs.exists("/ren_j_lib/Dune (2021).mkv"));
    EXPECT_FALSE(fs.exists("/ren_j_cfg/rename_journal.json"));
}

TEST(TestCliApp, RenamePresetAndCleanEmptyDirsEndToEnd) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/rp_lib/OldFolder"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/rp_lib/OldFolder/raw.mkv", toBytes("mkv")), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/rp_cfg"), tfm::file::FileError::Ok);

    std::ostringstream out{};
    std::ostringstream err{};
    CliApp app{fs, out, err};

    // Unknown preset returns UsageError.
    EXPECT_EQ(app.run({"rename", "/rp_lib", "--preset", "NoSuchPreset",
                       "--title", "Dune", "--year", "2021", "--apply", "--data-dir", "/rp_cfg"}),
              CliExitCode::UsageError);

    // Built-in "Kodi Movie" preset moves into folder and prunes emptied OldFolder.
    out.str("");
    err.str("");
    EXPECT_EQ(app.run({"rename", "/rp_lib", "--preset", "Kodi Movie", "--clean-empty-dirs",
                       "--title", "Dune", "--year", "2021", "--apply", "--json", "--data-dir", "/rp_cfg"}),
              CliExitCode::Ok);
    EXPECT_TRUE(fs.exists("/rp_lib/Dune (2021)/Dune (2021).mkv"));
    EXPECT_FALSE(fs.exists("/rp_lib/OldFolder"));
    EXPECT_NE(out.str().find("\"removedDirs\":1"), std::string::npos);
}

TEST(TestCliApp, SetsListAndShowGroupFromNfoAndHandleMissing) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/sets_lib/Matrix (1999)"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/sets_lib/Matrix (1999)/Matrix.mkv", toBytes("mkv")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic(
                  "/sets_lib/Matrix (1999)/Matrix.nfo",
                  toBytes("<movie><title>The Matrix</title><year>1999</year>"
                          "<set><name>The Matrix Collection</name></set></movie>")),
              tfm::file::FileError::Ok);

    std::ostringstream out{};
    std::ostringstream err{};
    CliApp app{fs, out, err};

    ASSERT_EQ(app.run({"sets", "list", "--root", "/sets_lib", "--json"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"name\":\"The Matrix Collection\""), std::string::npos);
    EXPECT_NE(out.str().find("\"count\":1"), std::string::npos);

    out.str("");
    err.str("");
    ASSERT_EQ(app.run({"sets", "show", "the matrix collection", "--root", "/sets_lib"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("The Matrix (1999)"), std::string::npos);

    out.str("");
    err.str("");
    EXPECT_EQ(app.run({"sets", "show", "Unknown Set", "--root", "/sets_lib"}),
              CliExitCode::RuntimeError);
}

TEST(TestCliApp, ServeWaitsUntilCanceledAndServesHealth) {
    MockFileSystem fs{};
    std::ostringstream out{};
    std::ostringstream err{};
    CliApp app{fs, out, err};

    // Missing apiKey returns UsageError without starting listener.
    EXPECT_EQ(app.run({"serve", "--port", "18764", "--data-dir", "/no_cfg"}),
              CliExitCode::UsageError);

    // Pre-canceled token exits cleanly immediately after bind/start.
    tfm::file::CancelSource preSrc{};
    preSrc.cancel();
    const tfm::file::CancelToken preCancel{preSrc.token()};
    app.setServeCancel(&preCancel);
    out.str("");
    err.str("");
    ASSERT_EQ(app.run({"serve", "--host", "127.0.0.1", "--port", "18764",
                       "--api-key", "k1", "--data-dir", "/no_cfg"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("Listening on http://127.0.0.1:18764"), std::string::npos);
    EXPECT_NE(out.str().find("HTTP API stopped"), std::string::npos);

    // Active runServe() stays alive serving GET /api/v1/health until canceled.
    tfm::file::CancelSource liveSrc{};
    const tfm::file::CancelToken liveCancel{liveSrc.token()};
    std::atomic<CliExitCode> exitCode{CliExitCode::RuntimeError};
    std::atomic<bool> done{false};
    std::ostringstream liveOut{};
    std::ostringstream liveErr{};
    CliApp liveApp{fs, liveOut, liveErr};
    liveApp.setServeCancel(&liveCancel);

    std::thread worker{[&]() {
        exitCode.store(liveApp.run({"serve", "--host", "127.0.0.1", "--port", "18765",
                                    "--api-key", "k1", "--data-dir", "/no_cfg"}));
        done.store(true);
    }};

    std::this_thread::sleep_for(std::chrono::milliseconds{150});
    EXPECT_FALSE(done.load());

#if defined(_WIN32)
    WSADATA wsa{};
    static_cast<void>(WSAStartup(MAKEWORD(2, 2), &wsa));
    const SOCKET s{socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)};
    ASSERT_NE(s, INVALID_SOCKET);
#else
    const int s{socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)};
    ASSERT_GE(s, 0);
#endif
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(18765U);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    ASSERT_EQ(connect(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)), 0);
    const std::string req{"GET /api/v1/health HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n"};
#if defined(_WIN32)
    send(s, req.data(), static_cast<int>(req.size()), 0);
    char buf[512]{};
    const int n{recv(s, buf, static_cast<int>(sizeof(buf)), 0)};
    closesocket(s);
#else
    send(s, req.data(), req.size(), 0);
    char buf[512]{};
    const auto n{recv(s, buf, sizeof(buf), 0)};
    close(s);
#endif
    ASSERT_GT(n, 0);
    const std::string resp{buf, static_cast<std::size_t>(n)};
    EXPECT_NE(resp.find("HTTP/1.1 200 OK"), std::string::npos);
    EXPECT_NE(resp.find("{\"ok\":true}"), std::string::npos);

    liveSrc.cancel();
    worker.join();
    EXPECT_TRUE(done.load());
    EXPECT_EQ(exitCode.load(), CliExitCode::Ok);
    EXPECT_NE(liveOut.str().find("HTTP API stopped"), std::string::npos);
}

TEST(TestCliApp, ScraperConfigListShowSetResetAndRedaction) {
    MockFileSystem fs{};
    std::ostringstream out{};
    std::ostringstream err{};
    CliApp app{fs, out, err};

    // list --json returns all 32 providers
    ASSERT_EQ(app.run({"scraper", "list", "--json"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"id\":\"tmdb\""), std::string::npos);
    EXPECT_NE(out.str().find("\"id\":\"opensubtitles\""), std::string::npos);

    // set apiKey and includeAdult, output must redact apiKey
    out.str("");
    err.str("");
    ASSERT_EQ(app.run({"scraper", "set", "tmdb", "apiKey", "my-secret-key", "--data-dir", "/cfg"}),
              CliExitCode::Ok);
    EXPECT_EQ(out.str().find("my-secret-key"), std::string::npos);
    EXPECT_NE(out.str().find("<REDACTED>"), std::string::npos);

    out.str("");
    ASSERT_EQ(app.run({"scraper", "set", "tmdb", "includeAdult", "true", "--data-dir", "/cfg"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"includeAdult\": true"), std::string::npos);

    // show reflects persisted state, still redacted
    out.str("");
    ASSERT_EQ(app.run({"scraper", "show", "tmdb", "--data-dir", "/cfg"}), CliExitCode::Ok);
    EXPECT_EQ(out.str().find("my-secret-key"), std::string::npos);
    EXPECT_NE(out.str().find("\"includeAdult\": true"), std::string::npos);

    // invalid option / invalid value rejected with UsageError
    EXPECT_EQ(app.run({"scraper", "set", "tmdb", "unknownOpt", "1", "--data-dir", "/cfg"}),
              CliExitCode::UsageError);
    EXPECT_EQ(app.run({"scraper", "set", "tmdb", "includeAdult", "maybe", "--data-dir", "/cfg"}),
              CliExitCode::UsageError);
    EXPECT_EQ(app.run({"scraper", "show", "nonexistent", "--data-dir", "/cfg"}),
              CliExitCode::RuntimeError);

    // reset restores defaults
    out.str("");
    ASSERT_EQ(app.run({"scraper", "reset", "tmdb", "--data-dir", "/cfg"}), CliExitCode::Ok);
    out.str("");
    ASSERT_EQ(app.run({"scraper", "show", "tmdb", "--data-dir", "/cfg"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"includeAdult\": false"), std::string::npos);
    EXPECT_NE(out.str().find("<EMPTY>"), std::string::npos);
}

TEST(TestCliApp, ScraperDoctorReportsRedactedHealth) {
    MockFileSystem fs{};
    std::ostringstream out{};
    std::ostringstream err{};
    CliApp app{fs, out, err};

    // Without HTTP client injected, returns RuntimeError and redacted JSON.
    EXPECT_EQ(app.run({"scraper", "set", "tmdb", "apiKey", "cli-secret-xyz",
                       "--data-dir", "/cfg"}),
              CliExitCode::Ok);
    out.str("");
    err.str("");
    EXPECT_EQ(app.run({"scraper", "doctor", "tmdb", "--json", "--data-dir", "/cfg"}),
              CliExitCode::RuntimeError);
    EXPECT_NE(out.str().find("\"id\":\"tmdb\""), std::string::npos);
    EXPECT_NE(out.str().find("\"status\":\"no_http_client\""), std::string::npos);
    EXPECT_EQ(out.str().find("cli-secret-xyz"), std::string::npos);

    // Unknown provider returns RuntimeError.
    out.str("");
    err.str("");
    EXPECT_EQ(app.run({"scraper", "doctor", "doesnotexist", "--data-dir", "/cfg"}),
              CliExitCode::RuntimeError);
}

TEST(TestCliApp, ScraperPinUnpinRejectAndPinsJson) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/data"), tfm::file::FileError::Ok);
    std::ostringstream out{};
    std::ostringstream err{};
    CliApp app{fs, out, err};

    // Initially empty.
    ASSERT_EQ(app.run({"scraper", "pins", "--json", "--data-dir", "/data"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"count\":0"), std::string::npos);

    // Invalid media kind returns UsageError.
    EXPECT_EQ(app.run({"scraper", "pin", "bogus", "Dune", "tmdb", "438631",
                       "--data-dir", "/data"}),
              CliExitCode::UsageError);

    // Pin and reject round-trip.
    out.str("");
    ASSERT_EQ(app.run({"scraper", "pin", "movie", "Dune", "tmdb", "438631",
                       "--data-dir", "/data"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("Pinned tmdb:438631"), std::string::npos);

    out.str("");
    ASSERT_EQ(app.run({"scraper", "reject", "movie", "Dune", "tmdb", "100",
                       "--data-dir", "/data"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("Rejected tmdb:100"), std::string::npos);

    out.str("");
    ASSERT_EQ(app.run({"scraper", "pins", "--json", "--data-dir", "/data"}), CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"count\":1"), std::string::npos);

    out.str("");
    ASSERT_EQ(app.run({"scraper", "unpin", "movie", "Dune", "--data-dir", "/data"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("Unpinned"), std::string::npos);
}

TEST(TestCliApp, ScraperRetryListAndPruneJson) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/data"), tfm::file::FileError::Ok);
    std::ostringstream out{};
    std::ostringstream err{};
    CliApp app{fs, out, err};

    ASSERT_EQ(app.run({"scraper", "retry", "list", "--json", "--data-dir", "/data"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"count\":0"), std::string::npos);

    EXPECT_EQ(app.run({"scraper", "retry", "bogus", "--data-dir", "/data"}),
              CliExitCode::UsageError);

    out.str("");
    ASSERT_EQ(app.run({"scraper", "retry", "prune", "--json", "--data-dir", "/data"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"pruned\":0"), std::string::npos);

    // Empty retry run does not write queue.
    out.str("");
    ASSERT_EQ(app.run({"scraper", "retry", "run", "--json", "--data-dir", "/data"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"attempted\":0"), std::string::npos);
    EXPECT_NE(out.str().find("\"saved\":false"), std::string::npos);

    // Seed one due item + one future item.
    const std::int64_t nowMs{static_cast<std::int64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count())};
    tfm::scraper::BatchRetryQueue seed{};
    ASSERT_TRUE(seed.enqueue("movie:/due.mkv",
                             tfm::scraper::ScraperMediaKind::Movie,
                             "tmdb",
                             tfm::scraper::ScraperError::NetworkError,
                             nowMs - 5000,
                             100));
    ASSERT_TRUE(seed.enqueue("movie:/future.mkv",
                             tfm::scraper::ScraperMediaKind::Movie,
                             "tmdb",
                             tfm::scraper::ScraperError::NetworkError,
                             nowMs,
                             600000));
    ASSERT_TRUE(seed.save(fs, "/data/batch_retry.json"));

    // Without httpClient, due item is rescheduled and saved; future item untouched.
    out.str("");
    ASSERT_EQ(app.run({"scraper", "retry", "run", "--json", "--data-dir", "/data"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"attempted\":1"), std::string::npos);
    EXPECT_NE(out.str().find("\"rescheduled\":1"), std::string::npos);
    EXPECT_NE(out.str().find("\"remaining\":2"), std::string::npos);
    EXPECT_NE(out.str().find("\"saved\":true"), std::string::npos);

    // Text output works cleanly.
    out.str("");
    ASSERT_EQ(app.run({"scraper", "retry", "run", "--data-dir", "/data"}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("Retry tick: attempted=0"), std::string::npos);
}

TEST(TestCliApp, ScraperCacheStatusPruneClearAndEdgeCases) {
    MockFileSystem fs{};
    std::ostringstream out{};
    std::ostringstream err{};
    CliApp app{fs, out, err};

    // Missing and invalid subcommands return UsageError.
    EXPECT_EQ(app.run({"scraper", "cache"}), CliExitCode::UsageError);
    EXPECT_EQ(app.run({"scraper", "cache", "bogus"}), CliExitCode::UsageError);

    // Path traversal rejected.
    EXPECT_EQ(app.run({"scraper", "cache", "status", "--data-dir", "../escape"}),
              CliExitCode::RuntimeError);
    EXPECT_FALSE(err.str().empty());
    err.str("");

    // Real temporary data directory.
    const auto nowTick{std::chrono::steady_clock::now().time_since_epoch().count()};
    const std::filesystem::path tmpDir{
        std::filesystem::temp_directory_path() /
        ("tfm_cli_cache_test_" + std::to_string(nowTick))};
    std::filesystem::create_directories(tmpDir);
    const std::string dataDir{tmpDir.string()};
    const std::string dbPath{(tmpDir / "http_cache.sqlite").string()};

    // Fresh cache reports 0 entries and 0 bytes.
    ASSERT_EQ(app.run({"scraper", "cache", "status", "--json", "--data-dir", dataDir}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"entries\":0"), std::string::npos);
    EXPECT_NE(out.str().find("\"bytes\":0"), std::string::npos);

    // Seed 1 expired + 1 live entry.
    const std::int64_t nowWallMs{static_cast<std::int64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count())};
    {
        tfm::scraper::SqliteResponseCacheStore::Config cfg{};
        cfg.dbPath = dbPath;
        tfm::scraper::SqliteResponseCacheStore store{cfg};
        ASSERT_TRUE(store.open());
        ASSERT_TRUE(store.save("expired", "old!", nowWallMs - 1000, false, nowWallMs - 2000));
        ASSERT_TRUE(store.save("live", "fresh1", nowWallMs + 60000, false, nowWallMs));
    }

    // Status JSON shows both entries (10 bytes total).
    out.str("");
    ASSERT_EQ(app.run({"scraper", "cache", "status", "--json", "--data-dir", dataDir}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"entries\":2"), std::string::npos);
    EXPECT_NE(out.str().find("\"bytes\":10"), std::string::npos);

    // Text status works.
    out.str("");
    ASSERT_EQ(app.run({"scraper", "cache", "status", "--data-dir", dataDir}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("HTTP cache entries: 2"), std::string::npos);

    // Prune JSON removes expired entry only.
    out.str("");
    ASSERT_EQ(app.run({"scraper", "cache", "prune", "--json", "--data-dir", dataDir}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"pruned\":1"), std::string::npos);
    EXPECT_NE(out.str().find("\"remaining\":1"), std::string::npos);
    EXPECT_NE(out.str().find("\"bytes\":6"), std::string::npos);

    // Clear JSON empties remaining entry.
    out.str("");
    ASSERT_EQ(app.run({"scraper", "cache", "clear", "--json", "--data-dir", dataDir}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"cleared\":true"), std::string::npos);
    EXPECT_NE(out.str().find("\"remaining\":0"), std::string::npos);

    // Corrupt DB fails cleanly with RuntimeError.
    {
        std::ofstream ofs{dbPath, std::ios::binary | std::ios::trunc};
        ofs << "CORRUPT_HEADER_BYTES_12345678901234567890";
    }
    err.str("");
    EXPECT_EQ(app.run({"scraper", "cache", "status", "--data-dir", dataDir}),
              CliExitCode::RuntimeError);
    EXPECT_FALSE(err.str().empty());

    std::error_code ec{};
    std::filesystem::remove_all(tmpDir, ec);
}

TEST(TestCliApp, ScraperProvShowLockUnlockClearAndEdgeCases) {
    MockFileSystem fs{};
    std::ostringstream out{};
    std::ostringstream err{};
    CliApp app{fs, out, err};

    // Missing/invalid subcommands, kinds, entity IDs, and field keys return UsageError.
    EXPECT_EQ(app.run({"scraper", "prov"}), CliExitCode::UsageError);
    EXPECT_EQ(app.run({"scraper", "prov", "bogus", "movie", "1"}), CliExitCode::UsageError);
    EXPECT_EQ(app.run({"scraper", "prov", "lock", "movie", "1"}), CliExitCode::UsageError);
    EXPECT_EQ(app.run({"scraper", "prov", "show", "book", "1"}), CliExitCode::UsageError);
    EXPECT_EQ(app.run({"scraper", "prov", "show", "movie", "0"}), CliExitCode::UsageError);
    EXPECT_EQ(app.run({"scraper", "prov", "show", "movie", "-5"}), CliExitCode::UsageError);
    EXPECT_EQ(app.run({"scraper", "prov", "show", "movie", "abc"}), CliExitCode::UsageError);
    EXPECT_EQ(app.run({"scraper", "prov", "lock", "movie", "1", "bad;key"}),
              CliExitCode::UsageError);

    // Path traversal rejected.
    err.str("");
    EXPECT_EQ(app.run({"scraper", "prov", "show", "movie", "1", "--data-dir", "../escape"}),
              CliExitCode::RuntimeError);
    EXPECT_FALSE(err.str().empty());

    const auto nowTick{std::chrono::steady_clock::now().time_since_epoch().count()};
    const std::filesystem::path tmpDir{
        std::filesystem::temp_directory_path() /
        ("tfm_cli_prov_test_" + std::to_string(nowTick))};
    std::filesystem::create_directories(tmpDir);
    const std::string dataDir{tmpDir.string()};

    // Fresh DB reports 0 provenance entries.
    out.str("");
    ASSERT_EQ(app.run({"scraper", "prov", "show", "movie", "42", "--json", "--data-dir", dataDir}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"count\":0"), std::string::npos);

    // Lock field -> persisted as manual edit.
    out.str("");
    ASSERT_EQ(
        app.run({"scraper", "prov", "lock", "movie", "42", "plot", "--json", "--data-dir", dataDir}),
        CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"locked\":true"), std::string::npos);

    out.str("");
    ASSERT_EQ(app.run({"scraper", "prov", "show", "movie", "42", "--json", "--data-dir", dataDir}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"plot\""), std::string::npos);
    EXPECT_NE(out.str().find("\"provider\":\"manual\""), std::string::npos);
    EXPECT_NE(out.str().find("\"isManualEdit\":true"), std::string::npos);

    // Text show works.
    out.str("");
    ASSERT_EQ(app.run({"scraper", "prov", "show", "movie", "42", "--data-dir", dataDir}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("plot\tmanual\tmanual=true"), std::string::npos);

    // Unlock field clears manual flag.
    out.str("");
    ASSERT_EQ(app.run({"scraper", "prov", "unlock", "movie", "42", "plot", "--json", "--data-dir",
                       dataDir}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"locked\":false"), std::string::npos);

    out.str("");
    ASSERT_EQ(app.run({"scraper", "prov", "show", "movie", "42", "--json", "--data-dir", dataDir}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"isManualEdit\":false"), std::string::npos);

    // Kind isolation: tvshow 42 unaffected when clearing movie 42.
    ASSERT_EQ(
        app.run({"scraper", "prov", "lock", "tvshow", "42", "title", "--data-dir", dataDir}),
        CliExitCode::Ok);
    out.str("");
    ASSERT_EQ(
        app.run({"scraper", "prov", "clear", "movie", "42", "--json", "--data-dir", dataDir}),
        CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"cleared\":true"), std::string::npos);

    out.str("");
    ASSERT_EQ(app.run({"scraper", "prov", "show", "movie", "42", "--json", "--data-dir", dataDir}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"count\":0"), std::string::npos);

    out.str("");
    ASSERT_EQ(app.run({"scraper", "prov", "show", "tvshow", "42", "--json", "--data-dir", dataDir}),
              CliExitCode::Ok);
    EXPECT_NE(out.str().find("\"count\":1"), std::string::npos);

    std::error_code ec{};
    std::filesystem::remove_all(tmpDir, ec);
}

} // namespace
