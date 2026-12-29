/// @file TestTuiParity.cpp
/// @brief Offline edge-case and parity tests for tfm-tui Tier 1 wiring (Phases A-D).
#include <cstddef>
#include <cstdint>

#include <deque>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "IHttpClient.h"
#include "IScraper.h"
#include "ITerminal.h"
#include "LibraryWorkspace.h"
#include "MockFileSystem.h"
#include "RenameJournal.h"
#include "ScraperConfigStore.h"
#include "ScraperRegistry.h"
#include "ScraperTypes.h"
#include "TuiActions.h"
#include "TuiApp.h"
#include "TuiState.h"
#include "TuiTypes.h"

namespace {

using tfm::tui::ITerminal;
using tfm::tui::KeyEvent;
using tfm::tui::KeyKind;
using tfm::tui::TuiApp;
using tfm::tui::TuiState;

class ParityMockTerminal final : public ITerminal {
public:
    std::deque<KeyEvent> keys{};
    std::uint16_t width{100U};
    std::uint16_t height{30U};

    [[nodiscard]] bool enterRawMode() noexcept override { return true; }
    void leaveRawMode() noexcept override {}
    [[nodiscard]] bool size(std::uint16_t& outCols, std::uint16_t& outRows) const noexcept override {
        outCols = width;
        outRows = height;
        return true;
    }
    [[nodiscard]] bool pollKey(std::uint32_t, KeyEvent& outEvent) noexcept override {
        if (keys.empty()) {
            return false;
        }
        outEvent = keys.front();
        keys.pop_front();
        return true;
    }
    [[nodiscard]] bool writeAnsi(std::string_view) override { return true; }
};

class ParityMockArtTrailerProvider final : public tfm::scraper::IArtworkScraper,
                                           public tfm::scraper::ITrailerScraper {
public:
    ParityMockArtTrailerProvider() : id_{*tfm::scraper::ScraperId::create("tmdb")} {}

    [[nodiscard]] const tfm::scraper::ScraperId& id() const noexcept override { return id_; }
    [[nodiscard]] std::string_view displayName() const noexcept override { return "TMDb"; }
    [[nodiscard]] tfm::scraper::ScraperCaps capabilities() const noexcept override {
        tfm::scraper::ScraperCaps c{};
        c.artwork = true;
        c.trailers = true;
        return c;
    }
    [[nodiscard]] std::vector<tfm::scraper::ScraperOptionDef> configSchema() const override { return {}; }
    void configure(const tfm::scraper::ScraperConfig&) override {}

    [[nodiscard]] tfm::scraper::ScraperError fetchArtwork(
        const tfm::media::ExternalId&,
        tfm::scraper::ScraperMediaKind,
        const tfm::scraper::ScrapeOptions&,
        std::vector<tfm::media::ArtworkRef>& outArtwork) override {
        outArtwork.push_back(tfm::media::ArtworkRef{
            "https://img.example/poster.jpg", tfm::media::ArtworkKind::Poster});
        return tfm::scraper::ScraperError::Ok;
    }

    [[nodiscard]] tfm::scraper::ScraperError fetchTrailers(
        const tfm::media::ExternalId&,
        const tfm::scraper::ScrapeOptions&,
        std::vector<tfm::scraper::TrailerResult>& outTrailers) override {
        tfm::scraper::TrailerResult tr{};
        tr.name = "Official Trailer";
        tr.url = "https://youtube.com/watch?v=abc123";
        tr.quality = "1080p";
        tr.site = "YouTube";
        tr.official = true;
        outTrailers.push_back(std::move(tr));
        return tfm::scraper::ScraperError::Ok;
    }

private:
    tfm::scraper::ScraperId id_;
};

class ParityMockSubProvider final : public tfm::scraper::ISubtitleScraper {
public:
    ParityMockSubProvider() : id_{*tfm::scraper::ScraperId::create("opensubtitles")} {}

    [[nodiscard]] const tfm::scraper::ScraperId& id() const noexcept override { return id_; }
    [[nodiscard]] std::string_view displayName() const noexcept override { return "OpenSubtitles"; }
    [[nodiscard]] tfm::scraper::ScraperCaps capabilities() const noexcept override {
        tfm::scraper::ScraperCaps c{};
        c.subtitles = true;
        return c;
    }
    [[nodiscard]] std::vector<tfm::scraper::ScraperOptionDef> configSchema() const override { return {}; }
    void configure(const tfm::scraper::ScraperConfig&) override {}

