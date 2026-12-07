/// @file TestCliParser.cpp
/// @brief MC/DC argument parsing and validation tests for tfm-cli.
#include <string>
#include <vector>

#include <gtest/gtest.h>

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

} // namespace
