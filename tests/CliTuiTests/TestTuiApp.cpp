/// @file TestTuiApp.cpp
/// @brief Deterministic keyboard & VirtualScreen state-machine tests for tfm-tui.
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "DiskUsageTree.h"
#include "ExactDuplicateFinder.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "ITerminal.h"
#include "MediaDuplicateFinder.h"
#include "TuiApp.h"
#include "TuiTypes.h"

namespace {

using tfm::tui::ITerminal;
using tfm::tui::KeyEvent;
using tfm::tui::KeyKind;
using tfm::tui::TuiApp;
using tfm::tui::TuiItem;
using tfm::tui::TuiModalKind;
using tfm::tui::TuiState;
using tfm::tui::TuiTab;

class MockTerminal final : public ITerminal {
public:
    std::deque<KeyEvent> keys{};
    std::string lastAnsi{};
    bool rawEntered{false};
    bool rawLeft{false};

    bool enterRawMode() noexcept override {
        rawEntered = true;
        return true;
    }

    void leaveRawMode() noexcept override {
        rawLeft = true;
    }

    bool size(std::uint16_t& outCols, std::uint16_t& outRows) const noexcept override {
        outCols = 80U;
        outRows = 20U;
        return true;
    }

    bool pollKey(std::uint32_t /*timeoutMs*/, KeyEvent& outEvent) noexcept override {
        if (keys.empty()) {
            return false;
        }
        outEvent = keys.front();
        keys.pop_front();
        return true;
    }

    bool writeAnsi(std::string_view ansi) override {
        lastAnsi.assign(ansi);
        return true;
    }
};

TEST(TestTuiApp, NavigatesTabsFiltersOpensModalsAndExitsCleanly) {
    TuiState initial{};
    initial.items.push_back(TuiItem{"The Matrix (1999).mkv", "1080p HEVC", TuiTab::Movies});
    initial.items.push_back(TuiItem{"Dune (2021).mkv", "2160p AV1", TuiTab::Movies});
    initial.items.push_back(TuiItem{"Bohemian Rhapsody.flac", "FLAC 44.1kHz", TuiTab::Music});

    MockTerminal term{};
    // Tab -> Movies, Down -> select Dune, '/' -> type "mat" + Enter -> filters to Matrix,
    // 'r' -> RenamePreview + Enter, 's' -> ScrapePicker + Esc, 'y' -> ConflictResolver + Enter,
    // 'q' -> quit.
    term.keys.push_back(KeyEvent{KeyKind::Tab, '\0'});
    term.keys.push_back(KeyEvent{KeyKind::Down, '\0'});
    term.keys.push_back(KeyEvent{KeyKind::Char, '/'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 'm'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 'a'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 't'});
    term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 'r'});
    term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 's'});
    term.keys.push_back(KeyEvent{KeyKind::Escape, '\0'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 'y'});
    term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 'q'});

    TuiApp app{term, initial};
    EXPECT_EQ(app.run(64U), 0);
    EXPECT_TRUE(term.rawEntered);
    EXPECT_TRUE(term.rawLeft);
    EXPECT_TRUE(app.state().quitRequested);
    EXPECT_EQ(app.state().activeTab, TuiTab::Movies);
    EXPECT_EQ(app.state().filterText, "mat");
    EXPECT_EQ(app.state().modal, TuiModalKind::None);
    EXPECT_EQ(app.state().statusText, "Conflict policy applied");

    // Verify top tab bar rendered "[Movies]" and filtered Matrix item appeared.
    EXPECT_NE(app.screen().rowText(0U).find("[Movies]"), std::string::npos);
    EXPECT_NE(app.screen().rowText(2U).find("The Matrix"), std::string::npos);

    // Verify 'c' opens ScanSettings modal and updates compareVariant.
    MockTerminal cfgTerm{};
    cfgTerm.keys.push_back(KeyEvent{KeyKind::Char, 'c'});
    cfgTerm.keys.push_back(KeyEvent{KeyKind::Down, '\0'});
    cfgTerm.keys.push_back(KeyEvent{KeyKind::Down, '\0'});
    cfgTerm.keys.push_back(KeyEvent{KeyKind::Enter, '\0'});
    cfgTerm.keys.push_back(KeyEvent{KeyKind::Char, 'q'});
    TuiApp cfgApp{cfgTerm, TuiState{}};
    EXPECT_EQ(cfgApp.run(32U), 0);
    EXPECT_EQ(cfgApp.state().scanSettings.compareVariant, tfm::file::CompareVariant::FileContent);
}

TEST(TestTuiApp, NavigatesToDuplicatesTabAndRendersReclaimableSummary) {
    tfm::media::MediaDupReport rep{};
    tfm::media::MediaDupGroup grp{};
    grp.kind = tfm::media::MediaDupKind::Video;
    grp.confidence = 0.95F;
    tfm::media::MediaDupItem keep{};
    keep.candidate.fullPath = "/movies/Dune.1080p.mkv";
    keep.candidate.fileSize = tfm::file::FileSize{4096U};
    keep.recommendedKeep = true;
    tfm::media::MediaDupItem dup{};
    dup.candidate.fullPath = "/movies/Dune.720p.mp4";
    dup.candidate.fileSize = tfm::file::FileSize{2048U};
    dup.recommendedKeep = false;
    grp.items = {keep, dup};
    rep.groups.push_back(grp);
    rep.totalReclaimableBytes = 2048U;

    MockTerminal term{};
    term.keys.push_back(KeyEvent{KeyKind::Char, '7'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 'q'});

    TuiApp app{term, TuiState{}};
    app.loadMediaDuplicates(rep);
    EXPECT_EQ(app.run(16U), 0);
    EXPECT_EQ(app.state().activeTab, TuiTab::Duplicates);
    EXPECT_NE(app.screen().rowText(0U).find("[Dups]"), std::string::npos);
    EXPECT_NE(app.screen().rowText(2U).find("[KEEP]"), std::string::npos);
    EXPECT_NE(app.state().dupSummary.find("2.00 KB"), std::string::npos);
}

TEST(TestTuiApp, NavigatesToStorageTabAndRendersProportionalBars) {
    const std::vector<tfm::file::ScannedEntry> entries{
        tfm::file::ScannedEntry{*tfm::file::RelativePath::create("Movies/Dune.mkv"),
                                tfm::file::FileStat{3072U, 1700000000000, false},
                                tfm::file::MediaFileKind::Video},
        tfm::file::ScannedEntry{*tfm::file::RelativePath::create("Music/Track.flac"),
                                tfm::file::FileStat{1024U, 1700000000000, false},
                                tfm::file::MediaFileKind::Audio}};
    const tfm::file::DiskUsageTree tree{tfm::file::DiskUsageTree::buildSingle("/lib", entries)};

    MockTerminal term{};
    term.keys.push_back(KeyEvent{KeyKind::Char, '8'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 'q'});

    TuiApp app{term, TuiState{}};
    app.loadDiskUsage(tree, 0U);
    EXPECT_EQ(app.run(16U), 0);
    EXPECT_EQ(app.state().activeTab, TuiTab::Storage);
    EXPECT_NE(app.screen().rowText(0U).find("[Map]"), std::string::npos);
    EXPECT_NE(app.screen().rowText(2U).find("75%"), std::string::npos);
    EXPECT_NE(app.state().storageSummary.find("4.00 KB"), std::string::npos);
}

} // namespace
