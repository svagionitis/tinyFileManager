/// @file TestTuiApp.cpp
/// @brief Deterministic keyboard & VirtualScreen state-machine tests for tfm-tui.
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "DiskUsageTree.h"
#include "ExactDuplicateFinder.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "IScraper.h"
#include "ITerminal.h"
#include "LibraryWorkspace.h"
#include "MediaDuplicateFinder.h"
#include "MediaEntities.h"
#include "MockFileSystem.h"
#include "NativeTerminal.h"
#include "ScraperRegistry.h"
#include "TuiApp.h"
#include "TuiRenderer.h"
#include "TuiState.h"
#include "TuiTypes.h"

namespace {

using tfm::tui::ITerminal;
using tfm::tui::KeyEvent;
using tfm::tui::KeyKind;
using tfm::tui::TuiApp;
using tfm::tui::TuiController;
using tfm::tui::TuiItem;
using tfm::tui::TuiModalKind;
using tfm::tui::TuiPendingAction;
using tfm::tui::TuiState;
using tfm::tui::TuiTab;

class MockTerminal final : public ITerminal {
public:
    std::deque<KeyEvent> keys{};
    std::string lastAnsi{};
    bool rawEntered{false};
    bool rawLeft{false};
    std::uint16_t cols{80U};
    std::uint16_t rows{20U};

    bool enterRawMode() noexcept override {
        rawEntered = true;
        return true;
    }

    void leaveRawMode() noexcept override {
        rawLeft = true;
    }

