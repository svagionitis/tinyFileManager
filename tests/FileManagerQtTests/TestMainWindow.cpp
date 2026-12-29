/// @file TestMainWindow.cpp
/// @brief MainWindow, dialog, context-menu, and UI integration tests.
#include <QAbstractItemView>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QFile>
#include <QIODevice>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QPushButton>
#include <QSet>
#include <QShortcut>
#include <QSignalSpy>
#include <QStandardItemModel>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QTabWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QToolBar>
#include <QToolButton>
#include <QWidget>
#include <QWidgetAction>

#include "BadgeDelegate.h"
#include "EditorDelegates.h"
#include "IconFactory.h"
#include "MediaFilesModel.h"
#include "MovieTableModel.h"
#include "MusicTableModel.h"
#include "NullHttpClient.h"
#include "ScraperSettingsDialog.h"
#include "StorageMapWidget.h"
#include "TestQtHelpers.h"
#include "ThemePalette.h"
#include "TvShowTableModel.h"
#include "UiMotion.h"

#include <cmath>
#include <limits>

#include <cstdint>

#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {

using tfm::qt_test::ArtworkCache;
using tfm::qt_test::ConflictPolicy;
using tfm::qt_test::FileManagerController;
using tfm::qt_test::MainWindow;
using tfm::qt_test::MockFileSystem;
using tfm::qt_test::QtMockMetaScraper;
using tfm::qt_test::SyncVariant;
using tfm::qt_test::toBytes;

TEST(TestFileManagerQt, MainWindowSwitchesPagesAndFiltersOffscreen) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};

    EXPECT_EQ(win.currentPage(), 0);
    win.selectPage(1);
    EXPECT_EQ(win.currentPage(), 1);
    win.selectPage(2);
    EXPECT_EQ(win.currentPage(), 2);
    win.selectPage(3);
    EXPECT_EQ(win.currentPage(), 3);
    win.setFilterText(QStringLiteral("matrix"));
    EXPECT_TRUE(win.applyDarkTheme());
    ASSERT_NE(win.trafficInspector(), nullptr);

    // Verify secret redaction and bounded ring-buffer cap.
    tfm::gui::TrafficInspectorWidget inspector{2U};
    inspector.appendEvent("HTTP", "GET /search?api_key=SECRET123&q=matrix");
    EXPECT_EQ(inspector.latestEntry().find("SECRET123"), std::string::npos);
    EXPECT_NE(inspector.latestEntry().find("[REDACTED]"), std::string::npos);

    inspector.appendEvent("HTTP", "Authorization: Bearer TOPSECRET");
    EXPECT_EQ(inspector.latestEntry().find("TOPSECRET"), std::string::npos);

    inspector.appendEvent("MQTT", "PUBLISH tfm/v1/lib/manifest/nodeA");
    EXPECT_EQ(inspector.entryCount(), 2U);

    // Verify multi-source scanning and clickable bottom progress bar + popup.
    ASSERT_EQ(fs.createDirs("/srcA"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/srcB"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/srcA/one.mkv", toBytes("1")), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/srcB/two.mkv", toBytes("2")), tfm::file::FileError::Ok);

    EXPECT_TRUE(ctrl.addDataSource(QStringLiteral("/srcA"), tfm::media::DataSourceKind::Movies));
    EXPECT_TRUE(ctrl.addDataSource(QStringLiteral("/srcB"), tfm::media::DataSourceKind::Movies));
    EXPECT_EQ(ctrl.dataSourceModel()->rowCount(), 2);

    QEventLoop scanLoop{};
    int scansDone{0};
    QObject::connect(&ctrl, &FileManagerController::scanCompleted, &scanLoop,
                     [&scansDone, &scanLoop](int) {
                         ++scansDone;
                         if (scansDone >= 2) {
                             scanLoop.quit();
                         }
                     });
    QTimer::singleShot(3000, &scanLoop, &QEventLoop::quit);
    ctrl.scanAllSources();
    scanLoop.exec();

    EXPECT_EQ(ctrl.fileModel()->rowCount(), 2);
    EXPECT_EQ(ctrl.movieModel()->rowCount(), 2);
    ctrl.selectMovie(0);
    EXPECT_GE(ctrl.mediaFilesModel()->rowCount(), 1);
    ASSERT_NE(win.taskProgressBar(), nullptr);
    win.taskProgressBar()->updateStatus(2, 50, QStringLiteral("Scan /srcA: /srcA/one.mkv [1/2]"));
    EXPECT_NE(win.taskProgressBar()->labelText().indexOf(QStringLiteral("/srcA/one.mkv")), -1);
    EXPECT_NE(win.taskProgressBar()->labelText().indexOf(QStringLiteral("[1/2]")), -1);
    EXPECT_NE(win.taskProgressBar()->labelText().indexOf(QStringLiteral("2 jobs remaining")), -1);

    // Single active job omits ambiguous "(1 remaining)" and shows item progress cleanly.
    win.taskProgressBar()->updateStatus(1, 25, QStringLiteral("Scan /srcA: Probing: one.mkv [12/48]"));
    EXPECT_EQ(win.taskProgressBar()->labelText().indexOf(QStringLiteral("remaining")), -1);
    EXPECT_NE(win.taskProgressBar()->labelText().indexOf(QStringLiteral("[12/48]")), -1);

    win.taskProgressBar()->updateStatus(0, 100, QStringLiteral("Idle"));
    EXPECT_EQ(win.taskProgressBar()->labelText(), QStringLiteral("Jobs: Idle"));
    win.toggleTaskPopup();
    win.toggleTaskPopup();

    // Verify TaskListModel headline includes active subtask and [completed/total] when total > 1.
    tfm::qt::TaskListModel taskModel{};
    tfm::file::TaskInfo runningTask{};
    runningTask.id = 1U;
    runningTask.name = "Scan /movies";
    runningTask.subtask = "/movies/Matrix/Matrix.mkv";
    runningTask.completed = 50U;
    runningTask.total = 100U;
    runningTask.state = tfm::file::TaskState::Running;
    taskModel.setTasks({runningTask});
    EXPECT_NE(taskModel.headlineText().indexOf(QStringLiteral("/movies/Matrix/Matrix.mkv")), -1);
    EXPECT_NE(taskModel.headlineText().indexOf(QStringLiteral("[50/100]")), -1);
    EXPECT_EQ(taskModel.data(taskModel.index(0, tfm::qt::TaskListModel::kColProgress)).toString(),
              QStringLiteral("50% (50/100)"));

    // Single-unit task (total <= 1) omits redundant [0/1] suffix.
    runningTask.completed = 0U;
    runningTask.total = 1U;
    taskModel.setTasks({runningTask});
    EXPECT_EQ(taskModel.headlineText().indexOf(QStringLiteral("[0/1]")), -1);

    // Verify client-side ScanSettingsDialog updates and persists ScanSettings.
    ASSERT_EQ(fs.createDirs("/cfg"), tfm::file::FileError::Ok);
    ctrl.setSettingsPath(QStringLiteral("/cfg/scan_settings.cfg"));
    tfm::gui::ScanSettingsDialog dlg{ctrl};
    tfm::file::ScanSettings custom{};
    custom.concurrencyMode = tfm::file::ConcurrencyMode::Fixed;
    custom.fixedParallelOps = 6U;
    custom.compareVariant = tfm::file::CompareVariant::FileContent;
    custom.mtimeToleranceMs = 500;
    dlg.loadFromSettings(custom);
    dlg.applyAndAccept();

    EXPECT_EQ(ctrl.scanSettings().concurrencyMode, tfm::file::ConcurrencyMode::Fixed);
    EXPECT_EQ(ctrl.scanSettings().fixedParallelOps, 6U);
    EXPECT_EQ(ctrl.scanSettings().compareVariant, tfm::file::CompareVariant::FileContent);
    EXPECT_EQ(ctrl.scanSettings().mtimeToleranceMs, 500);
    EXPECT_TRUE(fs.exists("/cfg/scan_settings.cfg"));
}


TEST(FileManagerQtTests, InteractiveScrapeMatchControllerAndDialog) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    ctrl.setDataDir(QStringLiteral(""));

    // Seed one local movie with existing title & file link.
    tfm::media::Movie local{};
    local.id = tfm::media::MediaId{5U};
    local.title = "Inception (Local)";
    local.watched = true;
    tfm::media::MediaFile mf{};
    mf.relativePath = "Inception/inception.mkv";
    local.files.push_back(mf);
    ctrl.movieModel()->setMovies({local});

    // Without registry, search degrades cleanly.
    QSignalSpy errSpy{&ctrl, &FileManagerController::scrapeSearchCompleted};
    ctrl.searchScrapeMatches(QStringLiteral("all"), tfm::scraper::ScraperMediaKind::Movie,
                             QStringLiteral("Inception"));
    ASSERT_EQ(errSpy.count(), 1);
    EXPECT_EQ(errSpy.at(0).at(0).toInt(), 0);

    // Inject mock ScraperRegistry and run dialog end-to-end.
    tfm::scraper::ScraperRegistry reg{};
    ASSERT_TRUE(reg.registerProvider(std::make_shared<QtMockMetaScraper>()));
    ctrl.setScraperRegistry(&reg);
    EXPECT_TRUE(ctrl.availableScrapers(tfm::scraper::ScraperMediaKind::Movie)
                    .contains(QStringLiteral("tmdb")));

    tfm::gui::ScrapeMatchDialog dlg{ctrl, tfm::scraper::ScraperMediaKind::Movie, 0};
    QSignalSpy searchSpy{&ctrl, &FileManagerController::scrapeSearchCompleted};
    QEventLoop loop{};
    QObject::connect(&ctrl, &FileManagerController::scrapeSearchCompleted,
                     &loop, &QEventLoop::quit);
    QTimer::singleShot(3000, &loop, &QEventLoop::quit);
    dlg.triggerSearch();
    if (searchSpy.count() == 0) {
        loop.exec();
    }
    QCoreApplication::processEvents();

    ASSERT_EQ(searchSpy.count(), 1);
    EXPECT_EQ(ctrl.scrapeCandidateModel()->rowCount(), 1);
    EXPECT_EQ(ctrl.scrapeCandidateModel()->candidateAt(-1), nullptr);
    EXPECT_EQ(ctrl.scrapeCandidateModel()->candidateAt(99), nullptr);

    ASSERT_TRUE(dlg.selectCandidate(0));
    EXPECT_EQ(dlg.selectedCandidateRow(), 0);
    EXPECT_FALSE(dlg.candidateOverviewText().isEmpty());
    EXPECT_EQ(dlg.fieldRowCount(), 15);

    // Uncheck title so local title is preserved, keep plot/tagline/genres, and apply.
    dlg.setFieldChecked(QStringLiteral("title"), false);
    dlg.setOverwriteMode(tfm::scraper::OverwriteMode::OverwriteAll);
    EXPECT_FALSE(dlg.fieldMask().title);
    EXPECT_TRUE(dlg.fieldMask().plot);

    const int updated{dlg.applySelection()};
    EXPECT_GE(updated, 4);

    const tfm::media::Movie* after{ctrl.movieModel()->movieAt(0)};
    ASSERT_NE(after, nullptr);
    EXPECT_EQ(after->title, "Inception (Local)");
    EXPECT_EQ(after->plot, "A thief steals corporate secrets through dream-sharing.");
    EXPECT_TRUE(after->watched);
    ASSERT_EQ(after->files.size(), 1U);
    EXPECT_EQ(after->files[0U].relativePath, "Inception/inception.mkv");
}


TEST(FileManagerQtTests, GuiParityDialogsAutoWatchRenameNfoAndDiagnostics) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/ren_root"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/ren_root/old_clip.mkv", {1U, 2U, 3U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/nfo_root"), tfm::file::FileError::Ok);

    FileManagerController ctrl{fs};
    ctrl.setDataDir(QStringLiteral(""));
    ASSERT_TRUE(ctrl.addDataSource(QStringLiteral("/nfo_root"), tfm::media::DataSourceKind::Movies));

    // 1. ScanSettingsDialog Auto-Watch checkbox & debounce round-trip.
    {
        tfm::gui::ScanSettingsDialog dlg{ctrl};
        EXPECT_FALSE(dlg.autoWatchEnabled());
        EXPECT_EQ(dlg.autoWatchDebounceMs(), 3000U);
        dlg.setAutoWatchOptions(true, 1500U);
        EXPECT_TRUE(dlg.autoWatchEnabled());
        EXPECT_EQ(dlg.autoWatchDebounceMs(), 1500U);
        dlg.resetDefaults();
        EXPECT_FALSE(dlg.autoWatchEnabled());
        EXPECT_EQ(dlg.autoWatchDebounceMs(), 3000U);
    }

    // 2. RenamePreviewDialog live diff & apply.
    {
        tfm::gui::RenamePreviewDialog renDlg{
            ctrl, QStringLiteral("/ren_root"), QStringLiteral("Dune"), 2021};
        EXPECT_NE(renDlg.previewText().toStdString().find("Dune (2021).mkv"), std::string::npos);
        EXPECT_EQ(renDlg.applyRename(), 1);
        EXPECT_TRUE(fs.exists("/ren_root/Dune (2021).mkv"));
    }

    // 3. NfoToolsDialog dialect preview & atomic write.
    {
        tfm::media::Movie m{};
        m.title = "Dune";
        m.year = tfm::media::ReleaseYear::create(2021U);
        tfm::media::MediaFile mf{};
        mf.relativePath = "Dune (2021).mkv";
        m.files.push_back(mf);
        ctrl.movieModel()->setMovies({m});

        tfm::gui::NfoToolsDialog nfoDlg{ctrl, 0};
        EXPECT_NE(nfoDlg.previewXml().toStdString().find("<movie>"), std::string::npos);
        nfoDlg.setDialect(tfm::media::NfoDialect::Jellyfin);
        EXPECT_EQ(nfoDlg.selectedDialect(), tfm::media::NfoDialect::Jellyfin);
        EXPECT_NE(nfoDlg.previewXml().toStdString().find("<lockdata>"), std::string::npos);
        EXPECT_TRUE(nfoDlg.writeNfo());
        EXPECT_TRUE(fs.exists("/nfo_root/Dune (2021).nfo"));
    }

    // 4. DiagnosticsDialog (`doctor`) displays all 4 external tool checks.
    {
        tfm::gui::DiagnosticsDialog diagDlg{ctrl};
        const std::string rep{diagDlg.reportText().toStdString()};
        EXPECT_NE(rep.find("ffmpeg"), std::string::npos);
        EXPECT_NE(rep.find("gst-launch-1.0"), std::string::npos);
        EXPECT_NE(rep.find("whisper-cli"), std::string::npos);
        EXPECT_NE(rep.find("yt-dlp"), std::string::npos);
    }
}