    [[nodiscard]] tfm::scraper::ScraperError searchSubtitles(
        const tfm::scraper::ScraperQuery&,
        std::vector<tfm::scraper::SubtitleResult>& outSubs) override {
        tfm::scraper::SubtitleResult s{};
        s.releaseName = "Matrix.1999.1080p";
        s.fileName = "matrix.en.srt";
        s.language = tfm::scraper::LanguageCode::english();
        s.providerId = id_;
        s.hashMatched = true;
        outSubs.push_back(std::move(s));
        return tfm::scraper::ScraperError::Ok;
    }

    [[nodiscard]] tfm::scraper::ScraperError downloadSubtitle(
        const tfm::scraper::SubtitleResult&,
        std::string& outPayload,
        tfm::scraper::SubtitleQuotaInfo*) override {
        outPayload = "1\n00:00:01,000 --> 00:00:02,000\nWake up, Neo.\n";
        return tfm::scraper::ScraperError::Ok;
    }

private:
    tfm::scraper::ScraperId id_;
};

TEST(TestTuiParity, RenamePreviewAndApplyRenamesMovieOnMockFs) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/mov/Matrix"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/mov/Matrix/old_name.1999.mkv", {0x1AU, 0x45U, 0xDFU, 0xA3U}),
              tfm::file::FileError::Ok);

    tfm::media::LibraryWorkspace ws{fs, ""};
    ASSERT_TRUE(ws.addSource("/mov", tfm::media::DataSourceKind::Movies));
    ASSERT_EQ(ws.scanAllSources(), 1U);
    ws.waitIdle();
    static_cast<void>(ws.drainCompleted());
    ASSERT_EQ(ws.movies().size(), 1U);

    // Give the movie a clean title/year so RenamerEngine produces a distinct target path.
    std::vector<tfm::media::Movie> movies{ws.movies()};
    movies[0U].title = "The Matrix";
    movies[0U].year = tfm::media::ReleaseYear::create(1999U);
    ws.replaceMovies(movies);

    ParityMockTerminal term{};
    term.keys.push_back(KeyEvent{KeyKind::Char, '2'}); // Movies tab
    term.keys.push_back(KeyEvent{KeyKind::Char, 'r'}); // RenamePreview
    term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'}); // Apply
    term.keys.push_back(KeyEvent{KeyKind::Char, 'q'});

    TuiApp app{term, TuiState{}, &ws};
    app.setFileSystem(&fs);
    EXPECT_EQ(app.run(32U), 0);
    EXPECT_NE(app.state().statusText.find("Rename applied"), std::string::npos);
    EXPECT_TRUE(fs.exists("/mov/Matrix/The Matrix (1999).mkv") ||
                fs.exists("/mov/The Matrix (1999).mkv"));
}

TEST(TestTuiParity, ArtworkAndSubtitlePickersDownloadAndSaveOffline) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/media/Matrix"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/media/Matrix/Matrix.1999.mkv", {0x1AU, 0x45U, 0xDFU, 0xA3U}),
              tfm::file::FileError::Ok);

    tfm::media::LibraryWorkspace ws{fs, ""};
    ASSERT_TRUE(ws.addSource("/media", tfm::media::DataSourceKind::Movies));
    ASSERT_EQ(ws.scanAllSources(), 1U);
    ws.waitIdle();
    static_cast<void>(ws.drainCompleted());

    tfm::scraper::ScraperRegistry reg{};
    ASSERT_TRUE(reg.registerProvider(std::make_shared<ParityMockArtTrailerProvider>()));
    ASSERT_TRUE(reg.registerProvider(std::make_shared<ParityMockSubProvider>()));

    // Minimal valid JPEG magic bytes for ArtworkDownloader::sniffImageExt().
    class FakePosterHttp final : public tfm::scraper::IHttpClient {
    public:
        [[nodiscard]] bool get(const tfm::scraper::HttpRequest&,
                               tfm::scraper::HttpResponse& outResp) override {
            outResp.statusCode = 200U;
            outResp.body.assign("\xFF\xD8\xFF\xE0\x00\x10JFIF", 10U);
            return true;
        }
    };
    FakePosterHttp http{};

    ParityMockTerminal term{};
    term.keys.push_back(KeyEvent{KeyKind::Char, '2'});   // Movies tab
    term.keys.push_back(KeyEvent{KeyKind::Char, 'a'});   // ArtworkPicker search
    term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'}); // Save poster (index 0)
    term.keys.push_back(KeyEvent{KeyKind::Char, 'u'});   // SubtitlePicker search
    term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'}); // Download & save subtitle (index 0)
    term.keys.push_back(KeyEvent{KeyKind::Char, 'q'});

    TuiApp app{term, TuiState{}, &ws};
    app.setFileSystem(&fs);
    app.setScraperRegistry(&reg);
    app.setHttpClient(&http);
    EXPECT_EQ(app.run(48U), 0);
    EXPECT_NE(app.state().statusText.find("Saved subtitle"), std::string::npos);
}