    bool size(std::uint16_t& outCols, std::uint16_t& outRows) const noexcept override {
        outCols = cols;
        outRows = rows;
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
    EXPECT_EQ(term.lastAnsi, "\x1B[0m\x1B[2J\x1B[H");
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

TEST(TestTuiApp, RendersMovieAndSongProbeDetailsAndClipsNarrowTerminal) {
    tfm::media::Movie m{};
    m.title = "Interstellar";
    m.year = tfm::media::ReleaseYear::create(2014U);
    tfm::media::MediaFile mf{};
    mf.relativePath = "Interstellar.mkv";
    mf.kind = tfm::file::MediaFileKind::Video;
    mf.tech.container = "mkv";
    mf.tech.videoCodec = "V_MPEGH/ISO/HEVC";
    mf.tech.width = 3840U;
    mf.tech.height = 2160U;
    mf.tech.aspectRatio = 2.39;
    mf.tech.frameRateFps = 23.976;
    m.files.push_back(mf);

    tfm::media::Song s{};
    s.artistName = "Hans Zimmer";
    s.albumTitle = "Interstellar OST";
    s.title = "Cornfield Chase";
    s.durationSec = 126U;
    s.file.relativePath = "01 - Cornfield Chase.flac";
    s.file.kind = tfm::file::MediaFileKind::Audio;
    s.file.tech.container = "flac";
    s.file.tech.audioCodec = "flac";
    s.file.tech.audioChannels = 2U;
    s.file.tech.sampleRateHz = 96000U;
    s.file.tech.bitrateKbps = 2500U;

    // Movies tab: verify badges and Video probe line appear in Inspector.
    MockTerminal mTerm{};
    mTerm.keys.push_back(KeyEvent{KeyKind::Tab, '\0'});
    mTerm.keys.push_back(KeyEvent{KeyKind::Char, 'q'});
    TuiApp mApp{mTerm, TuiState{}};
    mApp.loadMovies({m});
    EXPECT_EQ(mApp.run(16U), 0);
    EXPECT_EQ(mApp.state().activeTab, TuiTab::Movies);
    std::string movieScreen{};
    for (std::uint16_t r{0U}; r < mApp.screen().rows(); ++r) {
        movieScreen.append(mApp.screen().rowText(r));
        movieScreen.push_back('\n');
    }
    EXPECT_NE(movieScreen.find("Badges: 4K | HEVC"), std::string::npos);
    EXPECT_NE(movieScreen.find("Video: HEVC | 3840x2160"), std::string::npos);

    // Music tab on a narrow/short terminal: verify audio probe info renders and clips safely.
    MockTerminal sTerm{};
    sTerm.cols = 60U;
    sTerm.rows = 12U;
    sTerm.keys.push_back(KeyEvent{KeyKind::Tab, '\0'});
    sTerm.keys.push_back(KeyEvent{KeyKind::Tab, '\0'});
    sTerm.keys.push_back(KeyEvent{KeyKind::Tab, '\0'});
    sTerm.keys.push_back(KeyEvent{KeyKind::Char, 'q'});
    TuiApp sApp{sTerm, TuiState{}};
    sApp.loadSongs({s});
    EXPECT_EQ(sApp.run(16U), 0);
    EXPECT_EQ(sApp.state().activeTab, TuiTab::Music);
    std::string songScreen{};
    for (std::uint16_t r{0U}; r < sApp.screen().rows(); ++r) {
        songScreen.append(sApp.screen().rowText(r));
        songScreen.push_back('\n');
    }
    EXPECT_NE(songScreen.find("FLAC"), std::string::npos);
    EXPECT_NE(songScreen.find("Container: flac"), std::string::npos);
}

TEST(TestTuiApp, HandlesAspectAndStillHotkeysOnMoviesTab) {
    tfm::media::Movie m{};
    m.title = "Blade Runner";
    m.year = tfm::media::ReleaseYear::create(1982U);
    tfm::media::MediaFile mf{};
    mf.kind = tfm::file::MediaFileKind::Video;
    m.files.push_back(mf);

    // 1. Movies tab with empty filePath: 'A' and 'G' report deterministic status without modal.
    {
        MockTerminal term{};
        term.cols = 120U;
        term.keys.push_back(KeyEvent{KeyKind::Tab, '\0'});
        term.keys.push_back(KeyEvent{KeyKind::Char, 'A'});
        term.keys.push_back(KeyEvent{KeyKind::Char, 'q'});
        TuiApp app{term, TuiState{}};
        app.loadMovies({m});
        EXPECT_EQ(app.run(16U), 0);
        EXPECT_EQ(app.state().modal, TuiModalKind::None);
        EXPECT_EQ(app.state().statusText, "Aspect: no media path selected");
        EXPECT_NE(app.screen().rowText(static_cast<std::uint16_t>(app.screen().rows() - 1U))
                      .find("A:Aspect G:Still"),
                  std::string::npos);
    }

    {
        MockTerminal term{};
        term.keys.push_back(KeyEvent{KeyKind::Tab, '\0'});
        term.keys.push_back(KeyEvent{KeyKind::Char, 'G'});
        term.keys.push_back(KeyEvent{KeyKind::Char, 'q'});
        TuiApp app{term, TuiState{}};
        app.loadMovies({m});
        EXPECT_EQ(app.run(16U), 0);
        EXPECT_EQ(app.state().statusText, "Still: no media path selected");
    }

    // 2. Regression: lowercase 'a' still opens ArtworkPicker modal on Movies tab.
    {
        TuiState st{};
        st.activeTab = TuiTab::Movies;
        TuiController::handleKey(st, KeyEvent{KeyKind::Char, 'a'});
        EXPECT_EQ(st.modal, TuiModalKind::ArtworkPicker);
        EXPECT_EQ(st.pendingAction, TuiPendingAction::None);
    }

    // 3. Nonexistent relativePath runs AspectRatioDetector cleanly and reports error in statusText.
    {
        m.files[0].relativePath = "/nonexistent/tfm_tui_aspect_test.mkv";
        MockTerminal term{};
        term.keys.push_back(KeyEvent{KeyKind::Tab, '\0'});
        term.keys.push_back(KeyEvent{KeyKind::Char, 'A'});
        term.keys.push_back(KeyEvent{KeyKind::Char, 'q'});
        TuiApp app{term, TuiState{}};
        app.loadMovies({m});
        EXPECT_EQ(app.run(16U), 0);
        EXPECT_EQ(app.state().statusText.rfind("Aspect:", 0U), 0U);
    }
}

namespace {

void writeMockFile(tfm::test::MockFileSystem& fs,
                   std::string_view dir,
                   std::string_view fullPath,
                   std::string_view content) {
    ASSERT_EQ(fs.createDirs(dir), tfm::file::FileError::Ok);
    std::vector<std::uint8_t> bytes{};
    bytes.reserve(content.size());
    for (char ch : content) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    ASSERT_EQ(fs.writeAtomic(fullPath, bytes), tfm::file::FileError::Ok);
}

void pushText(MockTerminal& term, std::string_view text) {
    for (char ch : text) {
        term.keys.push_back(KeyEvent{KeyKind::Char, ch});
    }
}

std::size_t countItemsOnTab(const TuiState& state, TuiTab tab) {
    std::size_t count{0U};
    for (const TuiItem& it : state.items) {
        if (it.tab == tab) {
            ++count;
        }
    }
    return count;
}

} // namespace

TEST(TestTuiApp, InteractiveMultiSourceAddToggleRemoveAndScanPopulatesAllTabs) {
    tfm::test::MockFileSystem fs{};
    writeMockFile(fs, "/lib/movies/Dune (2021)", "/lib/movies/Dune (2021)/Dune (2021).mkv",
                  "MOCK_MOVIE_PAYLOAD_1234567890");
    writeMockFile(fs, "/lib/tv/Breaking Bad/Season 01",
                  "/lib/tv/Breaking Bad/Season 01/Breaking Bad S01E01.mkv",
                  "MOCK_EPISODE_PAYLOAD_1234567890");
    writeMockFile(fs, "/lib/music/Pink Floyd/The Wall",
                  "/lib/music/Pink Floyd/The Wall/01 - In The Flesh.flac",
                  "MOCK_AUDIO_PAYLOAD_1234567890");

    tfm::media::LibraryWorkspace ws{fs, "/cfg"};
    static_cast<void>(ws.loadCatalog());

    // Add 3 typed sources interactively: Movies, TV Shows, Music, then Enter to scan all.
    {
        MockTerminal term{};
        term.cols = 100U;
        term.rows = 24U;
        term.keys.push_back(KeyEvent{KeyKind::Char, 'o'});
        term.keys.push_back(KeyEvent{KeyKind::Char, 'a'});
        pushText(term, "/lib/movies");
        term.keys.push_back(KeyEvent{KeyKind::Tab, '\0'}); // Movies
        term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'});

        term.keys.push_back(KeyEvent{KeyKind::Char, 'a'});
        pushText(term, "/lib/tv");
        term.keys.push_back(KeyEvent{KeyKind::Tab, '\0'});
        term.keys.push_back(KeyEvent{KeyKind::Tab, '\0'}); // TV Shows
        term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'});

        term.keys.push_back(KeyEvent{KeyKind::Char, 'a'});
        pushText(term, "/lib/music");
        term.keys.push_back(KeyEvent{KeyKind::Tab, '\0'});
        term.keys.push_back(KeyEvent{KeyKind::Tab, '\0'});
        term.keys.push_back(KeyEvent{KeyKind::Tab, '\0'}); // Music
        term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'});

        term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'}); // Scan all enabled sources
        term.keys.push_back(KeyEvent{KeyKind::Char, 'q'});

        TuiApp app{term, TuiState{}, &ws};
        EXPECT_EQ(app.run(128U), 0);
        EXPECT_EQ(ws.sources().size(), 3U);
    }

    ws.waitIdle();

    // Drain completed scans and verify all tabs are populated.
    {
        MockTerminal term{};
        term.cols = 100U;
        term.rows = 24U;
        term.keys.push_back(KeyEvent{KeyKind::Char, '2'}); // Movies
        term.keys.push_back(KeyEvent{KeyKind::Char, '3'}); // TV Shows
        term.keys.push_back(KeyEvent{KeyKind::Char, '4'}); // Music
        term.keys.push_back(KeyEvent{KeyKind::Char, '6'}); // Tasks
        term.keys.push_back(KeyEvent{KeyKind::Char, '8'}); // Map
        term.keys.push_back(KeyEvent{KeyKind::Char, 'q'});

        TuiApp app{term, TuiState{}, &ws};
        EXPECT_EQ(app.run(32U), 0);
        EXPECT_EQ(countItemsOnTab(app.state(), TuiTab::Files), 3U);
        EXPECT_EQ(countItemsOnTab(app.state(), TuiTab::Movies), 1U);
        EXPECT_EQ(countItemsOnTab(app.state(), TuiTab::TvShows), 1U);
        EXPECT_EQ(countItemsOnTab(app.state(), TuiTab::Music), 1U);
        EXPECT_GE(countItemsOnTab(app.state(), TuiTab::Tasks), 3U);
        EXPECT_GE(countItemsOnTab(app.state(), TuiTab::Storage), 1U);
        EXPECT_FALSE(app.state().storageSummary.empty());
    }

    // Interactively toggle source 0 off and remove source 0; verify items & modalIdx update.
    {
        MockTerminal term{};
        term.keys.push_back(KeyEvent{KeyKind::Char, 'o'});
        term.keys.push_back(KeyEvent{KeyKind::Char, ' '}); // Toggle disabled
        term.keys.push_back(KeyEvent{KeyKind::Char, 'd'}); // Remove Movies source
        term.keys.push_back(KeyEvent{KeyKind::Escape, '\0'});
        term.keys.push_back(KeyEvent{KeyKind::Char, 'q'});

        TuiApp app{term, TuiState{}, &ws};
        EXPECT_EQ(app.run(32U), 0);
        EXPECT_EQ(ws.sources().size(), 2U);
        EXPECT_EQ(countItemsOnTab(app.state(), TuiTab::Movies), 0U);
        EXPECT_EQ(countItemsOnTab(app.state(), TuiTab::Files), 2U);
    }
}

TEST(TestTuiApp, StorageDrillDownAndUpHandlesBoundariesSafely) {
    tfm::test::MockFileSystem fs{};
    writeMockFile(fs, "/root/Movies/SciFi", "/root/Movies/SciFi/Dune.mkv",
                  "0123456789012345678901234567890123456789");
    writeMockFile(fs, "/root/Docs", "/root/Docs/Readme.txt", "short");

    tfm::media::LibraryWorkspace ws{fs, ""};
    ASSERT_TRUE(ws.addSource("/root", tfm::media::DataSourceKind::GenericFiles));
    ASSERT_EQ(ws.scanAllSources(), 1U);
    ws.waitIdle();
    static_cast<void>(ws.drainCompleted());

    EXPECT_EQ(ws.diskUsageRoot(), 0U);
    EXPECT_FALSE(ws.drillUpStorage()); // Already at root.
    EXPECT_FALSE(ws.drillDownStorage(999U)); // Out-of-range row.

    MockTerminal term{};
    term.keys.push_back(KeyEvent{KeyKind::Char, '8'}); // Map tab
    term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'}); // Drill into Movies (largest child)
    term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'}); // Drill into SciFi
    term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'}); // Leaf file: must stay on SciFi
    term.keys.push_back(KeyEvent{KeyKind::Backspace, '\0'}); // Up to Movies
    term.keys.push_back(KeyEvent{KeyKind::Backspace, '\0'}); // Up to root
    term.keys.push_back(KeyEvent{KeyKind::Backspace, '\0'}); // Extra up at root: no-op
    term.keys.push_back(KeyEvent{KeyKind::Char, 'q'});

    TuiApp app{term, TuiState{}, &ws};
    EXPECT_EQ(app.run(32U), 0);
    EXPECT_EQ(ws.diskUsageRoot(), 0U);
    EXPECT_EQ(app.state().activeTab, TuiTab::Storage);
}

TEST(TestTuiApp, ExactDuplicateScanPopulatesDuplicatesTabAcrossSources) {
    tfm::test::MockFileSystem fs{};
    writeMockFile(fs, "/srcA", "/srcA/video.bin", "IDENTICAL_CONTENT_BLOCK_9876543210");
    writeMockFile(fs, "/srcB", "/srcB/copy.bin", "IDENTICAL_CONTENT_BLOCK_9876543210");
    writeMockFile(fs, "/srcB", "/srcB/unique.bin", "UNIQUE_DATA");

    tfm::media::LibraryWorkspace ws{fs, ""};
    ASSERT_TRUE(ws.addSource("/srcA", tfm::media::DataSourceKind::GenericFiles));
    ASSERT_TRUE(ws.addSource("/srcB", tfm::media::DataSourceKind::GenericFiles));

    {
        MockTerminal term{};
        term.keys.push_back(KeyEvent{KeyKind::Char, '7'}); // Dups tab
        term.keys.push_back(KeyEvent{KeyKind::Char, 'x'}); // Trigger exact dup scan
        term.keys.push_back(KeyEvent{KeyKind::Char, 'q'});

        TuiApp app{term, TuiState{}, &ws};
        EXPECT_EQ(app.run(16U), 0);
    }

    ws.waitIdle();

    {
        MockTerminal term{};
        term.keys.push_back(KeyEvent{KeyKind::Char, '7'});
        term.keys.push_back(KeyEvent{KeyKind::Char, 'q'});

        TuiApp app{term, TuiState{}, &ws};
        EXPECT_EQ(app.run(16U), 0);
        EXPECT_EQ(countItemsOnTab(app.state(), TuiTab::Duplicates), 2U);
        EXPECT_NE(app.state().dupSummary.find("1 group(s)"), std::string::npos);
    }
}

TEST(TestTuiApp, PersistenceRoundTripRestoresSourcesAndCatalog) {
    tfm::test::MockFileSystem fs{};
    writeMockFile(fs, "/lib/movies/Arrival (2016)", "/lib/movies/Arrival (2016)/Arrival (2016).mkv",
                  "ARRIVAL_VIDEO_BYTES");

    {
        tfm::media::LibraryWorkspace ws1{fs, "/persist"};
        static_cast<void>(ws1.loadCatalog());
        ASSERT_TRUE(ws1.addSource("/lib/movies", tfm::media::DataSourceKind::Movies));
        ASSERT_EQ(ws1.scanAllSources(), 1U);
        ws1.waitIdle();
        const auto drained{ws1.drainCompleted()};
        EXPECT_TRUE(drained.catalogChanged);
        EXPECT_EQ(ws1.movies().size(), 1U);
    }

    {
        tfm::media::LibraryWorkspace ws2{fs, "/persist"};
        const auto loaded{ws2.loadCatalog()};
        EXPECT_TRUE(loaded.sourcesChanged);
        EXPECT_TRUE(loaded.catalogChanged);
        ASSERT_EQ(ws2.sources().size(), 1U);
        EXPECT_EQ(ws2.sources()[0U].source.rootPath, "/lib/movies");
        EXPECT_EQ(ws2.sources()[0U].source.kind, tfm::media::DataSourceKind::Movies);
        EXPECT_EQ(ws2.files().size(), 1U);
        EXPECT_EQ(ws2.movies().size(), 1U);
        EXPECT_FALSE(ws2.diskUsageTree().empty());
    }
}

TEST(TestTuiApp, HandlesEdgeCasesInvalidPathsNoWorkspaceAndModalBounds) {
    tfm::test::MockFileSystem fs{};
    tfm::media::LibraryWorkspace ws{fs, ""};

    // Empty, whitespace, NUL-byte, and duplicate paths must be rejected.
    EXPECT_FALSE(ws.addSource("", tfm::media::DataSourceKind::GenericFiles));
    EXPECT_FALSE(ws.addSource("   \t  ", tfm::media::DataSourceKind::GenericFiles));
    const std::string nulPath{"/bad\0path", 9U};
    EXPECT_FALSE(ws.addSource(nulPath, tfm::media::DataSourceKind::GenericFiles));
    EXPECT_TRUE(ws.addSource("  /valid  ", tfm::media::DataSourceKind::Movies));
    EXPECT_FALSE(ws.addSource("/valid", tfm::media::DataSourceKind::Movies));
    EXPECT_EQ(ws.sources().size(), 1U);

    // Out-of-range remove/toggle and scanning with all sources disabled.
    EXPECT_FALSE(ws.removeSource(5U));
    EXPECT_FALSE(ws.toggleSource(5U));
    EXPECT_TRUE(ws.toggleSource(0U)); // Disable only source
    EXPECT_EQ(ws.scanAllSources(), 0U);
    EXPECT_FALSE(ws.scanExactDups());

    // AddSource modal: 256-char cap, Backspace on empty, Tab wrap-around, Esc cancel.
    TuiState st{};
    TuiController::handleKey(st, KeyEvent{KeyKind::Char, 'o'});
    EXPECT_EQ(st.modal, TuiModalKind::DataSources);
    TuiController::handleKey(st, KeyEvent{KeyKind::Char, 'a'});
    EXPECT_EQ(st.modal, TuiModalKind::AddSource);
    TuiController::handleKey(st, KeyEvent{KeyKind::Backspace, '\0'}); // Empty backspace no-op
    for (std::size_t i{0U}; i < 300U; ++i) {
        TuiController::handleKey(st, KeyEvent{KeyKind::Char, 'x'});
    }
    EXPECT_EQ(st.inputPath.size(), 256U);
    for (std::size_t i{0U}; i < 4U; ++i) {
        TuiController::handleKey(st, KeyEvent{KeyKind::Tab, '\0'});
    }
    EXPECT_EQ(st.inputKind, tfm::media::DataSourceKind::GenericFiles);
    TuiController::handleKey(st, KeyEvent{KeyKind::Escape, '\0'});
    EXPECT_EQ(st.modal, TuiModalKind::DataSources);

    // Regression: lowercase 'r' still opens RenamePreview; uppercase 'R' triggers ScanAllSources.
    TuiState reg{};
    TuiController::handleKey(reg, KeyEvent{KeyKind::Char, 'r'});
    EXPECT_EQ(reg.modal, TuiModalKind::RenamePreview);
    EXPECT_EQ(reg.pendingAction, TuiPendingAction::None);

    TuiState scanSt{};
    TuiController::handleKey(scanSt, KeyEvent{KeyKind::Char, 'R'});
    EXPECT_EQ(scanSt.modal, TuiModalKind::None);
    EXPECT_EQ(scanSt.pendingAction, TuiPendingAction::ScanAllSources);

    // TuiApp without workspace attached handles workspace actions gracefully without crashing.
    MockTerminal term{};
    term.keys.push_back(KeyEvent{KeyKind::Char, 'R'});
    term.keys.push_back(KeyEvent{KeyKind::Char, '6'}); // Tasks
    term.keys.push_back(KeyEvent{KeyKind::Char, 'k'}); // Cancel tasks
    term.keys.push_back(KeyEvent{KeyKind::Char, 'q'});
    TuiApp noWsApp{term, TuiState{}};
    EXPECT_EQ(noWsApp.run(16U), 0);
    EXPECT_EQ(noWsApp.state().statusText, "Workspace not attached");
}

TEST(TestTuiApp, PosixKeyDecoderPreservesPastedPathsAndEscapeSequences) {
    // Multi-byte pasted path must yield every single character without dropping bytes.
    const std::string pasted{"/media/library/Videos\r"};
    std::string decoded{};
    bool sawEnter{false};
    std::size_t pos{0U};
    while (pos < pasted.size()) {
        std::size_t consumed{0U};
        KeyEvent ev{};
        ASSERT_TRUE(tfm::tui::NativeTerminal::decodePosixBytes(
            std::string_view{pasted}.substr(pos), consumed, ev));
        ASSERT_GT(consumed, 0U);
        pos += consumed;
        if (ev.kind == KeyKind::Char) {
            decoded.push_back(ev.ch);
        } else if (ev.kind == KeyKind::Enter) {
            sawEnter = true;
        }
    }
    EXPECT_EQ(decoded, "/media/library/Videos");
    EXPECT_TRUE(sawEnter);

    // Arrow escape sequences, standalone Esc, and unknown CSI (bracketed paste) sequences.
    std::size_t consumed{0U};
    KeyEvent ev{};
    ASSERT_TRUE(tfm::tui::NativeTerminal::decodePosixBytes("\x1B[A", consumed, ev));
    EXPECT_EQ(consumed, 3U);
    EXPECT_EQ(ev.kind, KeyKind::Up);

    ASSERT_TRUE(tfm::tui::NativeTerminal::decodePosixBytes("\x1B[B", consumed, ev));
    EXPECT_EQ(consumed, 3U);
    EXPECT_EQ(ev.kind, KeyKind::Down);

    ASSERT_TRUE(tfm::tui::NativeTerminal::decodePosixBytes("\x1B", consumed, ev));
    EXPECT_EQ(consumed, 1U);
    EXPECT_EQ(ev.kind, KeyKind::Escape);

    ASSERT_TRUE(tfm::tui::NativeTerminal::decodePosixBytes("\x1B[200~/abc", consumed, ev));
    EXPECT_EQ(consumed, 6U);
    EXPECT_EQ(ev.kind, KeyKind::None);

    ASSERT_TRUE(tfm::tui::NativeTerminal::decodePosixBytes("\x7F", consumed, ev));
    EXPECT_EQ(consumed, 1U);
    EXPECT_EQ(ev.kind, KeyKind::Backspace);

    EXPECT_FALSE(tfm::tui::NativeTerminal::decodePosixBytes("", consumed, ev));
    EXPECT_EQ(consumed, 0U);
}

TEST(TestTuiApp, RendersLiveProgressBarAndClipsNarrowOrShortTerminals) {
    // Determinate progress (60%, 1 task).
    {
        TuiState st{};
        st.activeTaskCount = 1U;
        st.activeTaskPercent = 60;
        st.activeTaskLabel = "Probing: Dune.mkv";
        tfm::tui::VirtualScreen scr{80U, 20U};
        tfm::tui::TuiRenderer::render(st, scr);
        const std::string progRow{scr.rowText(18U)};
        EXPECT_NE(progRow.find("[######----] 60% (1 task) Probing: Dune.mkv"), std::string::npos);
    }

    // Indeterminate progress (-1, 2 tasks) on narrow terminal.
    {
        TuiState st{};
        st.activeTaskCount = 2U;
        st.activeTaskPercent = -1;
        st.activeTaskLabel = "Scanning /movies";
        tfm::tui::VirtualScreen scr{40U, 10U};
        tfm::tui::TuiRenderer::render(st, scr);
        const std::string progRow{scr.rowText(8U)};
        EXPECT_NE(progRow.find("[<===>     ] ... (2 tasks)"), std::string::npos);
    }

    // Very short terminal (20x6): skips progress row safely without crashing.
    {
        TuiState st{};
        st.activeTaskCount = 1U;
        st.activeTaskPercent = 50;
        st.activeTaskLabel = "Scan";
        tfm::tui::VirtualScreen scr{20U, 6U};
        tfm::tui::TuiRenderer::render(st, scr);
        EXPECT_EQ(scr.rows(), 6U);
    }
}

TEST(TestTuiApp, TogglesUtf8AndAsciiModesWithBrailleSpinnerAndLocaleDetection) {
    // 1. Pressing 'v' toggles between ASCII and UTF-8 live and renders Braille spinner + rounded box.
    TuiState st{};
    st.activeTaskCount = 1U;
    st.activeTaskPercent = 50;
    st.activeTaskLabel = "Scanning";
    st.spinnerTick = 0U;
    EXPECT_EQ(st.glyphMode, tfm::tui::TuiGlyphMode::Ascii);

    TuiController::handleKey(st, KeyEvent{KeyKind::Char, 'v'});
    EXPECT_EQ(st.glyphMode, tfm::tui::TuiGlyphMode::Utf8);
    EXPECT_EQ(st.statusText, "UI mode: UTF-8");

    tfm::tui::VirtualScreen scr{80U, 20U};
    tfm::tui::TuiRenderer::render(st, scr);
    EXPECT_NE(scr.rowText(1U).find("\xE2\x95\xAD"), std::string::npos); // Rounded UTF-8 box
    EXPECT_NE(scr.rowText(18U).find("\xE2\xA0\x8B"), std::string::npos); // Braille spinner frame 0
    EXPECT_NE(scr.rowText(18U).find("\xE2\x96\x88"), std::string::npos); // Full block progress

    // Toggle back to ASCII via 'v'.
    TuiController::handleKey(st, KeyEvent{KeyKind::Char, 'v'});
    EXPECT_EQ(st.glyphMode, tfm::tui::TuiGlyphMode::Ascii);
    EXPECT_EQ(st.statusText, "UI mode: ASCII");
    tfm::tui::TuiRenderer::render(st, scr);
    EXPECT_EQ(scr.rowText(1U)[0U], '+');
    EXPECT_NE(scr.rowText(18U).find("[#####-----] 50%"), std::string::npos);

    // 2. POSIX locale auto-detection matrix.
    EXPECT_TRUE(tfm::tui::NativeTerminal::detectUtf8Locale("xterm-256color", "", "", "en_US.UTF-8"));
    EXPECT_TRUE(tfm::tui::NativeTerminal::detectUtf8Locale("xterm", "", "el_GR.utf8", "C"));
    EXPECT_FALSE(tfm::tui::NativeTerminal::detectUtf8Locale("dumb", "", "", "en_US.UTF-8"));
    EXPECT_FALSE(tfm::tui::NativeTerminal::detectUtf8Locale("xterm", "POSIX", "", "en_US.UTF-8"));
    EXPECT_FALSE(tfm::tui::NativeTerminal::detectUtf8Locale("xterm", "", "", "C"));
    EXPECT_FALSE(tfm::tui::NativeTerminal::detectUtf8Locale("", "", "", ""));
}

class TuiMockMetaScraper final : public tfm::scraper::IMetadataScraper {
public:
    TuiMockMetaScraper() : id_{*tfm::scraper::ScraperId::create("tmdb")} {}

    [[nodiscard]] const tfm::scraper::ScraperId& id() const noexcept override { return id_; }
    [[nodiscard]] std::string_view displayName() const noexcept override { return "TMDb"; }
    [[nodiscard]] tfm::scraper::ScraperCaps capabilities() const noexcept override {
        tfm::scraper::ScraperCaps c{};
        c.metadata = true;
        return c;
    }
    [[nodiscard]] std::vector<tfm::scraper::ScraperOptionDef> configSchema() const override { return {}; }
    void configure(const tfm::scraper::ScraperConfig&) override {}

    [[nodiscard]] tfm::scraper::ScraperError search(
        const tfm::scraper::ScraperQuery&,
        std::vector<tfm::scraper::SearchResult>& outResults) override {
        tfm::scraper::SearchResult r{};
        r.title = "The Matrix";
        r.overview = "Simulated reality.";
        r.year = tfm::media::ReleaseYear::create(1999U);
        r.externalId = tfm::media::ExternalId{"603", tfm::media::ExternalProvider::Tmdb, true};
        r.score = tfm::scraper::MatchScore::create(0.95F);
        outResults.push_back(std::move(r));
        return tfm::scraper::ScraperError::Ok;
    }

    [[nodiscard]] tfm::scraper::ScraperError fetchMovie(
        const tfm::media::ExternalId&,
        const tfm::scraper::ScrapeOptions&,
        tfm::media::Movie& outMovie) override {
        outMovie.title = "The Matrix";
        outMovie.plot = "A computer hacker learns the truth.";
        outMovie.year = tfm::media::ReleaseYear::create(1999U);
        outMovie.genres = {"Sci-Fi"};
        return tfm::scraper::ScraperError::Ok;
    }

    [[nodiscard]] tfm::scraper::ScraperError fetchTvShow(
        const tfm::media::ExternalId&,
        const tfm::scraper::ScrapeOptions&,
        tfm::media::TvShow&) override {
        return tfm::scraper::ScraperError::NotFound;
    }

private:
    tfm::scraper::ScraperId id_;
};

TEST(TestTuiApp, InteractiveScrapePickerModalSearchesFetchesAndAppliesFields) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/tui_movies/Matrix"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/tui_movies/Matrix/Matrix.1999.mkv", {0x1AU, 0x45U, 0xDFU, 0xA3U}),
              tfm::file::FileError::Ok);