TEST(FileManagerQtTest, ContextMenusColumnCustomizationAndFilterPresets) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    ctrl.setDataDir(QStringLiteral("/ui_cfg"));
    MainWindow win{ctrl};

    // 1. Row context menus have page-appropriate actions for pages 0..3 and empty for non-table pages.
    {
        auto menuFiles{win.buildRowContextMenu(0)};
        ASSERT_NE(menuFiles, nullptr);
        EXPECT_GE(menuFiles->actions().size(), 3);

        auto menuMovies{win.buildRowContextMenu(1)};
        ASSERT_NE(menuMovies, nullptr);
        bool hasScrape{false};
        bool hasReprobe{false};
        for (QAction* act : menuMovies->actions()) {
            if (act->text().contains(QStringLiteral("Scrape"))) {
                hasScrape = true;
            }
            if (act->text().contains(QStringLiteral("Re-probe"))) {
                hasReprobe = true;
            }
        }
        EXPECT_TRUE(hasScrape);
        EXPECT_TRUE(hasReprobe);

        auto menuShows{win.buildRowContextMenu(2)};
        ASSERT_NE(menuShows, nullptr);
        EXPECT_GE(menuShows->actions().size(), 4);

        auto menuMusic{win.buildRowContextMenu(3)};
        ASSERT_NE(menuMusic, nullptr);
        EXPECT_GE(menuMusic->actions().size(), 4);

        auto menuMap{win.buildRowContextMenu(6)};
        ASSERT_NE(menuMap, nullptr);
        EXPECT_TRUE(menuMap->isEmpty());
    }

    // 2. Column visibility, last-visible-column guard, persistence across reload, and reset.
    QTableView* movieView{win.tableViewForKey(QStringLiteral("movies"))};
    ASSERT_NE(movieView, nullptr);
    const int colCount{movieView->model()->columnCount()};
    ASSERT_GE(colCount, 2);

    // Hide all columns except column 0 via header menu actions.
    {
        auto hdrMenu{win.buildHeaderMenu(movieView, QStringLiteral("movies"))};
        ASSERT_NE(hdrMenu, nullptr);
        const QList<QAction*> acts{hdrMenu->actions()};
        ASSERT_GE(acts.size(), colCount + 2);
        for (int c{1}; c < colCount; ++c) {
            acts[c]->setChecked(false);
        }
        EXPECT_FALSE(movieView->isColumnHidden(0));
        EXPECT_TRUE(movieView->isColumnHidden(1));
    }

    // Rebuilding header menu with only 1 visible column must disable hiding column 0.
    {
        auto hdrMenu{win.buildHeaderMenu(movieView, QStringLiteral("movies"))};
        ASSERT_NE(hdrMenu, nullptr);
        EXPECT_FALSE(hdrMenu->actions()[0]->isEnabled());
        EXPECT_TRUE(hdrMenu->actions()[0]->isChecked());
    }

    // Persisted ui_prefs.json survives into a fresh controller + MainWindow instance.
    EXPECT_TRUE(fs.exists("/ui_cfg/ui_prefs.json"));
    {
        FileManagerController ctrl2{fs};
        ctrl2.setDataDir(QStringLiteral("/ui_cfg"));
        MainWindow win2{ctrl2};
        QTableView* movieView2{win2.tableViewForKey(QStringLiteral("movies"))};
        ASSERT_NE(movieView2, nullptr);
        EXPECT_FALSE(movieView2->isColumnHidden(0));
        EXPECT_TRUE(movieView2->isColumnHidden(1));

        // Reset restores all columns visible and removes saved table layout.
        win2.resetTableColumns(movieView2, QStringLiteral("movies"));
        EXPECT_FALSE(movieView2->isColumnHidden(0));
        EXPECT_FALSE(movieView2->isColumnHidden(1));
        EXPECT_FALSE(ctrl2.tableLayout(QStringLiteral("movies")).has_value());
    }

    // 3. Saved filter presets round-trip through controller, ui_prefs.json, and FacetFilterBar.
    tfm::media::MediaFilterCriteria crit{};
    crit.hasNfo = tfm::media::TriFilter::OnlyNo;
    crit.watched = tfm::media::TriFilter::OnlyNo;
    crit.resolution = tfm::media::ResolutionFilter::Uhd4K;
    crit.videoCodec = "HEVC";
    crit.minYear = 2010U;
    crit.maxYear = 2025U;

    EXPECT_TRUE(ctrl.saveFilterPreset(QStringLiteral("4K Unwatched"), crit));
    EXPECT_TRUE(ctrl.filterPresetNames().contains(QStringLiteral("4K Unwatched")));

    tfm::media::MediaFilterCriteria loaded{};
    EXPECT_TRUE(ctrl.loadFilterPreset(QStringLiteral("4K Unwatched"), loaded));
    EXPECT_EQ(loaded.hasNfo, tfm::media::TriFilter::OnlyNo);
    EXPECT_EQ(loaded.watched, tfm::media::TriFilter::OnlyNo);
    EXPECT_EQ(loaded.resolution, tfm::media::ResolutionFilter::Uhd4K);
    EXPECT_EQ(loaded.videoCodec, "HEVC");
    EXPECT_EQ(loaded.minYear, 2010U);
    EXPECT_EQ(loaded.maxYear, 2025U);

    // FacetFilterBar::applyCriteria() updates controls and emits criteriaChanged once.
    tfm::gui::FacetFilterBar* bar{win.facetFilterBar()};
    ASSERT_NE(bar, nullptr);
    QSignalSpy critSpy{bar, &tfm::gui::FacetFilterBar::criteriaChanged};
    bar->applyCriteria(loaded);
    EXPECT_EQ(critSpy.count(), 1);
    const tfm::media::MediaFilterCriteria applied{bar->currentCriteria()};
    EXPECT_EQ(applied.hasNfo, tfm::media::TriFilter::OnlyNo);
    EXPECT_EQ(applied.resolution, tfm::media::ResolutionFilter::Uhd4K);
    EXPECT_EQ(applied.minYear, 2010U);

    // 4. Extended Facet Filters: dynamic options, auto-expand on preset load, and round-trip.
    tfm::media::MediaFilterCriteria extCrit{};
    extCrit.hasTrailer = tfm::media::TriFilter::OnlyNo;
    extCrit.genre = "Sci-Fi";
    extCrit.tag = "Must Watch";
    extCrit.certification = "PG-13";
    extCrit.studio = "Warner Bros.";
    extCrit.mediaSource = tfm::media::MediaSource::UhdBluRay;
    extCrit.dataSourceId = 7U;
    extCrit.movieSet = "The Matrix Collection";

    EXPECT_TRUE(ctrl.saveFilterPreset(QStringLiteral("Extended Preset"), extCrit));
    tfm::media::MediaFilterCriteria extLoaded{};
    ASSERT_TRUE(ctrl.loadFilterPreset(QStringLiteral("Extended Preset"), extLoaded));

    bar->setExtendedVisible(false);
    EXPECT_FALSE(bar->isExtendedVisible());
    QSignalSpy extSpy{bar, &tfm::gui::FacetFilterBar::criteriaChanged};
    bar->applyCriteria(extLoaded);
    EXPECT_EQ(extSpy.count(), 1);
    EXPECT_TRUE(bar->isExtendedVisible());

    const tfm::media::MediaFilterCriteria extApplied{bar->currentCriteria()};
    EXPECT_EQ(extApplied.hasTrailer, tfm::media::TriFilter::OnlyNo);
    EXPECT_EQ(extApplied.genre, "Sci-Fi");
    EXPECT_EQ(extApplied.tag, "Must Watch");
    EXPECT_EQ(extApplied.certification, "PG-13");
    EXPECT_EQ(extApplied.studio, "Warner Bros.");
    EXPECT_EQ(extApplied.mediaSource, tfm::media::MediaSource::UhdBluRay);
    EXPECT_EQ(extApplied.dataSourceId, 7U);
    EXPECT_EQ(extApplied.movieSet, "The Matrix Collection");

    // Refreshing options preserves active selection without emitting criteriaChanged.
    tfm::media::MediaFacetOptions refreshOpts{};
    refreshOpts.genres = {"Action", "Sci-Fi"};
    refreshOpts.studios = {"A24", "Warner Bros."};
    bar->setFacetOptions(refreshOpts);
    EXPECT_EQ(extSpy.count(), 1);
    EXPECT_EQ(bar->currentCriteria().genre, "Sci-Fi");
    EXPECT_EQ(bar->currentCriteria().studio, "Warner Bros.");

    bar->clearFilters();
    EXPECT_TRUE(bar->currentCriteria().isDefault());

    EXPECT_TRUE(ctrl.deleteFilterPreset(QStringLiteral("Extended Preset")));
    EXPECT_TRUE(ctrl.deleteFilterPreset(QStringLiteral("4K Unwatched")));
    EXPECT_FALSE(ctrl.filterPresetNames().contains(QStringLiteral("4K Unwatched")));
}


TEST(FileManagerQtTest, TraktAuthAndBidirectionalSyncControllerAndDialog) {
    struct StubTraktHttp final : public tfm::scraper::IHttpClient {
        bool get(const tfm::scraper::HttpRequest& req, tfm::scraper::HttpResponse& out) override {
            if (req.url.find("/sync/watched/movies") != std::string::npos) {
                out = tfm::scraper::HttpResponse{
                    R"([{"plays":3,"movie":{"ids":{"imdb":"tt1160419"}}}])", 0U, 200U};
                return true;
            }
            out = tfm::scraper::HttpResponse{"[]", 0U, 200U};
            return true;
        }
        bool post(const tfm::scraper::HttpRequest& req,
                  std::string_view,
                  tfm::scraper::HttpResponse& out) override {
            if (req.url.find("/oauth/device/code") != std::string::npos) {
                out = tfm::scraper::HttpResponse{
                    R"({"device_code":"dev1","user_code":"CODE-1","verification_url":"https://trakt.tv/activate","expires_in":600,"interval":5})",
                    0U, 200U};
                return true;
            }
            if (req.url.find("/oauth/device/token") != std::string::npos ||
                req.url.find("/oauth/token") != std::string::npos) {
                out = tfm::scraper::HttpResponse{
                    R"({"access_token":"qt_tok_9999","refresh_token":"qt_ref","created_at":0,"expires_in":0})",
                    0U, 200U};
                return true;
            }
            out = tfm::scraper::HttpResponse{"{}", 0U, 200U};
            return true;
        }
    };

    MockFileSystem fs{};
    StubTraktHttp http{};
    FileManagerController ctrl{fs};
    ctrl.setHttpClient(&http);
    ctrl.setDataDir(QStringLiteral("/trakt_cfg"));
    EXPECT_FALSE(ctrl.isTraktAuthorized());

    tfm::scraper::TraktDeviceCode code{};
    QString err{};
    EXPECT_EQ(ctrl.requestTraktDeviceCode(QStringLiteral("cid"), QStringLiteral("csec"), code, err),
              tfm::scraper::TraktAuthStatus::Ok);
    EXPECT_EQ(code.userCode, "CODE-1");

    EXPECT_EQ(ctrl.pollTraktDeviceToken(QStringLiteral("dev1"), err),
              tfm::scraper::TraktAuthStatus::Ok);
    EXPECT_TRUE(ctrl.isTraktAuthorized());
    EXPECT_TRUE(fs.exists("/trakt_cfg/trakt_auth.json"));

    tfm::media::Movie m{};
    m.title = "Dune";
    m.externalIds.push_back(tfm::media::ExternalId{"tt1160419", tfm::media::ExternalProvider::Imdb, true});
    m.watched = false;
    ctrl.movieModel()->setMovies({m});

    tfm::gui::TraktSyncDialog dlg{ctrl};
    dlg.setDryRun(false);
    EXPECT_TRUE(dlg.executeSync());
    EXPECT_NE(dlg.reportText().toStdString().find("watched(pull=1"), std::string::npos);
    ASSERT_NE(ctrl.movieModel()->movieAt(0), nullptr);
    EXPECT_TRUE(ctrl.movieModel()->movieAt(0)->watched);
    EXPECT_EQ(ctrl.movieModel()->movieAt(0)->playCount, 3U);

    ctrl.disconnectTrakt();
    EXPECT_FALSE(ctrl.isTraktAuthorized());
    EXPECT_FALSE(fs.exists("/trakt_cfg/trakt_auth.json"));
}


TEST(FileManagerQtTest, PostProcessStoreDialogAndAfterNfoHook) {
    struct StubProcRunner final : public tfm::media::IProcessRunner {
        std::vector<std::vector<std::string>> calls{};
        tfm::media::DecodeError run(const std::vector<std::string>& argv,
                                    const tfm::media::ProcessPipeOpts&,
                                    const tfm::file::CancelToken&,
                                    std::vector<std::uint8_t>& outBytes) override {
            calls.push_back(argv);
            outBytes = toBytes("hook-ok");
            return tfm::media::DecodeError::Ok;
        }
    };

    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/pp_lib/Dune (2021)"), tfm::file::FileError::Ok);
    StubProcRunner runner{};
    FileManagerController ctrl{fs};
    ctrl.setProcessRunner(&runner);
    ctrl.setDataDir(QStringLiteral("/pp_cfg"));
    ASSERT_TRUE(ctrl.addDataSource(QStringLiteral("/pp_lib"), tfm::media::DataSourceKind::Movies));

    tfm::media::Movie m{};
    m.title = "Dune";
    m.year = tfm::media::ReleaseYear::create(2021U);
    tfm::media::MediaFile mf{};
    mf.relativePath = "Dune (2021)/Dune (2021).mkv";
    mf.kind = tfm::file::MediaFileKind::Video;
    m.files.push_back(mf);
    ctrl.movieModel()->setMovies({m});

    // Configure an AfterNfoWrite action via PostProcessDialog and persist to post_process.json.
    tfm::gui::PostProcessDialog dlg{ctrl, tfm::media::PostProcessScope::Movies, 0};
    tfm::media::PostProcessAction act{};
    act.name = "OnNfo";
    act.mode = tfm::media::PostProcessMode::DirectCommand;
    act.trigger = tfm::media::PostProcessTrigger::AfterNfoWrite;
    act.scope = tfm::media::PostProcessScope::Movies;
    act.command = "notify-tool";
    act.args = {"${title}", "${year}"};
    dlg.loadAction(act);
    EXPECT_TRUE(dlg.runSelected(true));  // Dry-run does not invoke runner.
    EXPECT_TRUE(runner.calls.empty());
    EXPECT_NE(dlg.outputText().toStdString().find("notify-tool"), std::string::npos);
    EXPECT_TRUE(fs.exists("/pp_cfg/post_process.json"));

    // Writing movie NFO automatically fires the AfterNfoWrite hook!
    EXPECT_TRUE(ctrl.writeMovieNfo(0, tfm::media::NfoDialect::Kodi));
    ASSERT_EQ(runner.calls.size(), 1U);
    ASSERT_EQ(runner.calls[0U].size(), 3U);
    EXPECT_EQ(runner.calls[0U][1U], "Dune");
    EXPECT_EQ(runner.calls[0U][2U], "2021");
}


TEST(FileManagerQtTest, StartupRecoveryBannerDiagnosticsAndTempSweep) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/qt_rec_cfg"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/qt_rec_lib"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/qt_rec_lib/new.mkv", toBytes("mkv")), tfm::file::FileError::Ok);

    // Seed an orphan temp file (5s old -> survives 1h startup sweep, removed by explicit clean).
    const auto nowMs{std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::system_clock::now().time_since_epoch())
                         .count()};
    fs.setClockMs(static_cast<std::int64_t>(nowMs) - 5000);
    ASSERT_EQ(fs.writeAtomic("/qt_rec_cfg/.tfm-tmp-777777-1", toBytes("orphan")),
              tfm::file::FileError::Ok);

    tfm::file::RenameJournal pending{};
    pending.moves.push_back(
        tfm::file::RenameJournalEntry{"/qt_rec_lib/orig.mkv", "/qt_rec_lib/new.mkv"});
    const std::string jPath{tfm::file::RenameJournalStore::defaultPath("/qt_rec_cfg")};
    ASSERT_EQ(tfm::file::RenameJournalStore::save(fs, jPath, pending), tfm::file::FileError::Ok);

    FileManagerController ctrl{fs};
    MainWindow win{ctrl};
    ASSERT_NE(win.recoveryBanner(), nullptr);
    EXPECT_TRUE(win.recoveryBanner()->isHidden());

    QSignalSpy detectedSpy{&ctrl, &FileManagerController::pendingJournalDetected};
    QSignalSpy changedSpy{&ctrl, &FileManagerController::pendingJournalChanged};
    ctrl.setDataDir(QStringLiteral("/qt_rec_cfg"));

    EXPECT_TRUE(ctrl.hasPendingRenameJournal());
    EXPECT_EQ(ctrl.pendingRenameJournalPath(), QString::fromStdString(jPath));
    EXPECT_EQ(detectedSpy.count(), 1);
    EXPECT_GE(changedSpy.count(), 1);
    EXPECT_FALSE(win.recoveryBanner()->isHidden());

    tfm::gui::DiagnosticsDialog diag{ctrl};
    EXPECT_TRUE(diag.reportText().contains(QStringLiteral("PENDING")));

    // Rollback clears journal, hides banner, and updates DiagnosticsDialog report.
    const QString summary{ctrl.recoverRenameJournal(tfm::file::JournalRecoveryMode::Rollback)};
    EXPECT_TRUE(summary.contains(QStringLiteral("reverted: 1")));
    EXPECT_FALSE(ctrl.hasPendingRenameJournal());
    EXPECT_TRUE(win.recoveryBanner()->isHidden());
    EXPECT_TRUE(fs.exists("/qt_rec_lib/orig.mkv"));
    EXPECT_FALSE(fs.exists("/qt_rec_lib/new.mkv"));

    diag.refreshReport();
    EXPECT_TRUE(diag.reportText().contains(QStringLiteral("OK (none)")));

    // Explicit temp cleanup sweeps remaining non-live-PID temp file.
    EXPECT_EQ(ctrl.cleanOrphanTempFiles(), 1);
    EXPECT_FALSE(fs.exists("/qt_rec_cfg/.tfm-tmp-777777-1"));
}