TEST(TestTuiParity, SyncPlanOverridesAndApplySkipsUncheckedRow) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/sync_a"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/sync_b"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/sync_a/alpha.txt", {'a', 'l', 'p', 'h', 'a'}),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/sync_a/beta.txt", {'b', 'e', 't', 'a'}),
              tfm::file::FileError::Ok);

    ParityMockTerminal term{};
    term.keys.push_back(KeyEvent{KeyKind::Char, '5'});   // Sync tab
    term.keys.push_back(KeyEvent{KeyKind::Char, 'y'});   // Plan sync
    term.keys.push_back(KeyEvent{KeyKind::Char, ' '});   // Skip row 0 (alpha.txt)
    term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'}); // Apply effective plan
    term.keys.push_back(KeyEvent{KeyKind::Char, 'q'});

    TuiApp app{term, TuiState{}, nullptr};
    app.setFileSystem(&fs);
    app.setSyncRoots("/sync_a", "/sync_b");
    EXPECT_EQ(app.run(32U), 0);

    EXPECT_NE(app.state().statusText.find("Sync complete"), std::string::npos);
    EXPECT_FALSE(fs.exists("/sync_b/alpha.txt"));
    EXPECT_TRUE(fs.exists("/sync_b/beta.txt"));
}

TEST(TestTuiParity, FacetFilterBulkEditAndCatalogExport) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/lib/Dune"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/Dune/Dune.2021.mkv", {0x1AU, 0x45U, 0xDFU, 0xA3U}),
              tfm::file::FileError::Ok);

    tfm::media::LibraryWorkspace ws{fs, ""};
    ASSERT_TRUE(ws.addSource("/lib", tfm::media::DataSourceKind::Movies));
    ASSERT_EQ(ws.scanAllSources(), 1U);
    ws.waitIdle();
    static_cast<void>(ws.drainCompleted());
    ASSERT_EQ(ws.movies().size(), 1U);

    ParityMockTerminal term{};
    term.keys.push_back(KeyEvent{KeyKind::Char, '2'}); // Movies tab
    // 1. Facet filter: "/missing:nfo" + Enter
    term.keys.push_back(KeyEvent{KeyKind::Char, '/'});
    for (const char ch : std::string{"missing:nfo"}) {
        term.keys.push_back(KeyEvent{KeyKind::Char, ch});
    }
    term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'});
    // Clear filter so row 0 is visible for bulk edit.
    term.keys.push_back(KeyEvent{KeyKind::Char, '/'});
    for (std::size_t i{0U}; i < 11U; ++i) {
        term.keys.push_back(KeyEvent{KeyKind::Backspace, '\0'});
    }
    term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'});
    // 2. Multi-select row 0 (Space) + BulkEdit ('b') -> Tab (MarkWatched) + "sci-fi" + Enter
    term.keys.push_back(KeyEvent{KeyKind::Char, ' '});
    term.keys.push_back(KeyEvent{KeyKind::Char, 'b'});
    term.keys.push_back(KeyEvent{KeyKind::Tab, '\0'});
    for (const char ch : std::string{"classic"}) {
        term.keys.push_back(KeyEvent{KeyKind::Char, ch});
    }
    term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'});
    // 3. Export ('e') -> Tab x3 (JSON) -> clear default path & write "/out.json" -> Enter
    term.keys.push_back(KeyEvent{KeyKind::Char, 'e'});
    term.keys.push_back(KeyEvent{KeyKind::Tab, '\0'});
    term.keys.push_back(KeyEvent{KeyKind::Tab, '\0'});
    term.keys.push_back(KeyEvent{KeyKind::Tab, '\0'});
    for (std::size_t i{0U}; i < 20U; ++i) {
        term.keys.push_back(KeyEvent{KeyKind::Backspace, '\0'});
    }
    for (const char ch : std::string{"/out.json"}) {
        term.keys.push_back(KeyEvent{KeyKind::Char, ch});
    }
    term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 'q'});

    TuiApp app{term, TuiState{}, &ws};
    app.setFileSystem(&fs);
    EXPECT_EQ(app.run(128U), 0);

    ASSERT_EQ(ws.movies().size(), 1U);
    EXPECT_TRUE(ws.movies()[0U].watched);
    ASSERT_EQ(ws.movies()[0U].tags.size(), 1U);
    EXPECT_EQ(ws.movies()[0U].tags[0U], "classic");
    EXPECT_TRUE(fs.exists("/out.json"));
}