    tfm::media::LibraryWorkspace ws{fs, ""};
    ASSERT_TRUE(ws.addSource("/tui_movies", tfm::media::DataSourceKind::Movies));
    ASSERT_EQ(ws.scanAllSources(), 1U);
    ws.waitIdle();
    static_cast<void>(ws.drainCompleted());
    ASSERT_EQ(ws.movies().size(), 1U);

    tfm::scraper::ScraperRegistry reg{};
    ASSERT_TRUE(reg.registerProvider(std::make_shared<TuiMockMetaScraper>()));

    MockTerminal term{};
    // Switch to Movies tab ('2'), press 's' (ScrapePicker Search), Enter (Search),
    // Enter (Fetch candidate 0), 'o' (FillEmptyOnly), Space (toggle first field),
    // Enter (Apply), 'q' (Quit).
    term.keys.push_back(KeyEvent{KeyKind::Char, '2'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 's'});
    term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'});
    term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 'o'});
    term.keys.push_back(KeyEvent{KeyKind::Char, ' '});
    term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 'q'});

    TuiApp app{term, TuiState{}, &ws};
    app.setScraperRegistry(&reg);
    EXPECT_EQ(app.run(64U), 0);

    ASSERT_EQ(ws.movies().size(), 1U);
    EXPECT_EQ(ws.movies()[0U].plot, "A computer hacker learns the truth.");
    EXPECT_NE(app.state().statusText.find("Scrape applied"), std::string::npos);
}

} // namespace