TEST(FileManagerQtTest, EntityEditDialogRoundTripValidationAndPersistence) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/ee_movies"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/ee_movies/Dune.mkv", toBytes("vid")), tfm::file::FileError::Ok);

    // 1. Movie 7-tab round-trip, cast reordering, extended artwork, and validation guards.
    tfm::media::Movie m{};
    m.id = tfm::media::MediaId{42U};
    m.sourceId = tfm::media::MediaId{7U};
    m.title = "Dune";
    m.originalTitle = "Dune";
    m.sortTitle = "Dune";
    m.tagline = "Beyond fear, destiny awaits.";
    m.plot = "Paul Atreides journeys to Arrakis.";
    m.setName = "Dune Collection";
    m.year = tfm::media::ReleaseYear::create(2021U);
    m.runtime = tfm::media::RuntimeSeconds::fromMinutes(155U);
    m.premiered = "2021-10-22";
    m.certification = "PG-13";
    m.edition = tfm::media::MediaEdition::Imax;
    m.mediaSource = tfm::media::MediaSource::UhdBluRay;
    m.directors = {"Denis Villeneuve"};
    m.writers = {"Jon Spaihts"};
    m.producers = {"Mary Parent"};
    m.studios = {"Warner Bros."};
    m.countries = {"USA"};
    m.spokenLanguages = {"English"};
    m.top250 = 100U;
    m.playCount = 3U;
    m.watched = true;
    m.note = "Reference Atmos mix";
    m.trailerUrl = "https://www.youtube.com/watch?v=8g18jFHCLXk";
    m.genres = {"Sci-Fi", "Adventure"};
    m.tags = {"4K"};
    m.cast = {{"Actor A", "Role A", ""}, {"Actor B", "Role B", ""}};
    m.artwork = {{"clearart.png", tfm::media::ArtworkKind::ClearArt}};
    m.externalIds = {{"tt1160419", tfm::media::ExternalProvider::Imdb, true}};
    m.ratings = {{"imdb", 1000U, tfm::media::RatingScore::create(8.0F), true}};
    tfm::media::MediaFile vf{};
    vf.relativePath = "Dune.mkv";
    vf.kind = tfm::file::MediaFileKind::Video;
    m.files.push_back(vf);

    tfm::gui::EntityEditDialog mDlg{m};
    ASSERT_NE(mDlg.tabWidget(), nullptr);
    EXPECT_EQ(mDlg.tabWidget()->count(), 7);
    mDlg.moveCastRow(0, 1);
    mDlg.addArtworkRow(tfm::media::ArtworkKind::KeyArt, QStringLiteral("keyart.jpg"));
    mDlg.setLockData(true);
    mDlg.setWriteNfo(true);

    QString err{};
    EXPECT_TRUE(mDlg.validateInput(err));
    const tfm::media::Movie builtM{mDlg.buildMovie()};
    EXPECT_EQ(builtM.title, "Dune");
    EXPECT_EQ(builtM.setName, "Dune Collection");
    EXPECT_EQ(builtM.edition, tfm::media::MediaEdition::Imax);
    EXPECT_EQ(builtM.mediaSource, tfm::media::MediaSource::UhdBluRay);
    EXPECT_EQ(builtM.top250, 100U);
    EXPECT_EQ(builtM.playCount, 3U);
    EXPECT_TRUE(builtM.lockData);
    EXPECT_TRUE(mDlg.writeNfoRequested());
    ASSERT_EQ(builtM.cast.size(), 2U);
    EXPECT_EQ(builtM.cast[0U].name, "Actor B");
    ASSERT_EQ(builtM.artwork.size(), 2U);
    EXPECT_EQ(builtM.artwork[0U].kind, tfm::media::ArtworkKind::ClearArt);
    EXPECT_EQ(builtM.artwork[1U].kind, tfm::media::ArtworkKind::KeyArt);

    // Validation rejections: empty title, bad ISO date, out-of-range year, unsafe trailer.
    mDlg.setTitleText(QStringLiteral("   "));
    EXPECT_FALSE(mDlg.validateInput(err));
    mDlg.setTitleText(QStringLiteral("Dune"));
    mDlg.setDateText(QStringLiteral("2021-13-45"));
    EXPECT_FALSE(mDlg.validateInput(err));
    mDlg.setDateText(QStringLiteral("2021-10-22"));
    mDlg.setYearValue(1700);
    EXPECT_FALSE(mDlg.validateInput(err));
    mDlg.setYearValue(2021);
    mDlg.setTrailerUrl(QStringLiteral("-evil-flag"));
    EXPECT_FALSE(mDlg.validateInput(err));
    mDlg.setTrailerUrl(QStringLiteral("plugin://plugin.video.youtube/play/?video_id=abc"));
    EXPECT_TRUE(mDlg.validateInput(err));

    // 2. Controller updateMovie() preserves immutable id/sourceId/files and writes NFO.
    FileManagerController ctrl{fs};
    ASSERT_TRUE(ctrl.addDataSource(QStringLiteral("/ee_movies"), tfm::media::DataSourceKind::Movies));
    ctrl.movieModel()->setMovies({m});

    tfm::media::Movie tamper{builtM};
    tamper.id = tfm::media::MediaId{999U};
    tamper.sourceId = tfm::media::MediaId{888U};
    tamper.files.clear();
    tamper.title = "Dune: Part One";
    EXPECT_FALSE(ctrl.updateMovie(-1, tamper));
    EXPECT_FALSE(ctrl.updateMovie(5, tamper));
    QSignalSpy updSpy{&ctrl, &FileManagerController::entityUpdated};
    ASSERT_TRUE(ctrl.updateMovie(0, tamper, true));
    EXPECT_EQ(updSpy.count(), 1);
    const tfm::media::Movie* savedM{ctrl.movieModel()->movieAt(0)};
    ASSERT_NE(savedM, nullptr);
    EXPECT_EQ(savedM->id.value(), 42U);
    EXPECT_EQ(savedM->sourceId.value(), 7U);
    EXPECT_EQ(savedM->files.size(), 1U);
    EXPECT_EQ(savedM->title, "Dune: Part One");
    EXPECT_TRUE(fs.exists("/ee_movies/Dune.nfo"));
    std::vector<std::uint8_t> nfoBytes{};
    ASSERT_EQ(fs.readBytes("/ee_movies/Dune.nfo", nfoBytes), tfm::file::FileError::Ok);
    const std::string nfoXml{reinterpret_cast<const char*>(nfoBytes.data()), nfoBytes.size()};
    EXPECT_NE(nfoXml.find("<lockdata>true</lockdata>"), std::string::npos);

    // 3. TvShow & Episode edit round-trip + out-of-range guards.
    tfm::media::TvShow show{};
    show.id = tfm::media::MediaId{11U};
    show.title = "Andor";
    show.status = "Continuing";
    tfm::media::Episode ep{};
    ep.id = tfm::media::MediaId{101U};
    ep.showId = show.id;
    ep.seasonNumber = 1U;
    ep.episodeNumber = 1U;
    ep.title = "Kassa";
    ep.aired = "2022-09-21";
    tfm::media::Season s1{};
    s1.seasonNumber = 1U;
    s1.episodes.push_back(ep);
    show.seasons.push_back(s1);
    ctrl.tvShowModel()->setShows({show});

    tfm::gui::EntityEditDialog sDlg{show};
    sDlg.setLockData(true);
    ASSERT_TRUE(ctrl.updateTvShow(0, sDlg.buildTvShow(), false));
    EXPECT_TRUE(ctrl.tvShowModel()->showAt(0)->lockData);
    EXPECT_EQ(ctrl.tvShowModel()->showAt(0)->seasons.size(), 1U);

    tfm::gui::EntityEditDialog eDlg{ep, QStringLiteral("Andor")};
    eDlg.setTitleText(QStringLiteral("Kassa (Edited)"));
    eDlg.setLockData(true);
    EXPECT_FALSE(ctrl.updateEpisode(0, 5, 0, eDlg.buildEpisode()));
    ASSERT_TRUE(ctrl.updateEpisode(0, 0, 0, eDlg.buildEpisode()));
    EXPECT_EQ(ctrl.tvShowModel()->showAt(0)->seasons[0U].episodes[0U].title, "Kassa (Edited)");
    EXPECT_TRUE(ctrl.tvShowModel()->showAt(0)->seasons[0U].episodes[0U].lockData);
}


TEST(FileManagerQtTest, ExtractedDialogsConstructAndHandleEdgeCases) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};

    // KodiRpcDialog and MediaServerDialog construct safely with default configs.
    tfm::gui::KodiRpcDialog kodiDlg{ctrl};
    EXPECT_EQ(kodiDlg.windowTitle(), QStringLiteral("Kodi JSON-RPC"));

    tfm::gui::MediaServerDialog serverDlg{ctrl};
    EXPECT_EQ(serverDlg.windowTitle(), QStringLiteral("Media Server Refresh"));

    // Out-of-range showRow must not crash MissingEpisodesDialog or EpisodeOrderDialog.
    tfm::gui::MissingEpisodesDialog emptyMissing{ctrl, 99};
    EXPECT_TRUE(emptyMissing.windowTitle().startsWith(QStringLiteral("Missing Episodes")));

    tfm::gui::EpisodeOrderDialog emptyOrder{ctrl, 99};
    EXPECT_TRUE(emptyOrder.windowTitle().startsWith(QStringLiteral("Episode Order Compare")));

    // Valid show populates window title with show name.
    tfm::media::TvShow show{};
    show.title = "Andor";
    tfm::media::Season s1{};
    s1.seasonNumber = 1U;
    tfm::media::Episode e1{};
    e1.seasonNumber = 1U;
    e1.episodeNumber = 1U;
    e1.title = "Kassa";
    s1.episodes.push_back(e1);
    show.seasons.push_back(s1);
    ctrl.tvShowModel()->setShows({show});

    tfm::gui::MissingEpisodesDialog validMissing{ctrl, 0};
    EXPECT_EQ(validMissing.windowTitle(), QStringLiteral("Missing Episodes - Andor"));

    tfm::gui::EpisodeOrderDialog validOrder{ctrl, 0};
    EXPECT_EQ(validOrder.windowTitle(), QStringLiteral("Episode Order Compare - Andor"));
}


TEST(FileManagerQtTest, ScanSettingsDialogApiServerControlsAndFailClosed) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    tfm::gui::ScanSettingsDialog dlg{ctrl};

    // Safe defaults: disabled, loopback, port 7878, empty key.
    EXPECT_FALSE(dlg.apiEnabled());
    EXPECT_EQ(dlg.apiHost(), QStringLiteral("127.0.0.1"));
    EXPECT_EQ(dlg.apiPort(), 7878U);
    EXPECT_TRUE(dlg.apiKey().isEmpty());

    // Fail-closed when enabled with empty API key.
    dlg.setApiOptions(true, QStringLiteral("127.0.0.1"), 0U, QString{});
    dlg.applyAndAccept();
    EXPECT_FALSE(ctrl.isApiServerRunning());

    // Starts on ephemeral port with valid API key.
    dlg.setApiOptions(true, QStringLiteral("127.0.0.1"), 0U, QStringLiteral("gui-secret"));
    dlg.applyAndAccept();
    EXPECT_TRUE(ctrl.isApiServerRunning());
    EXPECT_GT(ctrl.apiServerPort(), 0U);

    // Stops cleanly when disabled.
    dlg.setApiOptions(false, QStringLiteral("127.0.0.1"), 0U, QStringLiteral("gui-secret"));
    dlg.applyAndAccept();
    EXPECT_FALSE(ctrl.isApiServerRunning());

    // Reset restores defaults.
    dlg.setApiOptions(true, QStringLiteral("::1"), 9090U, QStringLiteral("temp"));
    dlg.resetDefaults();
    EXPECT_FALSE(dlg.apiEnabled());
    EXPECT_EQ(dlg.apiHost(), QStringLiteral("127.0.0.1"));
    EXPECT_EQ(dlg.apiPort(), 7878U);
    EXPECT_TRUE(dlg.apiKey().isEmpty());
}

TEST(FileManagerQtTest, DarkThemeAppliesFusionPaletteAndLeanQss) {
    ASSERT_NE(qApp, nullptr);

    const QPalette pal{tfm::gui::makeDarkPalette()};
    EXPECT_EQ(pal.color(QPalette::Window), QColor{QStringLiteral("#1a1c1e")});
    EXPECT_EQ(pal.color(QPalette::Base), QColor{QStringLiteral("#202327")});
    EXPECT_EQ(pal.color(QPalette::Highlight), QColor{QStringLiteral("#2b5b84")});
    EXPECT_EQ(pal.color(QPalette::Disabled, QPalette::WindowText),
              QColor{QStringLiteral("#6b7280")});
    EXPECT_NE(pal.color(QPalette::Active, QPalette::WindowText),
              pal.color(QPalette::Disabled, QPalette::WindowText));

    ASSERT_TRUE(tfm::gui::applyDarkTheme(*qApp));
    ASSERT_NE(qApp->style(), nullptr);
    // setStyleSheet wraps Fusion in QStyleSheetStyle (empty objectName), so check class/name.
    const QString styleName{qApp->style()->name()};
    EXPECT_TRUE(styleName.compare(QStringLiteral("fusion"), Qt::CaseInsensitive) == 0 ||
                QString::fromLatin1(qApp->style()->metaObject()->className()) ==
                    QStringLiteral("QStyleSheetStyle"));
    const QString sheet{qApp->styleSheet()};
    EXPECT_FALSE(sheet.isEmpty());
    // Global wildcard color override must stay removed so QPalette drives widget states.
    EXPECT_FALSE(sheet.contains(QStringLiteral("QMainWindow, QWidget")));
    EXPECT_TRUE(sheet.contains(QStringLiteral("QTabBar::tab:selected")));
    EXPECT_EQ(qApp->font().pixelSize(), 12);

    // MainWindow wrapper delegates cleanly and preserves idempotent application.
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};
    EXPECT_TRUE(win.applyDarkTheme());
}

TEST(FileManagerQtTest, SmoothScrollEnabledOnMainWindowViewsAndNullSafe) {
    tfm::gui::enableSmoothScroll(nullptr);

    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};

    // Skip Qt-internal QComboBox popup views; check all app table/tree/list views directly.
    const auto tables{win.findChildren<QTableView*>()};
    EXPECT_GE(tables.size(), 7);
    for (const QTableView* table : tables) {
        EXPECT_EQ(table->verticalScrollMode(), QAbstractItemView::ScrollPerPixel);
        EXPECT_EQ(table->horizontalScrollMode(), QAbstractItemView::ScrollPerPixel);
    }

    const auto lists{win.findChildren<QListWidget*>()};
    EXPECT_GE(lists.size(), 1);
    for (const QListWidget* list : lists) {
        EXPECT_EQ(list->verticalScrollMode(), QAbstractItemView::ScrollPerPixel);
        EXPECT_EQ(list->horizontalScrollMode(), QAbstractItemView::ScrollPerPixel);
    }

    const auto trees{win.findChildren<QTreeView*>()};
    EXPECT_GE(trees.size(), 3);
    for (const QTreeView* tree : trees) {
        EXPECT_EQ(tree->verticalScrollMode(), QAbstractItemView::ScrollPerPixel);
        EXPECT_EQ(tree->horizontalScrollMode(), QAbstractItemView::ScrollPerPixel);
        EXPECT_TRUE(tree->uniformRowHeights());
    }
}

TEST(FileManagerQtTest, TypographySpacingAndTabularFontApplied) {
    ASSERT_NE(qApp, nullptr);
    ASSERT_TRUE(tfm::gui::applyDarkTheme(*qApp));

    EXPECT_EQ(tfm::gui::kTableRowHeight, 26);
    EXPECT_EQ(tfm::gui::kInspectorMargin, 10);
    EXPECT_EQ(tfm::gui::kInspectorSpacing, 8);

    const QFont tabFont{tfm::gui::tabularFont()};
    EXPECT_EQ(tabFont.pixelSize(), 11);
    EXPECT_TRUE(tabFont.fixedPitch() || tabFont.styleHint() == QFont::TypeWriter ||
                tabFont.styleHint() == QFont::Monospace);

    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};

    const auto tables{win.findChildren<QTableView*>()};
    EXPECT_GE(tables.size(), 5);
    for (const QTableView* table : tables) {
        EXPECT_EQ(table->verticalHeader()->defaultSectionSize(), tfm::gui::kTableRowHeight);
        EXPECT_EQ(table->verticalHeader()->minimumSectionSize(), tfm::gui::kTableRowHeight);
    }

    const QString sheet{qApp->styleSheet()};
    EXPECT_TRUE(sheet.contains(QStringLiteral("padding: 6px 10px")));
    EXPECT_TRUE(sheet.contains(QStringLiteral("QTableView::item, QTreeView::item")));
}