TEST(TestTuiParity, DuplicateSafeDeleteNfoConvertSettingsAutoWatchAndDoctor) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/d/sub"), tfm::file::FileError::Ok);
    const std::vector<std::uint8_t> dupBytes{1U, 2U, 3U, 4U, 5U, 6U};
    ASSERT_EQ(fs.writeAtomic("/d/keep.bin", dupBytes), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/d/sub/copy.bin", dupBytes), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/m/Film"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/m/Film/Film.2020.mkv", {0x1AU, 0x45U, 0xDFU, 0xA3U}),
              tfm::file::FileError::Ok);

    tfm::media::LibraryWorkspace ws{fs, ""};
    ASSERT_TRUE(ws.addSource("/m", tfm::media::DataSourceKind::Movies));
    ASSERT_EQ(ws.scanAllSources(), 1U);
    ws.waitIdle();
    static_cast<void>(ws.drainCompleted());

    // Build an ExactDupReport with keep.bin (index 0) and copy.bin (index 1, auto-marked).
    tfm::file::ExactDupReport dupRep{};
    tfm::file::ExactDupGroup grp{};
    grp.fileSize = tfm::file::FileSize{6U};
    tfm::file::ExactDupItem e0{
        "/d", *tfm::file::RelativePath::create("keep.bin"), "/d/keep.bin", {}};
    tfm::file::ExactDupItem e1{
        "/d", *tfm::file::RelativePath::create("sub/copy.bin"), "/d/sub/copy.bin", {}};
    grp.items = {e0, e1};
    dupRep.groups.push_back(grp);

    ParityMockTerminal term{};
    // 1. Duplicates tab ('7'): 'd' then 'n' (cancel preserves file), then 'd' then 'y' (deletes marked).
    term.keys.push_back(KeyEvent{KeyKind::Char, '7'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 'd'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 'n'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 'd'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 'y'});
    // 2. Movies tab ('2'): 'n' (NFO view) -> Tab (Kodi16) -> 'w' (write NFO) -> Esc.
    term.keys.push_back(KeyEvent{KeyKind::Char, '2'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 'n'});
    term.keys.push_back(KeyEvent{KeyKind::Tab, '\0'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 'w'});
    term.keys.push_back(KeyEvent{KeyKind::Escape, '\0'});
    // 3. Extended ScanSettings ('c'): Down x5 -> Enter (toggle probeMediaOnScan).
    term.keys.push_back(KeyEvent{KeyKind::Char, 'c'});
    for (int i{0}; i < 5; ++i) {
        term.keys.push_back(KeyEvent{KeyKind::Down, '\0'});
    }
    term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'});
    // 4. Auto-watch toggle ('w' on, 'w' off) and Doctor ('D' -> Esc).
    term.keys.push_back(KeyEvent{KeyKind::Char, 'w'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 'w'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 'D'});
    term.keys.push_back(KeyEvent{KeyKind::Escape, '\0'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 'q'});

    TuiApp app{term, TuiState{}, &ws};
    app.setFileSystem(&fs);
    app.loadExactDuplicates(dupRep);
    EXPECT_EQ(app.run(64U), 0);

    EXPECT_TRUE(fs.exists("/d/keep.bin"));
    EXPECT_FALSE(fs.exists("/d/sub/copy.bin"));
    EXPECT_TRUE(fs.exists("/m/Film/Film.2020.nfo"));
    EXPECT_FALSE(app.state().autoWatchActive);
    EXPECT_FALSE(ws.mediaScanSettings().probeMediaOnScan);
}

