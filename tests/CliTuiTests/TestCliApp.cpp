/// @file TestCliApp.cpp
/// @brief End-to-end offline tests for CliApp over MockFileSystem.
#include <cstdint>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "CliApp.h"
#include "CliTypes.h"
#include "MockFileSystem.h"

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
}

} // namespace