TEST(FileManagerQtTest, RefinedDelegatePaintsBadgesStatusDotAndCardOffscreen) {
    ASSERT_NE(qApp, nullptr);
    ASSERT_TRUE(tfm::gui::applyDarkTheme(*qApp));

    constexpr int kBadgeRole{Qt::UserRole + 1};
    constexpr int kThumbRole{Qt::UserRole + 2};

    QStandardItemModel model{1, 3};
    model.setData(model.index(0, 0),
                  QStringList{QStringLiteral("4K"), QStringLiteral("DV"), QStringLiteral("HEVC"),
                              QStringLiteral("Atmos"), QStringLiteral("")},
                  kBadgeRole);
    model.setData(model.index(0, 1), QStringLiteral("Yes"), Qt::DisplayRole);
    QPixmap validPoster{40, 60};
    validPoster.fill(QColor{37, 99, 235});
    model.setData(model.index(0, 2), validPoster, kThumbRole);

    tfm::gui::BadgeDelegate badgesDel{kBadgeRole};
    tfm::gui::BadgeDelegate dotDel{tfm::gui::DelegateMode::StatusDot, Qt::DisplayRole};
    tfm::gui::BadgeDelegate cardDel{tfm::gui::DelegateMode::PosterCard, kThumbRole};

    EXPECT_EQ(badgesDel.mode(), tfm::gui::DelegateMode::Badges);
    EXPECT_EQ(dotDel.mode(), tfm::gui::DelegateMode::StatusDot);
    EXPECT_EQ(cardDel.mode(), tfm::gui::DelegateMode::PosterCard);

    QStyleOptionViewItem opt{};
    opt.rect = QRect{0, 0, 220, 32};
    opt.palette = tfm::gui::makeDarkPalette();
    opt.font.setPixelSize(12);

    // Null painter and invalid index guards must be safe no-ops across all modes.
    badgesDel.paint(nullptr, opt, model.index(0, 0));
    dotDel.paint(nullptr, opt, model.index(0, 1));
    cardDel.paint(nullptr, opt, model.index(0, 2));
    EXPECT_EQ(badgesDel.sizeHint(opt, QModelIndex{}), (QSize{0, 0}));
    EXPECT_EQ(dotDel.sizeHint(opt, QModelIndex{}), (QSize{0, 0}));
    EXPECT_EQ(cardDel.sizeHint(opt, QModelIndex{}), (QSize{0, 0}));

    auto render = [&](const tfm::gui::BadgeDelegate& del,
                      const QModelIndex& idx,
                      QStyleOptionViewItem itemOpt,
                      const QSize& imgSize = QSize{220, 32},
                      qreal dpr = 1.0) {
        QImage img{static_cast<int>(static_cast<qreal>(imgSize.width()) * dpr),
                   static_cast<int>(static_cast<qreal>(imgSize.height()) * dpr),
                   QImage::Format_ARGB32_Premultiplied};
        img.setDevicePixelRatio(dpr);
        img.fill(Qt::transparent);
        QPainter painter{&img};
        del.paint(&painter, itemOpt, idx);
        return img;
    };

    // Badges: default, hover, and selected render distinct pixels.
    const QImage badgeDefault{render(badgesDel, model.index(0, 0), opt)};
    QStyleOptionViewItem hoverOpt{opt};
    hoverOpt.state |= QStyle::State_MouseOver;
    const QImage badgeHover{render(badgesDel, model.index(0, 0), hoverOpt)};
    QStyleOptionViewItem selOpt{opt};
    selOpt.state |= QStyle::State_Selected;
    const QImage badgeSel{render(badgesDel, model.index(0, 0), selOpt)};
    EXPECT_NE(badgeDefault, badgeHover);
    EXPECT_NE(badgeDefault, badgeSel);
    EXPECT_NE(badgeHover, badgeSel);

    // Narrow rect truncates pills cleanly without crashing.
    QStyleOptionViewItem narrowOpt{opt};
    narrowOpt.rect = QRect{0, 0, 12, 26};
    static_cast<void>(render(badgesDel, model.index(0, 0), narrowOpt, QSize{12, 26}));

    // Empty badge list falls back gracefully.
    model.setData(model.index(0, 0), QStringList{}, kBadgeRole);
    static_cast<void>(render(badgesDel, model.index(0, 0), opt));
    model.setData(model.index(0, 0),
                  QStringList{QStringLiteral("4K"), QStringLiteral("AV1")},
                  kBadgeRole);

    // StyleCache stability and font invalidation on sizeHint().
    const QSize hint1{badgesDel.sizeHint(opt, model.index(0, 0))};
    const QSize hint2{badgesDel.sizeHint(opt, model.index(0, 0))};
    EXPECT_EQ(hint1, hint2);
    EXPECT_GT(hint1.width(), 0);
    EXPECT_GT(hint1.height(), 0);
    QStyleOptionViewItem bigFontOpt{opt};
    bigFontOpt.font.setPixelSize(20);
    const QSize hintBig{badgesDel.sizeHint(bigFontOpt, model.index(0, 0))};
    EXPECT_GT(hintBig.width(), hint1.width());
    EXPECT_GT(hintBig.height(), hint1.height());

    // StatusDot: positive, active, neutral, and empty strings + hover/selected distinction.
    const QImage dotDefault{render(dotDel, model.index(0, 1), opt)};
    const QImage dotHover{render(dotDel, model.index(0, 1), hoverOpt)};
    const QImage dotSel{render(dotDel, model.index(0, 1), selOpt)};
    EXPECT_NE(dotDefault, dotHover);
    EXPECT_NE(dotDefault, dotSel);
    for (const QString& status : {QStringLiteral("No"),
                                  QStringLiteral("Continuing"),
                                  QStringLiteral("Ended"),
                                  QStringLiteral("-"),
                                  QStringLiteral("")}) {
        model.setData(model.index(0, 1), status, Qt::DisplayRole);
        const QSize dotHint{dotDel.sizeHint(opt, model.index(0, 1))};
        EXPECT_GT(dotHint.width(), 0);
        EXPECT_GT(dotHint.height(), 0);
        static_cast<void>(render(dotDel, model.index(0, 1), opt));
    }

    // PosterCard: valid pixmap, null pixmap fallback, tiny rect guard, and HiDPI rendering.
    QStyleOptionViewItem cardOpt{opt};
    cardOpt.rect = QRect{0, 0, 108, 156};
    const QSize cardHint{cardDel.sizeHint(cardOpt, model.index(0, 2))};
    EXPECT_GT(cardHint.width(), 0);
    EXPECT_GT(cardHint.height(), 0);
    const QImage cardPopulated{render(cardDel, model.index(0, 2), cardOpt, QSize{108, 156}, 2.0)};
    EXPECT_FALSE(cardPopulated.isNull());
    model.setData(model.index(0, 2), QVariant{}, kThumbRole);
    const QImage cardFallback{render(cardDel, model.index(0, 2), cardOpt, QSize{108, 156}, 1.5)};
    EXPECT_FALSE(cardFallback.isNull());
    EXPECT_NE(cardPopulated.pixelColor(54, 78), Qt::transparent);
    QStyleOptionViewItem tinyCardOpt{cardOpt};
    tinyCardOpt.rect = QRect{0, 0, 4, 4};
    static_cast<void>(render(cardDel, model.index(0, 2), tinyCardOpt, QSize{4, 4}));

    // MainWindow integration: verify delegates and viewport mouse tracking.
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};

    const auto tables{win.findChildren<QTableView*>()};
    int badgeDelCount{0};
    int statusDotDelCount{0};
    int mouseTrackedCount{0};
    for (const QTableView* table : tables) {
        if ((table->viewport() != nullptr) && table->viewport()->hasMouseTracking()) {
            ++mouseTrackedCount;
        }
        if (const auto* del{qobject_cast<const tfm::gui::BadgeDelegate*>(
                table->itemDelegateForColumn(tfm::qt::MovieTableModel::kColBadges))};
            del != nullptr) {
            if (del->mode() == tfm::gui::DelegateMode::Badges) {
                ++badgeDelCount;
            }
        }
        if (const auto* del{qobject_cast<const tfm::gui::BadgeDelegate*>(
                table->itemDelegateForColumn(tfm::qt::MusicTableModel::kColBadges))};
            del != nullptr) {
            if (del->mode() == tfm::gui::DelegateMode::Badges) {
                ++badgeDelCount;
            }
        }
        if (const auto* del{qobject_cast<const tfm::gui::BadgeDelegate*>(
                table->itemDelegateForColumn(tfm::qt::MovieTableModel::kColWatched))};
            del != nullptr) {
            if (del->mode() == tfm::gui::DelegateMode::StatusDot) {
                ++statusDotDelCount;
            }
        }
        if (const auto* del{qobject_cast<const tfm::gui::BadgeDelegate*>(
                table->itemDelegateForColumn(tfm::qt::TvShowTableModel::kColStatus))};
            del != nullptr) {
            if (del->mode() == tfm::gui::DelegateMode::StatusDot) {
                ++statusDotDelCount;
            }
        }
    }
    EXPECT_GE(badgeDelCount, 3);
    EXPECT_GE(statusDotDelCount, 2);
    EXPECT_GE(mouseTrackedCount, 4);
}

TEST(FileManagerQtTest, IconFactoryCachesBySizeDprAndColorAndBoundsEntries) {
    tfm::gui::clearIconCache();
    EXPECT_EQ(tfm::gui::iconCacheSize(), 0U);

    // Distinct (id, logicalPx, dpr, color) produce distinct cache entries.
    const QPixmap p1{tfm::gui::loadIconPixmap(tfm::gui::IconId::Film, 20, 1.0, QColor{0xE2, 0xE8, 0xF0})};
    const std::size_t afterFirst{tfm::gui::iconCacheSize()};
    EXPECT_EQ(afterFirst, 1U);
    if (!p1.isNull()) {
        EXPECT_EQ(p1.width(), 20);
        EXPECT_DOUBLE_EQ(p1.devicePixelRatio(), 1.0);
    }

    // Exact repeat hits cache without growing entry count.
    const QPixmap p1Repeat{tfm::gui::loadIconPixmap(tfm::gui::IconId::Film, 20, 1.0, QColor{0xE2, 0xE8, 0xF0})};
    EXPECT_EQ(tfm::gui::iconCacheSize(), afterFirst);
    EXPECT_EQ(p1Repeat.size(), p1.size());

    // Fractional DPR rounds physical size cleanly.
    const QPixmap p125{tfm::gui::loadIconPixmap(tfm::gui::IconId::Film, 20, 1.25, QColor{0xE2, 0xE8, 0xF0})};
    EXPECT_EQ(tfm::gui::iconCacheSize(), 2U);
    if (!p125.isNull()) {
        EXPECT_EQ(p125.width(), static_cast<int>(std::lround(20.0 * 1.25)));
        EXPECT_DOUBLE_EQ(p125.devicePixelRatio(), 1.25);
    }

    const QPixmap p150{tfm::gui::loadIconPixmap(tfm::gui::IconId::Film, 20, 1.5, QColor{0xE2, 0xE8, 0xF0})};
    EXPECT_EQ(tfm::gui::iconCacheSize(), 3U);
    if (!p150.isNull()) {
        EXPECT_EQ(p150.width(), 30);
        EXPECT_DOUBLE_EQ(p150.devicePixelRatio(), 1.5);
    }

    // Different tint color creates distinct cache entry for monochrome icons.
    static_cast<void>(tfm::gui::loadIconPixmap(tfm::gui::IconId::Film, 20, 1.0, QColor{0x38, 0xBD, 0xF8}));
    EXPECT_EQ(tfm::gui::iconCacheSize(), 4U);

    // Multi-color icons ignore tint differences in the cache key.
    const std::size_t beforePoster{tfm::gui::iconCacheSize()};
    static_cast<void>(tfm::gui::loadIconPixmap(tfm::gui::IconId::PlaceholderPoster, 32, 1.0, QColor{0xFF, 0x00, 0x00}));
    static_cast<void>(tfm::gui::loadIconPixmap(tfm::gui::IconId::PlaceholderPoster, 32, 1.0, QColor{0x00, 0xFF, 0x00}));
    EXPECT_EQ(tfm::gui::iconCacheSize(), beforePoster + 1U);

    // Invalid size and DPR values clamp safely without crashing.
    const QPixmap clampedLow{tfm::gui::loadIconPixmap(tfm::gui::IconId::Search, 0, -2.0, QColor{0xE2, 0xE8, 0xF0})};
    const QPixmap clampedHigh{tfm::gui::loadIconPixmap(tfm::gui::IconId::Search, 5000, 99.0, QColor{0xE2, 0xE8, 0xF0})};
    const QPixmap clampedNan{tfm::gui::loadIconPixmap(
        tfm::gui::IconId::Search, 16, std::numeric_limits<qreal>::quiet_NaN(), QColor{0xE2, 0xE8, 0xF0})};
    if (!clampedLow.isNull()) {
        EXPECT_EQ(clampedLow.width(), 1);
        EXPECT_DOUBLE_EQ(clampedLow.devicePixelRatio(), 1.0);
    }
    if (!clampedHigh.isNull()) {
        EXPECT_EQ(clampedHigh.width(), 4096);
        EXPECT_DOUBLE_EQ(clampedHigh.devicePixelRatio(), 4.0);
    }
    if (!clampedNan.isNull()) {
        EXPECT_EQ(clampedNan.width(), 16);
        EXPECT_DOUBLE_EQ(clampedNan.devicePixelRatio(), 1.0);
    }

    // Legacy loadIcon() still returns a valid non-null QIcon.
    EXPECT_FALSE(tfm::gui::loadIcon(tfm::gui::IconId::Folder).isNull());

    // Cache cap prevents unbounded memory growth.
    tfm::gui::clearIconCache();
    for (int sz{1}; sz <= static_cast<int>(tfm::gui::kMaxIconCacheEntries) + 20; ++sz) {
        static_cast<void>(tfm::gui::loadIconPixmap(tfm::gui::IconId::Tv, sz, 1.0, QColor{0xE2, 0xE8, 0xF0}));
    }
    EXPECT_LE(tfm::gui::iconCacheSize(), tfm::gui::kMaxIconCacheEntries);
    tfm::gui::clearIconCache();
    EXPECT_EQ(tfm::gui::iconCacheSize(), 0U);
}

TEST(FileManagerQtTest, ToolbarAndNavRailIconsAreAllDistinctAndNonNull) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};

    QToolBar* toolbar{win.findChild<QToolBar*>(QStringLiteral("libraryToolBar"))};
    ASSERT_NE(toolbar, nullptr);
    QListWidget* navRail{win.findChild<QListWidget*>()};
    ASSERT_NE(navRail, nullptr);

    QMenu* mediaMenu{win.findChild<QMenu*>(QStringLiteral("mediaMenu"))};
    QMenu* toolsMenu{win.findChild<QMenu*>(QStringLiteral("toolsMenu"))};
    QMenu* syncMenu{win.findChild<QMenu*>(QStringLiteral("syncMenu"))};
    ASSERT_NE(mediaMenu, nullptr);
    ASSERT_NE(toolsMenu, nullptr);
    ASSERT_NE(syncMenu, nullptr);

    QList<QAction*> toolbarActions{};
    for (QAction* act : toolbar->actions()) {
        // Skip separators and QWidgetAction items (spacer + menu buttons).
        if (act != nullptr && !act->isSeparator() && qobject_cast<QWidgetAction*>(act) == nullptr) {
            toolbarActions.push_back(act);
        }
    }
    EXPECT_EQ(toolbarActions.size(), 5);

    auto collectMenuActions = [](QMenu* menu) -> QList<QAction*> {
        QList<QAction*> out{};
        for (QAction* act : menu->actions()) {
            // Skip separators and text-only checkable view toggles.
            if (act != nullptr && !act->isSeparator() && !act->isCheckable()) {
                out.push_back(act);
            }
        }
        return out;
    };

    const QList<QAction*> mediaActions{collectMenuActions(mediaMenu)};
    const QList<QAction*> toolsActions{collectMenuActions(toolsMenu)};
    const QList<QAction*> syncActions{collectMenuActions(syncMenu)};
    EXPECT_EQ(mediaActions.size(), 6);
    EXPECT_EQ(toolsActions.size(), 6);
    EXPECT_EQ(syncActions.size(), 4);

    QList<QAction*> allChromeActions{};
    allChromeActions.append(toolbarActions);
    allChromeActions.append(mediaActions);
    allChromeActions.append(toolsActions);
    allChromeActions.append(syncActions);
    EXPECT_EQ(allChromeActions.size(), 21);
    EXPECT_EQ(navRail->count(), 7);

    auto renderRgbaBytes = [](const QIcon& icon) -> QByteArray {
        const QPixmap pm{icon.pixmap(QSize{20, 20})};
        if (pm.isNull()) {
            return QByteArray{};
        }
        const QImage img{pm.toImage().convertToFormat(QImage::Format_RGBA8888)};
        return QByteArray{reinterpret_cast<const char*>(img.constBits()),
                          static_cast<qsizetype>(img.sizeInBytes())};
    };

    auto hasVisiblePixel = [](const QByteArray& rgba) -> bool {
        for (qsizetype i{3}; i < rgba.size(); i += 4) {
            if (static_cast<std::uint8_t>(rgba.at(i)) > 0U) {
                return true;
            }
        }
        return false;
    };

    QSet<QByteArray> seenImages{};
    std::vector<QString> labels{};

    for (int i{0}; i < navRail->count(); ++i) {
        const QListWidgetItem* item{navRail->item(i)};
        ASSERT_NE(item, nullptr);
        EXPECT_FALSE(item->icon().isNull()) << "Nav rail item null icon: " << item->text().toStdString();
        const QByteArray bytes{renderRgbaBytes(item->icon())};
        EXPECT_FALSE(bytes.isEmpty()) << "Nav rail item empty pixmap: " << item->text().toStdString();
        EXPECT_TRUE(hasVisiblePixel(bytes)) << "Nav rail item blank SVG: " << item->text().toStdString();
        EXPECT_FALSE(seenImages.contains(bytes))
            << "Duplicate icon detected on nav rail item: " << item->text().toStdString();
        seenImages.insert(bytes);
        labels.push_back(item->text());
    }

    for (const QAction* act : allChromeActions) {
        EXPECT_FALSE(act->icon().isNull()) << "Chrome action null icon: " << act->text().toStdString();
        const QByteArray bytes{renderRgbaBytes(act->icon())};
        EXPECT_FALSE(bytes.isEmpty()) << "Chrome action empty pixmap: " << act->text().toStdString();
        EXPECT_TRUE(hasVisiblePixel(bytes)) << "Chrome action blank SVG: " << act->text().toStdString();
        EXPECT_FALSE(seenImages.contains(bytes))
            << "Duplicate icon detected on chrome action: " << act->text().toStdString();
        seenImages.insert(bytes);
        labels.push_back(act->text());
    }

    EXPECT_EQ(seenImages.size(), static_cast<qsizetype>(labels.size()));
    EXPECT_EQ(seenImages.size(), 28);
}