TEST(TestTuiParity, ExtendedFacetFilterWithQuotedDsl) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/ef_tui/Matrix"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/ef_tui/Matrix/Matrix.1999.mkv", {0x1AU, 0x45U, 0xDFU, 0xA3U}),
              tfm::file::FileError::Ok);
    const std::string nfo{
        "<movie><title>The Matrix</title><genre>Sci-Fi</genre>"
        "<studio>Warner Bros.</studio><set><name>The Matrix Collection</name></set></movie>"};
    std::vector<std::uint8_t> nfoBytes{};
    nfoBytes.reserve(nfo.size());
    for (const char ch : nfo) {
        nfoBytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    ASSERT_EQ(fs.writeAtomic("/ef_tui/Matrix/Matrix.1999.nfo", nfoBytes),
              tfm::file::FileError::Ok);

    tfm::media::LibraryWorkspace ws{fs, ""};
    ASSERT_TRUE(ws.addSource("/ef_tui", tfm::media::DataSourceKind::Movies));
    ASSERT_EQ(ws.scanAllSources(), 1U);
    ws.waitIdle();
    static_cast<void>(ws.drainCompleted());
    ASSERT_EQ(ws.movies().size(), 1U);

    ParityMockTerminal term{};
    term.keys.push_back(KeyEvent{KeyKind::Char, '2'});
    term.keys.push_back(KeyEvent{KeyKind::Char, '/'});
    const std::string query{"studio:\"Warner Bros.\" set:\"The Matrix Collection\" missing:trailer"};
    for (const char ch : query) {
        term.keys.push_back(KeyEvent{KeyKind::Char, ch});
    }
    term.keys.push_back(KeyEvent{KeyKind::Enter, '\0'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 'q'});

    TuiApp app{term, TuiState{}, &ws};
    app.setFileSystem(&fs);
    EXPECT_EQ(app.run(128U), 0);
    EXPECT_NE(app.state().statusText.find("1 movie(s) matched"), std::string::npos);
}

TEST(TestTuiParity, StartupDetectsPendingJournalAndDoctorRecoversAndCleansTemp) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/tui_rec/data"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/tui_rec_lib"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/tui_rec_lib/renamed.mkv", {1U, 2U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/tui_rec/data/.tfm-tmp-888888-1", {3U, 4U, 5U}),
              tfm::file::FileError::Ok);

    tfm::file::RenameJournal pending{};
    pending.moves.push_back(
        tfm::file::RenameJournalEntry{"/tui_rec_lib/orig.mkv", "/tui_rec_lib/renamed.mkv"});
    const std::string jPath{tfm::file::RenameJournalStore::defaultPath("/tui_rec/data")};
    ASSERT_EQ(tfm::file::RenameJournalStore::save(fs, jPath, pending), tfm::file::FileError::Ok);

    tfm::media::LibraryWorkspace ws{fs, "/tui_rec"};
    // Construct TuiApp directly: must detect pending journal on startup.
    ParityMockTerminal term{};
    term.keys.push_back(KeyEvent{KeyKind::Char, 'D'}); // Open Doctor modal
    term.keys.push_back(KeyEvent{KeyKind::Char, 'r'}); // Rollback journal
    term.keys.push_back(KeyEvent{KeyKind::Char, 'c'}); // Clean orphan temp files
    term.keys.push_back(KeyEvent{KeyKind::Escape, '\0'});
    term.keys.push_back(KeyEvent{KeyKind::Char, 'q'});

    TuiApp app{term, TuiState{}, &ws};
    app.setFileSystem(&fs);
    EXPECT_TRUE(app.state().pendingRenameJournal);
    EXPECT_NE(app.state().statusText.find("Pending rename journal"), std::string::npos);

    EXPECT_EQ(app.run(64U), 0);
    EXPECT_FALSE(app.state().pendingRenameJournal);
    EXPECT_TRUE(fs.exists("/tui_rec_lib/orig.mkv"));
    EXPECT_FALSE(fs.exists("/tui_rec_lib/renamed.mkv"));
    EXPECT_FALSE(fs.exists(jPath));
    EXPECT_FALSE(fs.exists("/tui_rec/data/.tfm-tmp-888888-1"));
}