TEST(FileManagerQtTest, ToolbarMenusLayoutAndEdgeCases) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};

    QToolBar* toolbar{win.findChild<QToolBar*>(QStringLiteral("libraryToolBar"))};
    ASSERT_NE(toolbar, nullptr);
    EXPECT_FALSE(toolbar->isMovable());
    EXPECT_FALSE(toolbar->isFloatable());
    EXPECT_EQ(toolbar->toolButtonStyle(), Qt::ToolButtonTextBesideIcon);
    EXPECT_EQ(toolbar->iconSize(), QSize(16, 16));

    int primaryCount{0};
    QSet<QString> seenTexts{};
    for (QAction* act : toolbar->actions()) {
        if (act == nullptr || act->isSeparator() || qobject_cast<QWidgetAction*>(act) != nullptr) {
            continue;
        }
        ++primaryCount;
        EXPECT_FALSE(act->text().isEmpty());
        EXPECT_FALSE(act->toolTip().isEmpty());
        EXPECT_EQ(act->menuRole(), QAction::NoRole);
        EXPECT_TRUE(act->isEnabled());
        EXPECT_FALSE(seenTexts.contains(act->text())) << act->text().toStdString();
        seenTexts.insert(act->text());
    }
    EXPECT_EQ(primaryCount, 5);

    struct MenuSpec {
        const char* btnName;
        const char* menuName;
        const char* expectedLabel;
        int expectedSeparators;
    };
    const MenuSpec specs[]{
        {"mediaMenuBtn", "mediaMenu", "Media", 1},
        {"toolsMenuBtn", "toolsMenu", "Tools", 2},
        {"syncMenuBtn", "syncMenu", "Sync", 1},
    };

    for (const MenuSpec& spec : specs) {
        QToolButton* btn{win.findChild<QToolButton*>(QString::fromLatin1(spec.btnName))};
        ASSERT_NE(btn, nullptr) << spec.btnName;
        EXPECT_EQ(btn->popupMode(), QToolButton::InstantPopup);
        EXPECT_EQ(btn->toolButtonStyle(), Qt::ToolButtonTextOnly);
        EXPECT_EQ(btn->text(), QString::fromLatin1(spec.expectedLabel));

        QMenu* menu{win.findChild<QMenu*>(QString::fromLatin1(spec.menuName))};
        ASSERT_NE(menu, nullptr) << spec.menuName;
        EXPECT_EQ(btn->menu(), menu);

        int separators{0};
        for (QAction* act : menu->actions()) {
            ASSERT_NE(act, nullptr);
            if (act->isSeparator()) {
                ++separators;
                continue;
            }
            EXPECT_FALSE(act->text().isEmpty());
            EXPECT_EQ(act->menuRole(), QAction::NoRole);
            EXPECT_TRUE(act->isEnabled());
            EXPECT_FALSE(seenTexts.contains(act->text())) << act->text().toStdString();
            seenTexts.insert(act->text());
        }
        EXPECT_EQ(separators, spec.expectedSeparators) << spec.menuName;
    }

    // Live retranslate must preserve toolbar title, menu button labels, and action count.
    win.retranslateUi();
    EXPECT_EQ(toolbar->windowTitle(), QStringLiteral("Library"));
    for (const MenuSpec& spec : specs) {
        QToolButton* btn{win.findChild<QToolButton*>(QString::fromLatin1(spec.btnName))};
        ASSERT_NE(btn, nullptr);
        EXPECT_EQ(btn->text(), QString::fromLatin1(spec.expectedLabel));
    }
}

TEST(FileManagerQtTest, NewIconSvgsResourcePathsThemeTintsAndEdgeCases) {
    tfm::gui::clearIconCache();

    const tfm::gui::IconId kNewIds[]{
        tfm::gui::IconId::Database,
        tfm::gui::IconId::ScanRefresh,
        tfm::gui::IconId::CloudSync,
        tfm::gui::IconId::Terminal,
        tfm::gui::IconId::Cast,
        tfm::gui::IconId::Server,
        tfm::gui::IconId::Filter,
        tfm::gui::IconId::Edit,
        tfm::gui::IconId::BulkEdit,
        tfm::gui::IconId::Probe,
        tfm::gui::IconId::AspectRatio,
        tfm::gui::IconId::Camera
    };

    QSet<QString> seenPaths{};
    for (const tfm::gui::IconId id : kNewIds) {
        const QString path{tfm::gui::iconResourcePath(id)};
        EXPECT_TRUE(path.startsWith(QStringLiteral(":/icons/")));
        EXPECT_TRUE(path.endsWith(QStringLiteral(".svg")));
        EXPECT_FALSE(seenPaths.contains(path)) << "Duplicate resource path: " << path.toStdString();
        seenPaths.insert(path);

        // Edge sizes and fractional DPRs render non-null and exact physical dimensions.
        for (const int sz : {1, 16, 20, 64}) {
            const QPixmap pm1{tfm::gui::loadIconPixmap(id, sz, 1.0, QColor{0xE2, 0xE8, 0xF0})};
            EXPECT_FALSE(pm1.isNull()) << path.toStdString() << " failed at px=" << sz;
            EXPECT_EQ(pm1.width(), sz);
            EXPECT_EQ(pm1.height(), sz);
        }
        const QPixmap pm15{tfm::gui::loadIconPixmap(id, 16, 1.5, QColor{0xE2, 0xE8, 0xF0})};
        EXPECT_FALSE(pm15.isNull());
        EXPECT_EQ(pm15.width(), 24);
        EXPECT_DOUBLE_EQ(pm15.devicePixelRatio(), 1.5);

        // Monochrome tinting must change pixels between Normal, Active, and Muted tones.
        const QImage imgDarkNorm{
            tfm::gui::loadIconForDpr(id, 20, 1.0, true, tfm::gui::IconTone::Normal)
                .pixmap(QSize{20, 20})
                .toImage()
                .convertToFormat(QImage::Format_RGBA8888)};
        const QImage imgDarkAct{
            tfm::gui::loadIconForDpr(id, 20, 1.0, true, tfm::gui::IconTone::Active)
                .pixmap(QSize{20, 20})
                .toImage()
                .convertToFormat(QImage::Format_RGBA8888)};
        const QImage imgLightNorm{
            tfm::gui::loadIconForDpr(id, 20, 1.0, false, tfm::gui::IconTone::Normal)
                .pixmap(QSize{20, 20})
                .toImage()
                .convertToFormat(QImage::Format_RGBA8888)};
        const QImage imgMuted{
            tfm::gui::loadIconForDpr(id, 20, 1.0, true, tfm::gui::IconTone::Muted)
                .pixmap(QSize{20, 20})
                .toImage()
                .convertToFormat(QImage::Format_RGBA8888)};
        EXPECT_NE(imgDarkNorm, imgDarkAct) << "Active tint did not alter " << path.toStdString();
        EXPECT_NE(imgDarkNorm, imgLightNorm) << "Light theme tint did not alter " << path.toStdString();
        EXPECT_NE(imgDarkNorm, imgMuted) << "Muted tint did not alter " << path.toStdString();
    }

    // Out-of-range enum value falls back safely to default app icon path.
    const auto invalidId{static_cast<tfm::gui::IconId>(255U)};
    EXPECT_EQ(tfm::gui::iconResourcePath(invalidId), QStringLiteral(":/icons/tfm-gui.svg"));

    tfm::gui::clearIconCache();
    EXPECT_EQ(tfm::gui::iconCacheSize(), 0U);
}

TEST(FileManagerQtTest, UiMotionHandlesNullDisabledRapidToggleAndTabFade) {
    ASSERT_NE(qApp, nullptr);

    // Null widget guards must be safe no-ops.
    tfm::gui::animateReveal(nullptr, true);
    tfm::gui::animateReveal(nullptr, false);
    tfm::gui::animateTabFade(nullptr);
    tfm::gui::showToast(nullptr, QStringLiteral("Hello"));
    tfm::gui::showToast(nullptr, QStringLiteral(""));

    QWidget parent{};
    parent.resize(400, 300);
    QWidget banner{&parent};
    banner.setVisible(false);

    // Motion disabled toggles visibility synchronously.
    tfm::gui::setMotionEnabled(false);
    EXPECT_FALSE(tfm::gui::motionEnabled());
    tfm::gui::animateReveal(&banner, true);
    EXPECT_FALSE(banner.isHidden());
    tfm::gui::animateReveal(&banner, false);
    EXPECT_TRUE(banner.isHidden());

    // Re-enable motion and verify synchronous show + rapid toggle cancellation.
    tfm::gui::setMotionEnabled(true);
    tfm::gui::animateReveal(&banner, true, 160);
    EXPECT_FALSE(banner.isHidden());
    tfm::gui::animateReveal(&banner, false, 160);
    tfm::gui::animateReveal(&banner, true, 160);
    EXPECT_FALSE(banner.isHidden());

    // Tab fade handles valid page and zero duration cleanly.
    QWidget tabPage{&parent};
    tfm::gui::animateTabFade(&tabPage, 120);
    tfm::gui::animateTabFade(&tabPage, 0);

    // Empty toast is ignored; valid toast is non-focus-stealing and click-through.
    tfm::gui::showToast(&parent, QStringLiteral(""), 100);
    EXPECT_TRUE(parent.findChildren<QLabel*>(QStringLiteral("tfmToast")).isEmpty());
    tfm::gui::showToast(&parent, QStringLiteral("Saved"), 50);
    const auto toasts{parent.findChildren<QLabel*>(QStringLiteral("tfmToast"))};
    ASSERT_EQ(toasts.size(), 1);
    EXPECT_TRUE(toasts[0]->testAttribute(Qt::WA_TransparentForMouseEvents));
    EXPECT_TRUE(toasts[0]->testAttribute(Qt::WA_ShowWithoutActivating));
    EXPECT_FALSE(toasts[0]->isHidden());

    // Restore default motion state.
    tfm::gui::setMotionEnabled(true);
}

TEST(FileManagerQtTest, UniformItemSizesEnabledOnListAndTreeViews) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};

    const auto mainLists{win.findChildren<QListWidget*>()};
    EXPECT_GE(mainLists.size(), 1);
    for (const QListWidget* list : mainLists) {
        EXPECT_TRUE(list->uniformItemSizes());
    }

    const auto mainTrees{win.findChildren<QTreeView*>()};
    EXPECT_GE(mainTrees.size(), 3);
    for (const QTreeView* tree : mainTrees) {
        EXPECT_TRUE(tree->uniformRowHeights());
    }

    tfm::gui::ScrapeMatchDialog scrapeDlg{ctrl, tfm::scraper::ScraperMediaKind::Movie, 0};
    const auto scrapeLists{scrapeDlg.findChildren<QListView*>()};
    int scrapeViewCount{0};
    for (const QListView* list : scrapeLists) {
        // Skip internal QComboBox popup views (QComboBoxListView).
        if (QString::fromLatin1(list->metaObject()->className()) != QStringLiteral("QListView")) {
            continue;
        }
        ++scrapeViewCount;
        EXPECT_TRUE(list->uniformItemSizes());
    }
    EXPECT_GE(scrapeViewCount, 1);

    tfm::gui::PostProcessDialog postDlg{ctrl, tfm::media::PostProcessScope::Movies, 0};
    const auto postLists{postDlg.findChildren<QListWidget*>()};
    EXPECT_GE(postLists.size(), 1);
    for (const QListWidget* list : postLists) {
        EXPECT_TRUE(list->uniformItemSizes());
    }

    tfm::gui::ArtworkChooserDialog artDlg{ctrl, QStringLiteral("."), QStringLiteral("media")};
    const auto artLists{artDlg.findChildren<QListView*>()};
    int artViewCount{0};
    for (const QListView* list : artLists) {
        // Skip internal QComboBox popup views (QComboBoxListView).
        if (QString::fromLatin1(list->metaObject()->className()) != QStringLiteral("QListView")) {
            continue;
        }
        ++artViewCount;
        EXPECT_TRUE(list->uniformItemSizes());
    }
    EXPECT_GE(artViewCount, 1);
}

TEST(FileManagerQtTest, EditorDelegatesReplaceCellWidgetsAndRoundTrip) {
    QStandardItemModel model{2, 2};
    QWidget host{};
    QStyleOptionViewItem opt{};
    opt.rect = QRect{0, 0, 120, 26};

    // SpinBoxDelegate: bounds clamping, invalid input, geometry, and null guards.
    tfm::gui::SpinBoxDelegate spinDel{1, 16};
    spinDel.setEditorData(nullptr, model.index(0, 0));
    spinDel.setModelData(nullptr, &model, model.index(0, 0));
    spinDel.updateEditorGeometry(nullptr, opt, model.index(0, 0));

    std::unique_ptr<QWidget> spinWidget{spinDel.createEditor(&host, opt, model.index(0, 0))};
    auto* spin{qobject_cast<QSpinBox*>(spinWidget.get())};
    ASSERT_NE(spin, nullptr);
    spinDel.updateEditorGeometry(spin, opt, model.index(0, 0));
    EXPECT_EQ(spin->geometry(), opt.rect);

    model.setData(model.index(0, 0), 99, Qt::EditRole);
    spinDel.setEditorData(spin, model.index(0, 0));
    EXPECT_EQ(spin->value(), 16);

    model.setData(model.index(0, 0), -5, Qt::EditRole);
    spinDel.setEditorData(spin, model.index(0, 0));
    EXPECT_EQ(spin->value(), 1);

    model.setData(model.index(0, 0), QStringLiteral("invalid"), Qt::EditRole);
    spinDel.setEditorData(spin, model.index(0, 0));
    EXPECT_EQ(spin->value(), 1);

    spin->setValue(7);
    spinDel.setModelData(spin, &model, model.index(0, 0));
    EXPECT_EQ(model.data(model.index(0, 0), Qt::EditRole).toInt(), 7);
    EXPECT_EQ(model.data(model.index(0, 0), Qt::DisplayRole).toString(), QStringLiteral("7"));

    // ComboBoxDelegate: match UserRole, unknown fallback, commit, and null guards.
    tfm::gui::ComboBoxDelegate comboDel{
        {{QStringLiteral("Poster"), 10}, {QStringLiteral("Fanart"), 20}}};
    comboDel.setEditorData(nullptr, model.index(0, 1));
    comboDel.setModelData(nullptr, &model, model.index(0, 1));
    comboDel.updateEditorGeometry(nullptr, opt, model.index(0, 1));

    std::unique_ptr<QWidget> comboWidget{comboDel.createEditor(&host, opt, model.index(0, 1))};
    auto* combo{qobject_cast<QComboBox*>(comboWidget.get())};
    ASSERT_NE(combo, nullptr);
    comboDel.updateEditorGeometry(combo, opt, model.index(0, 1));
    EXPECT_EQ(combo->geometry(), opt.rect);

    model.setData(model.index(0, 1), 20, Qt::UserRole);
    comboDel.setEditorData(combo, model.index(0, 1));
    EXPECT_EQ(combo->currentIndex(), 1);

    model.setData(model.index(0, 1), 999, Qt::UserRole);
    comboDel.setEditorData(combo, model.index(0, 1));
    EXPECT_EQ(combo->currentIndex(), 0);

    combo->setCurrentIndex(1);
    comboDel.setModelData(combo, &model, model.index(0, 1));
    EXPECT_EQ(model.data(model.index(0, 1), Qt::DisplayRole).toString(), QStringLiteral("Fanart"));
    EXPECT_EQ(model.data(model.index(0, 1), Qt::UserRole).toInt(), 20);

    // Inverted bounds on SpinBoxDelegate normalize safely.
    tfm::gui::SpinBoxDelegate invertedDel{12, 4};
    std::unique_ptr<QWidget> invWidget{invertedDel.createEditor(&host, opt, model.index(0, 0))};
    auto* invSpin{qobject_cast<QSpinBox*>(invWidget.get())};
    ASSERT_NE(invSpin, nullptr);
    EXPECT_EQ(invSpin->minimum(), 4);
    EXPECT_EQ(invSpin->maximum(), 12);

    // EntityEditDialog tables must use delegates, never persistent cellWidget()s.
    tfm::media::Movie movie{};
    movie.title = "Test Movie";
    movie.artwork.push_back(tfm::media::ArtworkRef{"poster.jpg", tfm::media::ArtworkKind::Fanart});
    movie.externalIds.push_back(
        tfm::media::ExternalId{"tt1234567", tfm::media::ExternalProvider::Imdb, true});
    tfm::gui::EntityEditDialog editDlg{movie};
    for (const QTableWidget* table : editDlg.findChildren<QTableWidget*>()) {
        for (int r{0}; r < table->rowCount(); ++r) {
            for (int c{0}; c < table->columnCount(); ++c) {
                EXPECT_EQ(table->cellWidget(r, c), nullptr);
            }
        }
    }
    const tfm::media::Movie built{editDlg.buildMovie()};
    ASSERT_EQ(built.artwork.size(), 1U);
    EXPECT_EQ(built.artwork[0U].kind, tfm::media::ArtworkKind::Fanart);
    ASSERT_EQ(built.externalIds.size(), 1U);
    EXPECT_EQ(built.externalIds[0U].provider, tfm::media::ExternalProvider::Imdb);
}

TEST(FileManagerQtTest, HeaderResizeModesAvoidResizeToContentsAndSampleBound) {
    // Null and model-less guards must be safe no-ops.
    tfm::gui::sampleResizeColumns(nullptr);
    QTableView modelLess{};
    tfm::gui::sampleResizeColumns(&modelLess);

    // MainWindow tables and trees must never use QHeaderView::ResizeToContents.
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};

    for (const QTableView* table : win.findChildren<QTableView*>()) {
        const QHeaderView* header{table->horizontalHeader()};
        ASSERT_NE(header, nullptr);
        for (int c{0}; c < header->count(); ++c) {
            EXPECT_NE(header->sectionResizeMode(c), QHeaderView::ResizeToContents);
        }
    }
    for (const QTreeView* tree : win.findChildren<QTreeView*>()) {
        const QHeaderView* header{tree->header()};
        ASSERT_NE(header, nullptr);
        for (int c{0}; c < header->count(); ++c) {
            EXPECT_NE(header->sectionResizeMode(c), QHeaderView::ResizeToContents);
        }
    }

    // Empty and zero-column models must be handled safely.
    QStandardItemModel emptyModel{0, 0};
    QTableView view{};
    view.setModel(&emptyModel);
    tfm::gui::sampleResizeColumns(&view);

    // Bounded sampling ignores outliers beyond maxSampleRows and clamps [min, max].
    QStandardItemModel bigModel{1000, 3};
    bigModel.setHeaderData(0, Qt::Horizontal, QStringLiteral("A"));
    bigModel.setHeaderData(1, Qt::Horizontal, QStringLiteral("Very Long Column"));
    bigModel.setHeaderData(2, Qt::Horizontal, QStringLiteral("Sampled"));
    for (int r{0}; r < 1000; ++r) {
        bigModel.setData(bigModel.index(r, 0), QStringLiteral("x"));
        bigModel.setData(bigModel.index(r, 1), QString(200, QLatin1Char('W')));
        bigModel.setData(bigModel.index(r, 2), (r == 999) ? QString(200, QLatin1Char('Z'))
                                                          : QStringLiteral("ok"));
    }
    view.setModel(&bigModel);
    tfm::gui::sampleResizeColumns(&view, 10, 60, 260);
    const QHeaderView* h{view.horizontalHeader()};
    ASSERT_NE(h, nullptr);
    EXPECT_EQ(h->sectionResizeMode(0), QHeaderView::Interactive);
    EXPECT_EQ(h->sectionResizeMode(1), QHeaderView::Interactive);
    EXPECT_EQ(h->sectionResizeMode(2), QHeaderView::Interactive);
    EXPECT_EQ(h->sectionSize(0), 60);
    EXPECT_EQ(h->sectionSize(1), 260);
    EXPECT_LT(h->sectionSize(2), 200);

    // Inverted bounds and maxSampleRows <= 0 normalize safely.
    tfm::gui::sampleResizeColumns(&view, 0, 200, 80);
    EXPECT_GE(h->sectionSize(0), 80);
    EXPECT_LE(h->sectionSize(0), 200);
}

TEST(FileManagerQtTest, StorageMapWidgetCachesBackingPixmapAcrossHoverRepaints) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    tfm::gui::StorageMapWidget map{ctrl};
    map.resize(900, 400);

    // Empty tree renders without populating backing cache.
    static_cast<void>(map.grab());
    EXPECT_EQ(map.cacheRenderCount(), 0U);
    EXPECT_TRUE(map.backingCacheSize().isEmpty());

    // Populate a small mock scan so DiskUsageTree is non-empty.
    ASSERT_EQ(fs.createDirs("/movies"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/movies/film1.mkv", std::vector<std::uint8_t>(4096U, 1U)),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/movies/poster.jpg", std::vector<std::uint8_t>(1024U, 2U)),
              tfm::file::FileError::Ok);
    QSignalSpy scanSpy{&ctrl, &tfm::qt::FileManagerController::scanCompleted};
    ctrl.scanDirectory(QStringLiteral("/movies"));
    ASSERT_TRUE(scanSpy.wait(3000));

    // Cushion, Flat, and Sunburst each render once and reuse cache across repaints.
    for (const auto& cfg : std::vector<std::pair<tfm::file::LayoutAlgorithm, tfm::file::CushionMode>>{
             {tfm::file::LayoutAlgorithm::Squarified, tfm::file::CushionMode::Enabled},
             {tfm::file::LayoutAlgorithm::Squarified, tfm::file::CushionMode::Flat},
             {tfm::file::LayoutAlgorithm::Sunburst, tfm::file::CushionMode::Enabled}}) {
        map.setAlgorithm(cfg.first);
        map.setCushionMode(cfg.second);
        static_cast<void>(map.grab());
        const std::uint64_t afterFirst{map.cacheRenderCount()};
        EXPECT_GT(afterFirst, 0U);
        EXPECT_FALSE(map.backingCacheSize().isEmpty());

        // Repeated hover/expose repaints must blit backing pixmap without re-rendering.
        static_cast<void>(map.grab());
        static_cast<void>(map.grab());
        EXPECT_EQ(map.cacheRenderCount(), afterFirst);
    }

    // Resize invalidates and increments cacheRenderCount().
    const std::uint64_t beforeResize{map.cacheRenderCount()};
    map.resize(520, 360);
    static_cast<void>(map.grab());
    EXPECT_GT(map.cacheRenderCount(), beforeResize);
}

TEST(FileManagerQtTest, ArtworkCacheDecodesScaledOffThreadAndDeduplicates) {
    QTemporaryDir tmp{};
    ASSERT_TRUE(tmp.isValid());
    const QString pngPath{tmp.filePath(QStringLiteral("poster.png"))};
    QImage src{400, 200, QImage::Format_ARGB32};
    src.fill(QColor{37, 99, 235});
    ASSERT_TRUE(src.save(pngPath, "PNG"));

    const QString badPath{tmp.filePath(QStringLiteral("corrupt.png"))};
    {
        QFile f{badPath};
        ASSERT_TRUE(f.open(QIODevice::WriteOnly));
        f.write("not a png");
    }

    // Pure decodeScaledImage() edge cases.
    EXPECT_TRUE(tfm::qt::decodeScaledImage(QString{}, QSize{100, 100}).isNull());
    EXPECT_TRUE(tfm::qt::decodeScaledImage(tmp.filePath(QStringLiteral("missing.png")), QSize{100, 100}).isNull());
    EXPECT_TRUE(tfm::qt::decodeScaledImage(badPath, QSize{100, 100}).isNull());

    const QImage scaled{tfm::qt::decodeScaledImage(pngPath, QSize{100, 100})};
    ASSERT_FALSE(scaled.isNull());
    EXPECT_EQ(scaled.width(), 100);
    EXPECT_EQ(scaled.height(), 50);

    // Async requestFile() validation, deduplication, and completion.
    ArtworkCache cache{4U};
    EXPECT_FALSE(cache.requestFile(std::string{}, pngPath, QSize{64, 64}));
    EXPECT_FALSE(cache.requestFile("k", QString{}, QSize{64, 64}));

    bool gotCallback{false};
    QPixmap received{};
    ASSERT_TRUE(cache.requestFile("poster", pngPath, QSize{80, 80},
                                  [&](const std::string&, const QPixmap& pm) {
                                      gotCallback = true;
                                      received = pm;
                                  }));
    // Duplicate key while in-flight is deduplicated.
    EXPECT_FALSE(cache.requestFile("poster", pngPath, QSize{80, 80}));

    EXPECT_TRUE(QThreadPool::globalInstance()->waitForDone(5000));
    QCoreApplication::processEvents();
    EXPECT_TRUE(gotCallback);
    EXPECT_FALSE(received.isNull());
    EXPECT_EQ(cache.inFlightCount(), 0U);
    EXPECT_EQ(cache.size(), 1U);

    // Subsequent call hits LRU cache synchronously.
    bool gotHit{false};
    ASSERT_TRUE(cache.requestFile("poster", pngPath, QSize{80, 80},
                                  [&](const std::string&, const QPixmap& pm) {
                                      gotHit = !pm.isNull();
                                  }));
    EXPECT_TRUE(gotHit);
    EXPECT_EQ(cache.inFlightCount(), 0U);

    // Corrupt file completes cleanly and releases in-flight slot.
    bool gotBadCb{false};
    QPixmap badPm{};
    ASSERT_TRUE(cache.requestFile("bad", badPath, QSize{64, 64},
                                  [&](const std::string&, const QPixmap& pm) {
                                      gotBadCb = true;
                                      badPm = pm;
                                  }));
    EXPECT_TRUE(QThreadPool::globalInstance()->waitForDone(5000));
    QCoreApplication::processEvents();
    EXPECT_TRUE(gotBadCb);
    EXPECT_TRUE(badPm.isNull());
    EXPECT_EQ(cache.inFlightCount(), 0U);

    // Destruction while in-flight must not crash.
    {
        ArtworkCache ephemeral{2U};
        static_cast<void>(ephemeral.requestFile("ephem", pngPath, QSize{64, 64}));
    }
    EXPECT_TRUE(QThreadPool::globalInstance()->waitForDone(5000));
    QCoreApplication::processEvents();
}

TEST(FileManagerQtTest, FilterDebounceAndFacetCoalescingBatchUpdates) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};

    // Programmatic setFilterText() applies synchronously and leaves no pending timer.
    win.setFilterText(QStringLiteral("matrix"));
    EXPECT_FALSE(win.hasPendingFilter());

    // Rapid interactive edits in filterEdit_ arm the debounce timer instead of applying immediately.
    auto* filterEdit{win.findChild<QLineEdit*>()};
    ASSERT_NE(filterEdit, nullptr);
    filterEdit->setText(QStringLiteral("m"));
    filterEdit->setText(QStringLiteral("ma"));
    filterEdit->setText(QStringLiteral("mat"));
    EXPECT_TRUE(win.hasPendingFilter());

    // Programmatic call cancels the pending debounce timer.
    win.setFilterText(QStringLiteral("dune"));
    EXPECT_FALSE(win.hasPendingFilter());

    // FacetFilterBar coalesces rapid checkbox toggles into a single criteriaChanged emission.
    tfm::gui::FacetFilterBar bar{};
    QSignalSpy spy{&bar, &tfm::gui::FacetFilterBar::criteriaChanged};
    const auto checks{bar.findChildren<QCheckBox*>()};
    ASSERT_GE(checks.size(), 3);
    checks[0]->setChecked(true);
    checks[1]->setChecked(true);
    checks[2]->setChecked(true);
    EXPECT_TRUE(bar.hasPendingEmit());
    EXPECT_EQ(spy.count(), 0);

    // Waiting for the single-shot debounce timer emits exactly once.
    ASSERT_TRUE(spy.wait(tfm::gui::kFilterDebounceMs + 400));
    EXPECT_EQ(spy.count(), 1);
    EXPECT_FALSE(bar.hasPendingEmit());

    // applyCriteria() and clearFilters() cancel pending debounce and emit synchronously.
    checks[0]->setChecked(false);
    EXPECT_TRUE(bar.hasPendingEmit());
    bar.clearFilters();
    EXPECT_FALSE(bar.hasPendingEmit());
    EXPECT_EQ(spy.count(), 2);
}

TEST(FileManagerQtTest, FacetFilterBarContextualVisibilityByPage) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};

    tfm::gui::FacetFilterBar* bar{win.facetFilterBar()};
    ASSERT_NE(bar, nullptr);

    // Non-media pages hide FacetFilterBar.
    const int hiddenPages[]{0, 3, 4, 5, 6};
    for (const int page : hiddenPages) {
        win.selectPage(page);
        EXPECT_TRUE(bar->isHidden()) << "FacetFilterBar should be hidden on page " << page;
    }

    // Movies (1) and TV Shows (2) show FacetFilterBar collapsed by default.
    const int mediaPages[]{1, 2};
    for (const int page : mediaPages) {
        win.selectPage(page);
        EXPECT_FALSE(bar->isHidden()) << "FacetFilterBar should be visible on page " << page;
        EXPECT_FALSE(bar->isDrawerVisible());
        EXPECT_FALSE(bar->isExtendedVisible());
    }
}

TEST(FileManagerQtTest, FacetFilterBarDrawerToggleBadgeAndClear) {
    tfm::gui::FacetFilterBar bar{};
    auto* filtersBtn{bar.findChild<QPushButton*>(QStringLiteral("facetFiltersBtn"))};
    auto* clearBtn{bar.findChild<QPushButton*>(QStringLiteral("facetClearBtn"))};
    ASSERT_NE(filtersBtn, nullptr);
    ASSERT_NE(clearBtn, nullptr);

    EXPECT_FALSE(bar.isDrawerVisible());
    EXPECT_FALSE(bar.isExtendedVisible());
    EXPECT_EQ(bar.activeFilterCount(), 0);
    EXPECT_EQ(filtersBtn->text(), QStringLiteral("Filters"));
    EXPECT_TRUE(clearBtn->isHidden());

    filtersBtn->setChecked(true);
    EXPECT_TRUE(bar.isDrawerVisible());
    filtersBtn->setChecked(false);
    EXPECT_FALSE(bar.isDrawerVisible());

    // setExtendedVisible(true) must also reveal drawerRow_ so isExtendedVisible() stays consistent.
    bar.setExtendedVisible(true);
    EXPECT_TRUE(bar.isDrawerVisible());
    EXPECT_TRUE(bar.isExtendedVisible());

    // Setting hasMovieSet and movieSet together counts as one facet, not two.
    tfm::media::MediaFilterCriteria crit{};
    crit.hasNfo = tfm::media::TriFilter::OnlyNo;
    crit.resolution = tfm::media::ResolutionFilter::Uhd4K;
    crit.hasMovieSet = tfm::media::TriFilter::OnlyYes;
    crit.movieSet = "Dune";
    bar.applyCriteria(crit);
    EXPECT_EQ(bar.activeFilterCount(), 3);
    EXPECT_EQ(filtersBtn->text(), QStringLiteral("Filters (3)"));
    EXPECT_FALSE(clearBtn->isHidden());

    // Clear resets count, badge, and hides Clear button while keeping drawer open.
    clearBtn->click();
    EXPECT_EQ(bar.activeFilterCount(), 0);
    EXPECT_EQ(filtersBtn->text(), QStringLiteral("Filters"));
    EXPECT_TRUE(clearBtn->isHidden());
    EXPECT_TRUE(bar.isDrawerVisible());
}

TEST(FileManagerQtTest, NavRailBoundsAndSplitterSizingPolicy) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};

    auto* navRail{win.findChild<QListWidget*>(QStringLiteral("navRail"))};
    auto* splitter{win.findChild<QSplitter*>(QStringLiteral("mainSplitter"))};
    ASSERT_NE(navRail, nullptr);
    ASSERT_NE(splitter, nullptr);

    EXPECT_EQ(navRail->horizontalScrollBarPolicy(), Qt::ScrollBarAlwaysOff);
    EXPECT_EQ(navRail->textElideMode(), Qt::ElideRight);
    EXPECT_EQ(navRail->minimumWidth(), 160);
    EXPECT_EQ(navRail->maximumWidth(), 200);

    ASSERT_EQ(splitter->count(), 3);
    EXPECT_FALSE(splitter->childrenCollapsible());

    // Show offscreen so Qt runs layout and applies splitter sizes and pane minimums.
    win.show();
    QCoreApplication::processEvents();

    // Inspector starts hidden until selection or Tools -> Show Inspector.
    const QList<int> initSizes{splitter->sizes()};
    ASSERT_EQ(initSizes.size(), 3);
    EXPECT_GE(initSizes[0], 160);
    EXPECT_LE(initSizes[0], 200);
    EXPECT_GE(initSizes[1], 320);
    EXPECT_EQ(initSizes[2], 0);

    auto* toggleInspector{win.findChild<QAction*>(QStringLiteral("toggleInspectorAct"))};
    ASSERT_NE(toggleInspector, nullptr);
    toggleInspector->setChecked(true);
    QCoreApplication::processEvents();
    const QList<int> openSizes{splitter->sizes()};
    ASSERT_EQ(openSizes.size(), 3);
    EXPECT_GE(openSizes[2], 260);

    // Narrow edge case: no pane collapses to 0 and horizontal scrollbar stays off.
    win.resize(800, 600);
    QCoreApplication::processEvents();
    const QList<int> narrowSizes{splitter->sizes()};
    ASSERT_EQ(narrowSizes.size(), 3);
    EXPECT_GT(narrowSizes[0], 0);
    EXPECT_GT(narrowSizes[1], 0);
    EXPECT_GT(narrowSizes[2], 0);
    EXPECT_EQ(navRail->horizontalScrollBarPolicy(), Qt::ScrollBarAlwaysOff);

    // Wide edge case: nav rail stays capped at 200 px instead of stealing center space.
    win.resize(1600, 900);
    QCoreApplication::processEvents();
    const QList<int> wideSizes{splitter->sizes()};
    ASSERT_EQ(wideSizes.size(), 3);
    EXPECT_LE(wideSizes[0], 200);
    EXPECT_GE(wideSizes[1], 320);
}