TEST(TestTuiParity, MovieSetsAndApiServerLifecycle) {
    tfm::tui::TuiState state{};
    tfm::tui::TuiActionContext ctx{};

    // Missing workspace reports cleanly.
    tfm::tui::TuiActions::listMovieSets(state, ctx);
    EXPECT_EQ(state.statusText, "Movie sets unavailable");

    // Empty apiKey fails closed.
    tfm::media::HttpServerConfig cfg{};
    cfg.host = "127.0.0.1";
    cfg.port = 0U;
    EXPECT_FALSE(tfm::tui::TuiActions::startApiServer(state, ctx, cfg, ""));
    EXPECT_EQ(ctx.apiServer, nullptr);

    // Valid apiKey starts on ephemeral port and stops cleanly.
    ASSERT_TRUE(tfm::tui::TuiActions::startApiServer(state, ctx, cfg, "tui-secret"));
    ASSERT_NE(ctx.apiServer, nullptr);
    EXPECT_TRUE(ctx.apiServer->isRunning());
    EXPECT_GT(ctx.apiServer->boundPort(), 0U);
    tfm::tui::TuiActions::stopApiServer(state, ctx);
    EXPECT_EQ(ctx.apiServer, nullptr);
}

TEST(TestTuiParity, HotkeysMAndSDispatchWithoutCollidingWithLowercase) {
    // 'M' opens MovieSets modal; Esc closes it; lowercase 'm' on Duplicates stays ScanMediaDups.
    tfm::tui::TuiState st{};
    st.activeTab = tfm::tui::TuiTab::Duplicates;
    tfm::tui::TuiController::handleKey(st, KeyEvent{KeyKind::Char, 'M'});
    EXPECT_EQ(st.modal, tfm::tui::TuiModalKind::MovieSets);
    EXPECT_EQ(st.pendingAction, tfm::tui::TuiPendingAction::ListMovieSets);
    st.pendingAction = tfm::tui::TuiPendingAction::None;
    tfm::tui::TuiController::handleKey(st, KeyEvent{KeyKind::Escape, '\0'});
    EXPECT_EQ(st.modal, tfm::tui::TuiModalKind::None);

    tfm::tui::TuiController::handleKey(st, KeyEvent{KeyKind::Char, 'm'});
    EXPECT_EQ(st.pendingAction, tfm::tui::TuiPendingAction::ScanMediaDups);
    st.pendingAction = tfm::tui::TuiPendingAction::None;

    // 'S' triggers ToggleApiServer; lowercase 's' opens ScrapePicker.
    tfm::tui::TuiController::handleKey(st, KeyEvent{KeyKind::Char, 'S'});
    EXPECT_EQ(st.pendingAction, tfm::tui::TuiPendingAction::ToggleApiServer);
    EXPECT_EQ(st.modal, tfm::tui::TuiModalKind::None);
    st.pendingAction = tfm::tui::TuiPendingAction::None;

    tfm::tui::TuiController::handleKey(st, KeyEvent{KeyKind::Char, 's'});
    EXPECT_EQ(st.modal, tfm::tui::TuiModalKind::ScrapePicker);

    // End-to-end TuiApp fail-closed then valid API server toggle via 'S'.
    tfm::tui::TuiState failState{};
    failState.apiHost = "127.0.0.1";
    failState.apiPort = 0U;
    ParityMockTerminal failTerm{};
    failTerm.keys.push_back(KeyEvent{KeyKind::Char, 'S'});
    failTerm.keys.push_back(KeyEvent{KeyKind::Char, 'q'});
    TuiApp failApp{failTerm, failState, nullptr};
    EXPECT_EQ(failApp.run(16U), 0);
    EXPECT_FALSE(failApp.state().apiServerActive);

    tfm::tui::TuiState okState{};
    okState.apiHost = "127.0.0.1";
    okState.apiPort = 0U;
    okState.apiKey = "tui-hotkey-secret";
    ParityMockTerminal okTerm{};
    okTerm.keys.push_back(KeyEvent{KeyKind::Char, 'S'}); // start
    okTerm.keys.push_back(KeyEvent{KeyKind::Char, 'S'}); // stop
    okTerm.keys.push_back(KeyEvent{KeyKind::Char, 'q'});
    TuiApp okApp{okTerm, okState, nullptr};
    EXPECT_EQ(okApp.run(16U), 0);
    EXPECT_FALSE(okApp.state().apiServerActive);
}