TEST(FileManagerQtTest, InspectorTabsDefaultStateAndToggles) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};

    auto* tabs{win.findChild<QTabWidget*>(QStringLiteral("inspectorTabs"))};
    auto* toggleInspector{win.findChild<QAction*>(QStringLiteral("toggleInspectorAct"))};
    auto* toggleTraffic{win.findChild<QAction*>(QStringLiteral("toggleTrafficAct"))};
    ASSERT_NE(tabs, nullptr);
    ASSERT_NE(toggleInspector, nullptr);
    ASSERT_NE(toggleTraffic, nullptr);
    ASSERT_NE(win.trafficInspector(), nullptr);

    EXPECT_TRUE(tabs->isHidden());
    EXPECT_FALSE(tabs->usesScrollButtons());
    EXPECT_EQ(tabs->count(), 4);
    EXPECT_EQ(tabs->tabText(0), QStringLiteral("Files"));
    EXPECT_EQ(tabs->tabText(1), QStringLiteral("Details"));
    EXPECT_EQ(tabs->tabText(2), QStringLiteral("NFO"));
    EXPECT_EQ(tabs->tabText(3), QStringLiteral("Traffic"));
    EXPECT_FALSE(tabs->isTabVisible(3));

    auto* mediaFilesView{qobject_cast<QTableView*>(tabs->widget(0))};
    ASSERT_NE(mediaFilesView, nullptr);
    EXPECT_TRUE(mediaFilesView->isColumnHidden(tfm::qt::MediaFilesModel::kColModified));
    EXPECT_EQ(mediaFilesView->horizontalHeader()->sectionResizeMode(tfm::qt::MediaFilesModel::kColPath),
              QHeaderView::Interactive);
    EXPECT_EQ(mediaFilesView->columnWidth(tfm::qt::MediaFilesModel::kColPath), 160);
    mediaFilesView->setColumnWidth(tfm::qt::MediaFilesModel::kColPath, 220);
    EXPECT_EQ(mediaFilesView->columnWidth(tfm::qt::MediaFilesModel::kColPath), 220);
    EXPECT_EQ(mediaFilesView->horizontalHeader()->sectionResizeMode(tfm::qt::MediaFilesModel::kColSize),
              QHeaderView::Interactive);

    // Enabling Traffic reveals both the tab and the inspector pane and selects tab 3.
    toggleTraffic->setChecked(true);
    EXPECT_TRUE(tabs->isTabVisible(3));
    EXPECT_FALSE(tabs->isHidden());
    EXPECT_EQ(tabs->currentIndex(), 3);
    EXPECT_TRUE(toggleInspector->isChecked());

    // Disabling Traffic hides the tab and falls back to tab 0.
    toggleTraffic->setChecked(false);
    EXPECT_FALSE(tabs->isTabVisible(3));
    EXPECT_EQ(tabs->currentIndex(), 0);

    // Disabling Inspector hides the pane.
    toggleInspector->setChecked(false);
    EXPECT_TRUE(tabs->isHidden());
}

TEST(FileManagerQtTest, InspectorAutoRevealsOnCatalogSelection) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    tfm::media::Movie m{};
    m.id = tfm::media::MediaId{1U};
    m.title = "Arrival";
    ctrl.movieModel()->setMovies({m});

    MainWindow win{ctrl};
    win.selectPage(1);
    auto* tabs{win.findChild<QTabWidget*>(QStringLiteral("inspectorTabs"))};
    ASSERT_NE(tabs, nullptr);
    EXPECT_TRUE(tabs->isHidden());

    QTableView* movieView{win.tableViewForKey(QStringLiteral("movies"))};
    ASSERT_NE(movieView, nullptr);
    ASSERT_NE(movieView->model(), nullptr);
    ASSERT_GE(movieView->model()->rowCount(), 1);
    movieView->setCurrentIndex(movieView->model()->index(0, 0));
    EXPECT_FALSE(tabs->isHidden());
}

TEST(FileManagerQtTest, FileTableColumnProportionsFavorPathAndAvoidResizeToContents) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};

    QTableView* fileView{win.tableViewForKey(QStringLiteral("files"))};
    ASSERT_NE(fileView, nullptr);
    QHeaderView* header{fileView->horizontalHeader()};
    ASSERT_NE(header, nullptr);

    EXPECT_FALSE(header->stretchLastSection());
    EXPECT_EQ(header->sectionResizeMode(tfm::qt::FileTableModel::kColPath),
              QHeaderView::Interactive);
    EXPECT_EQ(header->sectionResizeMode(tfm::qt::FileTableModel::kColKind),
              QHeaderView::Interactive);
    EXPECT_EQ(header->sectionResizeMode(tfm::qt::FileTableModel::kColSize),
              QHeaderView::Interactive);
    EXPECT_EQ(header->sectionResizeMode(tfm::qt::FileTableModel::kColModified),
              QHeaderView::Interactive);
    EXPECT_EQ(fileView->columnWidth(tfm::qt::FileTableModel::kColPath), 480);
    EXPECT_EQ(fileView->columnWidth(tfm::qt::FileTableModel::kColKind), 72);
    EXPECT_EQ(fileView->columnWidth(tfm::qt::FileTableModel::kColSize), 88);
    EXPECT_EQ(fileView->columnWidth(tfm::qt::FileTableModel::kColModified), 140);

    // Path must remain manually resizable by the user.
    fileView->setColumnWidth(tfm::qt::FileTableModel::kColPath, 250);
    EXPECT_EQ(fileView->columnWidth(tfm::qt::FileTableModel::kColPath), 250);
}

TEST(FileManagerQtTest, FilePageEmptyStateSwitchesBetweenNoSourcesFilterMissAndRows) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};

    auto* stack{win.findChild<QStackedWidget*>(QStringLiteral("filePageStack"))};
    auto* label{win.findChild<QLabel*>(QStringLiteral("fileEmptyLabel"))};
    auto* btn{win.findChild<QPushButton*>(QStringLiteral("fileEmptyBtn"))};
    ASSERT_NE(stack, nullptr);
    ASSERT_NE(label, nullptr);
    ASSERT_NE(btn, nullptr);

    // No sources scanned yet.
    EXPECT_EQ(stack->currentIndex(), 1);
    EXPECT_EQ(label->text(), QStringLiteral("No sources scanned yet"));
    EXPECT_EQ(btn->text(), QStringLiteral("Add Data Source..."));

    // Seeding an entry switches to the file table.
    const auto rel{tfm::file::RelativePath::create("movies/Arrival.mkv")};
    ASSERT_TRUE(rel.has_value());
    tfm::file::ScannedEntry entry{
        *rel, tfm::file::FileStat{1024U, 1700000000000, false}, tfm::file::MediaFileKind::Video};
    ctrl.fileModel()->setEntries({entry});
    EXPECT_EQ(stack->currentIndex(), 0);

    // Non-matching filter shows filter-miss prompt and Clear Filter button.
    win.setFilterText(QStringLiteral("zzz_no_match"));
    EXPECT_EQ(stack->currentIndex(), 1);
    EXPECT_EQ(label->text(), QStringLiteral("No items match the current filter"));
    EXPECT_EQ(btn->text(), QStringLiteral("Clear Filter"));

    // Clicking Clear Filter restores table view.
    btn->click();
    EXPECT_EQ(stack->currentIndex(), 0);

    // Clearing model returns to no-sources prompt.
    ctrl.fileModel()->setEntries({});
    EXPECT_EQ(stack->currentIndex(), 1);
    EXPECT_EQ(label->text(), QStringLiteral("No sources scanned yet"));
    EXPECT_EQ(btn->text(), QStringLiteral("Add Data Source..."));
}

TEST(FileManagerQtTest, TaskProgressBarHidesWhenIdleAndHandlesTransitions) {
    tfm::gui::TaskProgressBarWidget barWidget{};
    auto* bar{barWidget.findChild<QProgressBar*>(QStringLiteral("taskProgressBar"))};
    ASSERT_NE(bar, nullptr);

    // Startup idle hides the progress bar while keeping the label visible.
    EXPECT_EQ(barWidget.labelText(), QStringLiteral("Jobs: Idle"));
    EXPECT_TRUE(bar->isHidden());

    // Determinate active job shows bar with updated value and range.
    barWidget.updateStatus(1, 40, QStringLiteral("Hashing"));
    EXPECT_FALSE(bar->isHidden());
    EXPECT_EQ(bar->minimum(), 0);
    EXPECT_EQ(bar->maximum(), 100);
    EXPECT_EQ(bar->value(), 40);

    // Indeterminate active job keeps bar visible with busy range (0, 0).
    barWidget.updateStatus(2, -1, QStringLiteral("Probing"));
    EXPECT_FALSE(bar->isHidden());
    EXPECT_EQ(bar->minimum(), 0);
    EXPECT_EQ(bar->maximum(), 0);

    // Zero and negative remaining counts return to idle and hide bar.
    barWidget.updateStatus(0, 100, QStringLiteral("Done"));
    EXPECT_TRUE(bar->isHidden());
    EXPECT_EQ(bar->value(), 0);
    EXPECT_EQ(barWidget.labelText(), QStringLiteral("Jobs: Idle"));

    barWidget.updateStatus(-3, 50, QStringLiteral("Negative"));
    EXPECT_TRUE(bar->isHidden());
    EXPECT_EQ(bar->value(), 0);
    EXPECT_EQ(barWidget.labelText(), QStringLiteral("Jobs: Idle"));

    // Long headline truncation keeps bar visible and inserts ellipsis.
    const QString longHeadline{QString(80, QLatin1Char{'a'})};
    barWidget.updateStatus(1, 75, longHeadline);
    EXPECT_FALSE(bar->isHidden());
    EXPECT_NE(barWidget.labelText().indexOf(QStringLiteral("...")), -1);
}

TEST(FileManagerQtTest, FilterEditClearButtonAndEscShortcut) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};

    auto* filterEdit{win.findChild<QLineEdit*>(QStringLiteral("filterEdit"))};
    ASSERT_NE(filterEdit, nullptr);
    EXPECT_TRUE(filterEdit->isClearButtonEnabled());

    auto* clearSc{win.findChild<QShortcut*>(QStringLiteral("shortcutClearFilter"))};
    ASSERT_NE(clearSc, nullptr);
    EXPECT_EQ(clearSc->key(), QKeySequence(Qt::Key_Escape));
    EXPECT_EQ(clearSc->context(), Qt::WidgetShortcut);

    filterEdit->setText(QStringLiteral("matrix"));
    EXPECT_TRUE(win.hasPendingFilter());
    emit clearSc->activated();
    EXPECT_TRUE(filterEdit->text().isEmpty());
    EXPECT_FALSE(win.hasPendingFilter());

    // Activating Esc when already empty is a safe no-op.
    emit clearSc->activated();
    EXPECT_TRUE(filterEdit->text().isEmpty());
}

TEST(FileManagerQtTest, MainWindowShortcutsWireActionsAndPages) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};

    auto* focusSc{win.findChild<QShortcut*>(QStringLiteral("shortcutFocusFilter"))};
    ASSERT_NE(focusSc, nullptr);
    EXPECT_EQ(focusSc->key(), QKeySequence(Qt::CTRL | Qt::Key_F));
    EXPECT_EQ(focusSc->context(), Qt::WindowShortcut);

    auto* toggleInspector{win.findChild<QAction*>(QStringLiteral("toggleInspectorAct"))};
    ASSERT_NE(toggleInspector, nullptr);
    EXPECT_EQ(toggleInspector->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_I));

    QToolBar* toolbar{win.findChild<QToolBar*>(QStringLiteral("libraryToolBar"))};
    ASSERT_NE(toolbar, nullptr);
    QAction* scanAct{nullptr};
    for (QAction* act : toolbar->actions()) {
        if (act != nullptr && act->text() == QStringLiteral("Scan")) {
            scanAct = act;
            break;
        }
    }
    ASSERT_NE(scanAct, nullptr);
    const QList<QKeySequence> scanKeys{scanAct->shortcuts()};
    ASSERT_EQ(scanKeys.size(), 2);
    EXPECT_EQ(scanKeys[0], QKeySequence(Qt::Key_F5));
    EXPECT_EQ(scanKeys[1], QKeySequence(Qt::CTRL | Qt::Key_R));
    EXPECT_FALSE(scanAct->toolTip().isEmpty());

    for (int i{0}; i < 7; ++i) {
        auto* pageSc{win.findChild<QShortcut*>(QStringLiteral("shortcutPage%1").arg(i + 1))};
        ASSERT_NE(pageSc, nullptr) << "Missing shortcutPage" << (i + 1);
        EXPECT_EQ(pageSc->key(), QKeySequence(Qt::CTRL | (Qt::Key_1 + i)));
        EXPECT_EQ(pageSc->context(), Qt::WindowShortcut);
        emit pageSc->activated();
        EXPECT_EQ(win.currentPage(), i);
    }
}

TEST(FileManagerQtTest, CatalogEmptyStatesCoverMoviesTvShowsAndMusic) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};

    auto* movieStack{win.findChild<QStackedWidget*>(QStringLiteral("moviePageStack"))};
    auto* tvStack{win.findChild<QStackedWidget*>(QStringLiteral("tvPageStack"))};
    auto* musicStack{win.findChild<QStackedWidget*>(QStringLiteral("musicPageStack"))};
    auto* movieLabel{win.findChild<QLabel*>(QStringLiteral("movieEmptyLabel"))};
    auto* movieBtn{win.findChild<QPushButton*>(QStringLiteral("movieEmptyBtn"))};
    ASSERT_NE(movieStack, nullptr);
    ASSERT_NE(tvStack, nullptr);
    ASSERT_NE(musicStack, nullptr);
    ASSERT_NE(movieLabel, nullptr);
    ASSERT_NE(movieBtn, nullptr);

    // Startup: all 3 show no-sources prompt.
    EXPECT_EQ(movieStack->currentIndex(), 1);
    EXPECT_EQ(tvStack->currentIndex(), 1);
    EXPECT_EQ(musicStack->currentIndex(), 1);
    EXPECT_EQ(movieLabel->text(), QStringLiteral("No sources scanned yet"));
    EXPECT_EQ(movieBtn->text(), QStringLiteral("Add Data Source..."));

    // Seed one item in each model -> all 3 switch to table (index 0).
    tfm::media::Movie m{};
    m.id = tfm::media::MediaId{1U};
    m.title = "Arrival";
    ctrl.movieModel()->setMovies({m});

    tfm::media::TvShow s{};
    s.id = tfm::media::MediaId{2U};
    s.title = "Severance";
    ctrl.tvShowModel()->setShows({s});

    tfm::media::Song song{};
    song.id = tfm::media::MediaId{3U};
    song.title = "Time";
    ctrl.musicModel()->setSongs({song});

    EXPECT_EQ(movieStack->currentIndex(), 0);
    EXPECT_EQ(tvStack->currentIndex(), 0);
    EXPECT_EQ(musicStack->currentIndex(), 0);

    // Text filter miss -> all 3 show filter-miss prompt.
    win.setFilterText(QStringLiteral("zzz_no_match"));
    EXPECT_EQ(movieStack->currentIndex(), 1);
    EXPECT_EQ(tvStack->currentIndex(), 1);
    EXPECT_EQ(musicStack->currentIndex(), 1);
    EXPECT_EQ(movieLabel->text(), QStringLiteral("No items match the current filter"));
    EXPECT_EQ(movieBtn->text(), QStringLiteral("Clear Filter"));

    // Clicking Clear Filter restores all 3 tables.
    movieBtn->click();
    EXPECT_EQ(movieStack->currentIndex(), 0);
    EXPECT_EQ(tvStack->currentIndex(), 0);
    EXPECT_EQ(musicStack->currentIndex(), 0);

    // Facet filter miss on Movies triggers Clear Filter and clicking resets facets.
    tfm::media::MediaFilterCriteria crit{};
    crit.resolution = tfm::media::ResolutionFilter::Uhd4K;
    win.facetFilterBar()->applyCriteria(crit);
    EXPECT_EQ(movieStack->currentIndex(), 1);
    EXPECT_EQ(movieBtn->text(), QStringLiteral("Clear Filter"));
    movieBtn->click();
    EXPECT_EQ(movieStack->currentIndex(), 0);
    EXPECT_EQ(win.facetFilterBar()->activeFilterCount(), 0);

    // Clearing models returns all 3 to no-sources prompt.
    ctrl.movieModel()->setMovies({});
    ctrl.tvShowModel()->setShows({});
    ctrl.musicModel()->setSongs({});
    EXPECT_EQ(movieStack->currentIndex(), 1);
    EXPECT_EQ(tvStack->currentIndex(), 1);
    EXPECT_EQ(musicStack->currentIndex(), 1);
    EXPECT_EQ(movieLabel->text(), QStringLiteral("No sources scanned yet"));
}

TEST(FileManagerQtTest, FilterEditVisibilityAndPlaceholderTrackActivePage) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};

    auto* filterEdit{win.findChild<QLineEdit*>(QStringLiteral("filterEdit"))};
    ASSERT_NE(filterEdit, nullptr);

    const char* expectedPlaceholders[]{
        "Filter files... (Ctrl+F)",
        "Filter movies... (Ctrl+F)",
        "Filter TV shows... (Ctrl+F)",
        "Filter music... (Ctrl+F)",
    };
    for (int p{0}; p < 4; ++p) {
        win.selectPage(p);
        EXPECT_FALSE(filterEdit->isHidden()) << "Page " << p;
        EXPECT_EQ(filterEdit->placeholderText(), QString::fromLatin1(expectedPlaceholders[p]));
    }

    for (int p{4}; p <= 6; ++p) {
        win.selectPage(p);
        EXPECT_TRUE(filterEdit->isHidden()) << "Page " << p;
    }

    win.selectPage(1);
    EXPECT_FALSE(filterEdit->isHidden());
    EXPECT_EQ(filterEdit->placeholderText(), QStringLiteral("Filter movies... (Ctrl+F)"));
}

TEST(FileManagerQtTest, MoviesSetsToggleAndTvTreeToggleRespectPageStacks) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};

    auto* movieStack{win.findChild<QStackedWidget*>(QStringLiteral("moviePageStack"))};
    auto* tvStack{win.findChild<QStackedWidget*>(QStringLiteral("tvPageStack"))};
    ASSERT_NE(movieStack, nullptr);
    ASSERT_NE(tvStack, nullptr);

    QPushButton* setsBtn{nullptr};
    QPushButton* treeBtn{nullptr};
    for (QPushButton* btn : win.findChildren<QPushButton*>()) {
        if (btn->text() == QStringLiteral("Sets View")) {
            setsBtn = btn;
        } else if (btn->text().startsWith(QStringLiteral("Tree View"))) {
            treeBtn = btn;
        }
    }
    ASSERT_NE(setsBtn, nullptr);
    ASSERT_NE(treeBtn, nullptr);

    win.selectPage(1);
    EXPECT_FALSE(movieStack->isHidden());
    setsBtn->setChecked(true);
    EXPECT_TRUE(movieStack->isHidden());
    setsBtn->setChecked(false);
    EXPECT_FALSE(movieStack->isHidden());

    win.selectPage(2);
    EXPECT_FALSE(tvStack->isHidden());
    treeBtn->setChecked(true);
    EXPECT_TRUE(tvStack->isHidden());
    treeBtn->setChecked(false);
    EXPECT_FALSE(tvStack->isHidden());
}

TEST(FileManagerQtTest, CatalogTablesFavorTitleAndAllowManualResize) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};

    struct TableSpec {
        const char* key;
        int titleCol;
    };
    const TableSpec specs[]{
        {"movies", tfm::qt::MovieTableModel::kColTitle},
        {"tvshows", tfm::qt::TvShowTableModel::kColTitle},
        {"music", tfm::qt::MusicTableModel::kColTitle},
    };

    for (const TableSpec& spec : specs) {
        QTableView* view{win.tableViewForKey(QString::fromLatin1(spec.key))};
        ASSERT_NE(view, nullptr) << spec.key;
        QHeaderView* header{view->horizontalHeader()};
        ASSERT_NE(header, nullptr) << spec.key;
        EXPECT_FALSE(header->stretchLastSection()) << spec.key;

        const int titleWidth{view->columnWidth(spec.titleCol)};
        for (int c{0}; c < header->count(); ++c) {
            EXPECT_EQ(header->sectionResizeMode(c), QHeaderView::Interactive)
                << spec.key << " col " << c;
            if (c != spec.titleCol) {
                EXPECT_GT(titleWidth, view->columnWidth(c)) << spec.key << " col " << c;
            }
        }

        // Title column must stay manually resizable.
        view->setColumnWidth(spec.titleCol, 320);
        EXPECT_EQ(view->columnWidth(spec.titleCol), 320) << spec.key;
    }
}

TEST(FileManagerQtTest, WindowLayoutPersistsAcrossRestartAndFallsBackOnCorruptJson) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/cfg"), tfm::file::FileError::Ok);

    // Session 1: resize, open Traffic (and inspector), and close to persist ui_prefs.json.
    {
        FileManagerController ctrl{fs};
        ctrl.setDataDir(QStringLiteral("/cfg"));
        MainWindow win{ctrl};
        win.resize(1280, 800);
        auto* toggleTraffic{win.findChild<QAction*>(QStringLiteral("toggleTrafficAct"))};
        ASSERT_NE(toggleTraffic, nullptr);
        toggleTraffic->setChecked(true);
        win.close();
    }

    // Session 2: fresh controller/window restores saved geometry and toggles.
    {
        FileManagerController ctrl{fs};
        ctrl.setDataDir(QStringLiteral("/cfg"));
        MainWindow win{ctrl};
        EXPECT_EQ(win.width(), 1280);
        EXPECT_EQ(win.height(), 800);
        auto* tabs{win.findChild<QTabWidget*>(QStringLiteral("inspectorTabs"))};
        ASSERT_NE(tabs, nullptr);
        EXPECT_FALSE(tabs->isHidden());
        EXPECT_TRUE(tabs->isTabVisible(3));
        EXPECT_EQ(tabs->currentIndex(), 3);
    }

    // Session 3: corrupt ui_prefs.json falls back cleanly to safe defaults.
    ASSERT_EQ(fs.writeAtomic("/cfg/ui_prefs.json", toBytes("{corrupt")), tfm::file::FileError::Ok);
    {
        FileManagerController ctrl{fs};
        ctrl.setDataDir(QStringLiteral("/cfg"));
        MainWindow win{ctrl};
        EXPECT_EQ(win.width(), static_cast<int>(tfm::media::WindowLayout::kDefaultWidth));
        EXPECT_EQ(win.height(), static_cast<int>(tfm::media::WindowLayout::kDefaultHeight));
        auto* tabs{win.findChild<QTabWidget*>(QStringLiteral("inspectorTabs"))};
        ASSERT_NE(tabs, nullptr);
        EXPECT_TRUE(tabs->isHidden());
        EXPECT_FALSE(tabs->isTabVisible(3));
    }
}

TEST(FileManagerQtTest, WorkspacePageEnumMatchesNavRailAndHandlesOutOfBounds) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};

    const tfm::gui::WorkspacePage pages[]{
        tfm::gui::WorkspacePage::Files,
        tfm::gui::WorkspacePage::Movies,
        tfm::gui::WorkspacePage::TvShows,
        tfm::gui::WorkspacePage::Music,
        tfm::gui::WorkspacePage::Sync,
        tfm::gui::WorkspacePage::Duplicates,
        tfm::gui::WorkspacePage::StorageMap,
    };
    for (int i{0}; i < 7; ++i) {
        EXPECT_EQ(tfm::gui::pageIndex(pages[i]), i);
        win.selectPage(tfm::gui::pageIndex(pages[i]));
        EXPECT_EQ(win.currentPage(), i);
    }

    // Out-of-bounds indices must be ignored safely without changing current page.
    win.selectPage(tfm::gui::pageIndex(tfm::gui::WorkspacePage::Movies));
    win.selectPage(-1);
    EXPECT_EQ(win.currentPage(), tfm::gui::pageIndex(tfm::gui::WorkspacePage::Movies));
    win.selectPage(99);
    EXPECT_EQ(win.currentPage(), tfm::gui::pageIndex(tfm::gui::WorkspacePage::Movies));
}

TEST(FileManagerQtTest, ScraperSettingsDialogCommonTabDefaultsSaveResetAndEdgeCases) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    tfm::scraper::ScraperRegistry reg{};
    ASSERT_TRUE(reg.registerProvider(std::make_shared<tfm::qt_test::QtMockMetaScraper>()));
    ctrl.setScraperRegistry(&reg);

    tfm::media::MoviesConfig mc{ctrl.moviesConfig()};
    mc.renamerFolderPattern = "${title} [${year}]";
    ctrl.updateMoviesConfig(mc);

    tfm::qt::ScraperSettingsDialog dlg{ctrl};
    auto* tabs{dlg.findChild<QTabWidget*>(QStringLiteral("scraperSettingsTabs"))};
    ASSERT_NE(tabs, nullptr);
    ASSERT_EQ(tabs->count(), 5);
    EXPECT_EQ(tabs->tabText(0), QStringLiteral("Common"));
    EXPECT_EQ(tabs->tabText(1), QStringLiteral("Providers"));
    EXPECT_EQ(tabs->tabText(2), QStringLiteral("Doctor"));
    EXPECT_EQ(tabs->tabText(3), QStringLiteral("Pins && Retry"));
    EXPECT_EQ(tabs->tabText(4), QStringLiteral("HTTP Log"));

    auto* provList{dlg.findChild<QListWidget*>(QStringLiteral("providerList"))};
    ASSERT_NE(provList, nullptr);
    EXPECT_TRUE(provList->uniformItemSizes());

    auto* moduleCombo{dlg.findChild<QComboBox*>(QStringLiteral("commonModuleCombo"))};
    auto* fallbackEdit{dlg.findChild<QLineEdit*>(QStringLiteral("commonFallbackEdit"))};
    auto* certEdit{dlg.findChild<QLineEdit*>(QStringLiteral("commonCertCountryEdit"))};
    auto* relEdit{dlg.findChild<QLineEdit*>(QStringLiteral("commonReleaseCountryEdit"))};
    auto* scoreSpin{dlg.findChild<QDoubleSpinBox*>(QStringLiteral("commonMinScoreSpin"))};
    auto* owCombo{dlg.findChild<QComboBox*>(QStringLiteral("commonOverwriteCombo"))};
    auto* ratingEdit{dlg.findChild<QLineEdit*>(QStringLiteral("commonRatingSourcesEdit"))};
    auto* artLangsEdit{dlg.findChild<QLineEdit*>(QStringLiteral("commonArtLangsEdit"))};
    auto* subLangsEdit{dlg.findChild<QLineEdit*>(QStringLiteral("commonSubLangsEdit"))};
    auto* saveBtn{dlg.findChild<QPushButton*>(QStringLiteral("scraperSaveBtn"))};
    auto* resetBtn{dlg.findChild<QPushButton*>(QStringLiteral("scraperResetBtn"))};
    auto* titleChk{dlg.findChild<QCheckBox*>(QStringLiteral("field_title"))};
    auto* plotChk{dlg.findChild<QCheckBox*>(QStringLiteral("field_plot"))};
    auto* taglineChk{dlg.findChild<QCheckBox*>(QStringLiteral("field_tagline"))};
    ASSERT_NE(moduleCombo, nullptr);
    ASSERT_NE(fallbackEdit, nullptr);
    ASSERT_NE(certEdit, nullptr);
    ASSERT_NE(relEdit, nullptr);
    ASSERT_NE(scoreSpin, nullptr);
    ASSERT_NE(owCombo, nullptr);
    ASSERT_NE(ratingEdit, nullptr);
    ASSERT_NE(artLangsEdit, nullptr);
    ASSERT_NE(subLangsEdit, nullptr);
    ASSERT_NE(saveBtn, nullptr);
    ASSERT_NE(resetBtn, nullptr);
    ASSERT_NE(titleChk, nullptr);
    ASSERT_NE(plotChk, nullptr);
    ASSERT_NE(taglineChk, nullptr);

    // Defaults loaded for Movies, TV Shows, and Music.
    EXPECT_EQ(certEdit->text(), QStringLiteral("US"));
    EXPECT_DOUBLE_EQ(scoreSpin->value(), 0.75);
    moduleCombo->setCurrentIndex(1);
    EXPECT_NE(fallbackEdit->text().indexOf(QStringLiteral("tmdb")), -1);
    moduleCombo->setCurrentIndex(2);
    EXPECT_TRUE(subLangsEdit->text().isEmpty());
    moduleCombo->setCurrentIndex(0);

    // Edit Common fields with messy CSV (whitespace, empties, duplicates) and subset of fields.
    tabs->setCurrentIndex(0);
    fallbackEdit->setText(QStringLiteral(" imdb , , tmdb , imdb "));
    certEdit->setText(QStringLiteral("DE"));
    relEdit->setText(QStringLiteral("GR"));
    scoreSpin->setValue(0.85);
    owCombo->setCurrentIndex(1);
    ratingEdit->setText(QStringLiteral("imdb, rotten_tomatoes, imdb"));
    artLangsEdit->setText(QStringLiteral("de, en"));
    subLangsEdit->setText(QStringLiteral("el, en"));
    taglineChk->setChecked(false);
    auto* certProvCombo{dlg.findChild<QComboBox*>(QStringLiteral("field_provider_certification"))};
    ASSERT_NE(certProvCombo, nullptr);
    const int provIdx{certProvCombo->findData(QStringLiteral("tmdb"))};
    ASSERT_GE(provIdx, 0);
    certProvCombo->setCurrentIndex(provIdx);
    saveBtn->click();

    const tfm::media::MoviesConfig saved{ctrl.moviesConfig()};
    EXPECT_EQ(saved.renamerFolderPattern, "${title} [${year}]");
    EXPECT_EQ(saved.scrape.fallbackScrapers, (std::vector<std::string>{"imdb", "tmdb"}));
    EXPECT_EQ(saved.scrape.certificationCountry, "DE");
    EXPECT_EQ(saved.scrape.releaseDateCountry, "GR");
    EXPECT_DOUBLE_EQ(saved.scrape.minMatchScore, 0.85);
    EXPECT_EQ(saved.scrape.overwritePolicy, tfm::media::ScrapeOverwritePolicy::OverwriteSelected);
    EXPECT_EQ(saved.scrape.ratingSources, (std::vector<std::string>{"imdb", "rotten_tomatoes"}));
    EXPECT_EQ(saved.scrape.artworkLanguages, (std::vector<std::string>{"de", "en"}));
    EXPECT_EQ(saved.scrape.subtitleLanguages, (std::vector<std::string>{"el", "en"}));
    EXPECT_FALSE(saved.scrape.enabledFields.empty());
    EXPECT_EQ(saved.scrape.enabledFields.size(), 28U);
    ASSERT_EQ(saved.scrape.fieldProviders.count("certification"), 1U);
    EXPECT_EQ(saved.scrape.fieldProviders.at("certification"), (std::vector<std::string>{"tmdb"}));

    // Reset to Defaults restores Movies defaults and updates UI controls.
    resetBtn->click();
    EXPECT_EQ(ctrl.moviesConfig().scrape.certificationCountry, "US");
    EXPECT_TRUE(ctrl.moviesConfig().scrape.releaseDateCountry.empty());
    EXPECT_DOUBLE_EQ(ctrl.moviesConfig().scrape.minMatchScore, 0.75);
    EXPECT_EQ(ctrl.moviesConfig().scrape.overwritePolicy,
              tfm::media::ScrapeOverwritePolicy::KeepExisting);
    EXPECT_TRUE(ctrl.moviesConfig().scrape.enabledFields.empty());
    EXPECT_TRUE(ctrl.moviesConfig().scrape.fieldProviders.empty());
    EXPECT_EQ(certEdit->text(), QStringLiteral("US"));
    EXPECT_TRUE(taglineChk->isChecked());
    EXPECT_EQ(certProvCombo->currentIndex(), 0);
}

TEST(FileManagerQtTest, ScraperSettingsDialogCheckHealthButton) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    tfm::scraper::ScraperRegistry reg{};
    ASSERT_TRUE(reg.registerProvider(std::make_shared<tfm::qt_test::QtMockMetaScraper>()));
    ctrl.setScraperRegistry(&reg);

    tfm::qt::ScraperSettingsDialog dlg{ctrl};
    auto* tabs{dlg.findChild<QTabWidget*>(QStringLiteral("scraperSettingsTabs"))};
    auto* healthBtn{dlg.findChild<QPushButton*>(QStringLiteral("scraperHealthBtn"))};
    auto* healthLabel{dlg.findChild<QLabel*>(QStringLiteral("scraperHealthLabel"))};
    ASSERT_NE(tabs, nullptr);
    ASSERT_NE(healthBtn, nullptr);
    ASSERT_NE(healthLabel, nullptr);

    // Switch to Providers tab so single active provider is probed.
    tabs->setCurrentIndex(1);

    int doneCount{0};
    QEventLoop loop{};
    QObject::connect(&ctrl, &FileManagerController::scraperDoctorCompleted,
                     &loop, [&](int, int) {
                         ++doneCount;
                         loop.quit();
                     });
    QTimer::singleShot(4000, &loop, &QEventLoop::quit);
    healthBtn->click();
    if (doneCount == 0) {
        loop.exec();
    }
    QCoreApplication::processEvents();

    EXPECT_EQ(doneCount, 1);
    EXPECT_TRUE(healthBtn->isEnabled());
    EXPECT_FALSE(healthLabel->text().isEmpty());
    EXPECT_TRUE(healthLabel->text().contains(QStringLiteral("no_http_client")));
}

TEST(FileManagerQtTest, ScraperSettingsDialogListsAllBuiltInProvidersAndSelectsFirst) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    tfm::scraper::NullHttpClient nullHttp{};
    tfm::scraper::ScraperRegistry reg{};
    reg.registerBuiltins(nullHttp, nullptr, ctrl.responseCache());
    ctrl.setHttpClient(&nullHttp);
    ctrl.setScraperRegistry(&reg);

    tfm::qt::ScraperSettingsDialog dlg{ctrl};
    auto* provList{dlg.findChild<QListWidget*>(QStringLiteral("providerList"))};
    auto* preferredCombo{dlg.findChild<QComboBox*>(QStringLiteral("commonPreferredCombo"))};
    ASSERT_NE(provList, nullptr);
    ASSERT_NE(preferredCombo, nullptr);
    EXPECT_EQ(provList->count(), 32);
    EXPECT_GE(preferredCombo->count(), 32);
    EXPECT_EQ(provList->currentRow(), 0);
    EXPECT_FALSE(provList->findItems(QStringLiteral("tmdb"), Qt::MatchExactly).isEmpty());

    auto* allowPriv{dlg.findChild<QCheckBox*>(QStringLiteral("allowPrivateBaseUrlChk"))};
    ASSERT_NE(allowPriv, nullptr);
    EXPECT_FALSE(allowPriv->isChecked());

    // Safe teardown clears raw pointers before reg and nullHttp unwind.
    ctrl.setScraperRegistry(nullptr);
    ctrl.setHttpClient(nullptr);
    EXPECT_TRUE(ctrl.allScraperIds().isEmpty());
}

} // namespace