TEST(TestTuiParity, ScraperSettingsCyclesPolicyLanguageAndRedactsProviderSummary) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/tui_cfg/data/scrapers"), tfm::file::FileError::Ok);
    const std::string_view cfgJson{
        R"({"version":1,"providerId":"tmdb","apiKey":"TOP_SECRET_KEY","baseUrl":"https://custom.api","timeoutMs":10000,"options":{}})"};
    std::vector<std::uint8_t> cfgBytes{};
    cfgBytes.reserve(cfgJson.size());
    for (const char ch : cfgJson) {
        cfgBytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    ASSERT_EQ(fs.writeAtomic("/tui_cfg/data/scrapers/tmdb.json", cfgBytes),
              tfm::file::FileError::Ok);

    tfm::media::LibraryWorkspace ws{fs, "/tui_cfg"};
    tfm::scraper::ScraperRegistry reg{};
    ASSERT_TRUE(reg.registerProvider(std::make_shared<ParityMockArtTrailerProvider>()));

    tfm::tui::TuiState st{};
    st.scrapeLanguage = "zz"; // unknown language resets to "en"

    tfm::tui::TuiActionContext ctx{};
    ctx.fs = &fs;
    ctx.workspace = &ws;
    ctx.registry = &reg;

    // Row 7 cycles overwritePolicy: KeepExisting -> OverwriteSelected -> ForceOverwrite -> KeepExisting.
    tfm::tui::TuiController::handleKey(st, KeyEvent{KeyKind::Char, 'c'});
    ASSERT_EQ(st.modal, tfm::tui::TuiModalKind::ScanSettings);
    ASSERT_EQ(st.modalLines.size(), 10U);
    st.modalIdx = 7U;
    tfm::tui::TuiController::handleKey(st, KeyEvent{KeyKind::Enter, '\0'});
    EXPECT_EQ(st.overwritePolicy, tfm::media::ScrapeOverwritePolicy::OverwriteSelected);
    tfm::tui::TuiActions::saveSettings(st, ctx);
    EXPECT_EQ(ws.moduleConfigs().movies.scrape.overwritePolicy,
              tfm::media::ScrapeOverwritePolicy::OverwriteSelected);

    tfm::tui::TuiController::handleKey(st, KeyEvent{KeyKind::Char, 'c'});
    st.modalIdx = 7U;
    tfm::tui::TuiController::handleKey(st, KeyEvent{KeyKind::Enter, '\0'});
    EXPECT_EQ(st.overwritePolicy, tfm::media::ScrapeOverwritePolicy::ForceOverwrite);

    tfm::tui::TuiController::handleKey(st, KeyEvent{KeyKind::Char, 'c'});
    st.modalIdx = 7U;
    tfm::tui::TuiController::handleKey(st, KeyEvent{KeyKind::Enter, '\0'});
    EXPECT_EQ(st.overwritePolicy, tfm::media::ScrapeOverwritePolicy::KeepExisting);

    // Row 8 cycles scrapeLanguage ("zz" -> "en" -> "de") and persists.
    tfm::tui::TuiController::handleKey(st, KeyEvent{KeyKind::Char, 'c'});
    st.modalIdx = 8U;
    tfm::tui::TuiController::handleKey(st, KeyEvent{KeyKind::Enter, '\0'});
    EXPECT_EQ(st.scrapeLanguage, "en");
    tfm::tui::TuiController::handleKey(st, KeyEvent{KeyKind::Char, 'c'});
    st.modalIdx = 8U;
    tfm::tui::TuiController::handleKey(st, KeyEvent{KeyKind::Enter, '\0'});
    EXPECT_EQ(st.scrapeLanguage, "de");
    tfm::tui::TuiActions::saveSettings(st, ctx);
    EXPECT_EQ(ws.moduleConfigs().movies.scrape.language, "de");

    // Row 9 triggers ShowScrapers and never leaks raw apiKey.
    tfm::tui::TuiController::handleKey(st, KeyEvent{KeyKind::Char, 'c'});
    st.modalIdx = 9U;
    tfm::tui::TuiController::handleKey(st, KeyEvent{KeyKind::Enter, '\0'});
    EXPECT_EQ(st.pendingAction, tfm::tui::TuiPendingAction::ShowScrapers);
    tfm::tui::TuiActions::showScraperCfg(st, ctx);
    EXPECT_EQ(st.modal, tfm::tui::TuiModalKind::Doctor);
    ASSERT_EQ(st.modalLines.size(), 1U);
    EXPECT_EQ(st.modalLines[0].find("TOP_SECRET_KEY"), std::string::npos);
    EXPECT_NE(st.modalLines[0].find("apiKey=<SET>"), std::string::npos);
    EXPECT_NE(st.modalLines[0].find("https://custom.api"), std::string::npos);

    // Missing registry fails gracefully without crashing.
    tfm::tui::TuiActionContext emptyCtx{};
    tfm::tui::TuiActions::showScraperCfg(st, emptyCtx);
    EXPECT_NE(st.statusText.find("unavailable"), std::string::npos);
}

TEST(TestTuiParity, RunScraperDoctorRedactsSecretsAndHandlesErrors) {
    struct LocalOkHttp final : tfm::scraper::IHttpClient {
        [[nodiscard]] bool get(const tfm::scraper::HttpRequest&,
                               tfm::scraper::HttpResponse& out) override {
            out = tfm::scraper::HttpResponse{};
            out.statusCode = 200U;
            out.body = R"({"results":[]})";
            return true;
        }
    };

    tfm::test::MockFileSystem fs{};
    tfm::media::LibraryWorkspace ws{fs, "/tui_doc_cfg"};
    tfm::tui::TuiState st{};
    tfm::tui::TuiActionContext ctx{};
    ctx.fs = &fs;
    ctx.workspace = &ws;

    // Missing registry fails gracefully.
    tfm::tui::TuiActions::runScraperDoctor(st, ctx);
    EXPECT_NE(st.statusText.find("unavailable"), std::string::npos);

    LocalOkHttp http{};
    tfm::scraper::ScraperRegistry reg{};
    reg.registerBuiltins(http);
    ctx.registry = &reg;

    // Unknown provider handled cleanly.
    tfm::tui::TuiActions::runScraperDoctor(st, ctx, "does_not_exist");
    EXPECT_NE(st.statusText.find("Unknown"), std::string::npos);

    // Save secret apiKey and probe without HTTP client -> no_http_client, zero leak.
    const auto tmdb{reg.findById("tmdb")};
    ASSERT_NE(tmdb, nullptr);
    const tfm::scraper::ScraperConfigStore store{ws.dataDir() + "/scrapers"};
    tfm::scraper::ScraperConfig cfg{
        tfm::scraper::ScraperConfigStore::defaultsFor("tmdb", tmdb->configSchema())};
    cfg.apiKey = tfm::scraper::ApiKey{"TUI_TOP_SECRET_123"};
    ASSERT_EQ(store.save(fs, tmdb->configSchema(), cfg), tfm::file::FileError::Ok);

    tfm::tui::TuiActions::runScraperDoctor(st, ctx, "tmdb");
    ASSERT_EQ(st.modalLines.size(), 1U);
    EXPECT_NE(st.modalLines[0].find("no_http_client"), std::string::npos);
    EXPECT_EQ(st.modalLines[0].find("TUI_TOP_SECRET_123"), std::string::npos);

    // With HTTP client -> ok, zero leak.
    ctx.http = &http;
    tfm::tui::TuiActions::runScraperDoctor(st, ctx, "tmdb");
    ASSERT_EQ(st.modalLines.size(), 1U);
    EXPECT_NE(st.modalLines[0].find("tmdb | ok |"), std::string::npos);
    EXPECT_NE(st.modalLines[0].find("key=set"), std::string::npos);
    EXPECT_EQ(st.modalLines[0].find("TUI_TOP_SECRET_123"), std::string::npos);

    // Empty providerId checks all 32 registered providers.
    tfm::tui::TuiActions::runScraperDoctor(st, ctx);
    EXPECT_EQ(st.modalLines.size(), 32U);
}

} // namespace
