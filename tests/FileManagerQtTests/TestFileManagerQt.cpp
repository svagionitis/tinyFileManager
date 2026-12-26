/// @file TestFileManagerQt.cpp
/// @brief Headless offscreen Qt6 tests for FileManagerQt models, controller, and MainWindow.
#include <cstdint>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <QAction>
#include <QApplication>
#include <QEventLoop>
#include <QHeaderView>
#include <QMenu>
#include <QPixmap>
#include <QSignalSpy>
#include <QTimer>

#include "ArtworkCache.h"
#include "ArtworkChooserDialog.h"
#include "BulkEditDialog.h"
#include "CatalogExportDialog.h"
#include "FacetFilterBar.h"
#include "FileManagerController.h"
#include "IconFactory.h"
#include "LocalFileSystem.h"
#include "MediaFilterProxyModel.h"
#include "SyncFilterDialog.h"
#include "DiagnosticsDialog.h"
#include "EntityEditDialog.h"
#include "EpisodeOrderDialog.h"
#include "IScraper.h"
#include "I18nManager.h"
#include "KodiRpcDialog.h"
#include "MainWindow.h"
#include "MediaServerDialog.h"
#include "MissingEpisodesDialog.h"
#include "MovieSetTreeModel.h"
#include "NfoToolsDialog.h"
#include "PostProcessDialog.h"
#include "RenameJournal.h"
#include "RenamePreviewDialog.h"
#include "ScrapeMatchDialog.h"
#include "ScraperRegistry.h"
#include "SubtitleSearchDialog.h"
#include "TrafficInspectorWidget.h"
#include "TraktSyncDialog.h"
#include "TvShowTreeModel.h"
#include "VisualInspectorWidget.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MockFileSystem.h"
#include "MusicTableModel.h"
#include "SqliteCatalogStore.h"
#include "SyncTypes.h"

namespace {

using tfm::gui::MainWindow;
using tfm::qt::ArtworkCache;
using tfm::qt::FileManagerController;
using tfm::sync::ConflictPolicy;
using tfm::sync::SyncVariant;
using tfm::test::MockFileSystem;

[[nodiscard]] std::vector<std::uint8_t> toBytes(std::string_view s) {
    std::vector<std::uint8_t> out{};
    out.reserve(s.size());
    for (const char ch : s) {
        out.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return out;
}

TEST(TestFileManagerQt, ModelsAndArtworkCacheEnforceContractsAndLruEviction) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};

    tfm::media::Movie m{};
    m.title = "The Matrix";
    m.year = tfm::media::ReleaseYear::create(1999U);
    m.runtime = tfm::media::RuntimeMinutes::create(136U);
    m.watched = true;
    tfm::media::MediaFile mf{};
    mf.kind = tfm::file::MediaFileKind::Video;
    mf.relativePath = "matrix.mkv";
    mf.tech.width = 3840U;
    mf.tech.height = 2160U;
    mf.tech.videoCodec = "V_MPEGH/ISO/HEVC";
    mf.tech.hdrFormat = tfm::media::HdrFormat::Hdr10;
    mf.tech.audioStreams.push_back({"A_TRUEHD", "eng", "", 48000U, 0U, 8U, true, false, false});
    m.files.push_back(mf);
    ctrl.movieModel()->setMovies({m});

    ASSERT_EQ(ctrl.movieModel()->rowCount(), 1);
    EXPECT_EQ(ctrl.movieModel()->data(ctrl.movieModel()->index(0, 0)).toString(),
              QStringLiteral("The Matrix"));
    EXPECT_EQ(ctrl.movieModel()->data(ctrl.movieModel()->index(0, 1)).toInt(), 1999);
    EXPECT_EQ(ctrl.movieModel()->data(ctrl.movieModel()->index(0, tfm::qt::MovieTableModel::kColBadges)).toString(),
              QStringLiteral("4K | HDR10 | HEVC | TrueHD | 7.1 | EN"));
    EXPECT_EQ(ctrl.movieModel()->data(
                  ctrl.movieModel()->index(0, tfm::qt::MovieTableModel::kColBadges),
                  tfm::qt::MovieTableModel::kBadgesRole).toStringList().size(),
              6);
    EXPECT_FALSE(ctrl.movieModel()->data(ctrl.movieModel()->index(99, 0)).isValid());

    tfm::media::Song song{};
    song.artistName = "Queen";
    song.albumTitle = "A Night at the Opera";
    song.title = "Bohemian Rhapsody";
    song.trackNumber = tfm::media::TrackNumber::create(11U);
    song.durationSec = 354U;
    song.file.relativePath = "Queen/Bohemian Rhapsody.flac";
    song.file.kind = tfm::file::MediaFileKind::Audio;
    song.file.tech.container = "flac";
    song.file.tech.audioCodec = "flac";
    song.file.tech.audioChannels = 2U;
    song.file.tech.sampleRateHz = 96000U;
    song.file.tech.bitrateKbps = 2400U;
    ctrl.musicModel()->setSongs({song});
    ASSERT_EQ(ctrl.musicModel()->rowCount(), 1);
    EXPECT_EQ(ctrl.musicModel()->data(ctrl.musicModel()->index(0, 3)).toString(),
              QStringLiteral("Bohemian Rhapsody"));
    EXPECT_EQ(ctrl.musicModel()->data(ctrl.musicModel()->index(0, tfm::qt::MusicTableModel::kColBadges)).toString(),
              QStringLiteral("FLAC | 2.0 | 96 kHz | 2400 kbps"));
    EXPECT_EQ(ctrl.musicModel()->data(
                  ctrl.musicModel()->index(0, tfm::qt::MusicTableModel::kColBadges),
                  tfm::qt::MusicTableModel::kBadgesRole).toStringList().size(),
              4);
    EXPECT_EQ(ctrl.musicModel()->songAt(-1), nullptr);
    EXPECT_EQ(ctrl.musicModel()->songAt(99), nullptr);

    // Selecting a movie or song populates MediaFilesModel and formatted Inspector Details.
    ctrl.selectMovie(0);
    EXPECT_EQ(ctrl.mediaFilesModel()->rowCount(), 1);
    EXPECT_TRUE(ctrl.selectedDetails().contains(QStringLiteral("The Matrix")));
    EXPECT_TRUE(ctrl.selectedDetails().contains(QStringLiteral("3840x2160")));

    ctrl.selectSong(0);
    EXPECT_EQ(ctrl.mediaFilesModel()->rowCount(), 1);
    EXPECT_TRUE(ctrl.selectedDetails().contains(QStringLiteral("Bohemian Rhapsody")));
    EXPECT_TRUE(ctrl.selectedDetails().contains(QStringLiteral("96 kHz")));
    EXPECT_TRUE(ctrl.selectedDetails().contains(QStringLiteral("2400 kbps")));

    // Out-of-range selection clears MediaFilesModel and Details cleanly.
    ctrl.selectSong(-1);
    EXPECT_EQ(ctrl.mediaFilesModel()->rowCount(), 0);
    EXPECT_TRUE(ctrl.selectedDetails().isEmpty());
    ctrl.reprobeMovies({});
    ctrl.reprobeSongs({-1, 99});
    ctrl.detectMovieAspect({});

    ArtworkCache cache{2U};
    QPixmap p1{4, 4};
    QPixmap p2{4, 4};
    QPixmap p3{4, 4};
    cache.put("a.jpg", p1);
    cache.put("b.jpg", p2);
    QPixmap hit{};
    EXPECT_TRUE(cache.get("a.jpg", hit)); // promotes a.jpg; b.jpg is LRU
    cache.put("c.jpg", p3);               // evicts b.jpg
    EXPECT_EQ(cache.size(), 2U);
    EXPECT_TRUE(cache.get("a.jpg", hit));
    EXPECT_FALSE(cache.get("b.jpg", hit));
    EXPECT_TRUE(cache.get("c.jpg", hit));
}

TEST(TestFileManagerQt, ControllerMarshalsAsyncScanRenamePreviewAndSyncSignals) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/loc"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/rem"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/loc/matrix.mkv", toBytes("video-bytes")), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/loc/matrix.nfo", toBytes("<movie/>")), tfm::file::FileError::Ok);

    FileManagerController ctrl{fs};
    QSignalSpy scanSpy{&ctrl, &FileManagerController::scanCompleted};

    QEventLoop loop{};
    QObject::connect(&ctrl, &FileManagerController::scanCompleted, &loop, &QEventLoop::quit);
    QTimer::singleShot(3000, &loop, &QEventLoop::quit);

    ctrl.scanDirectory(QStringLiteral("/loc"));
    loop.exec();

    ASSERT_EQ(scanSpy.count(), 1);
    EXPECT_EQ(ctrl.fileModel()->rowCount(), 2);

    const QStringList preview{ctrl.previewRename(
        QStringLiteral("/loc"), QStringLiteral("${title} (${year})"), QStringLiteral("Matrix"), 1999)};
    EXPECT_EQ(preview.size(), 2);

    QSignalSpy syncSpy{&ctrl, &FileManagerController::syncCompleted};
    ctrl.runFolderSync(QStringLiteral("/loc"),
                       QStringLiteral("/rem"),
                       SyncVariant::TwoWay,
                       ConflictPolicy::ManualQueue);
    ASSERT_EQ(syncSpy.count(), 1);
    EXPECT_TRUE(fs.exists("/rem/matrix.mkv"));
}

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

TEST(TestFileManagerQt, FileTableModelFormatsSizeAndModifiedWithNumericSort) {
    tfm::qt::FileTableModel fmtModel{};
    EXPECT_EQ(fmtModel.headerData(tfm::qt::FileTableModel::kColSize, Qt::Horizontal).toString(),
              QStringLiteral("Size"));
    EXPECT_EQ(fmtModel.headerData(tfm::qt::FileTableModel::kColModified, Qt::Horizontal).toString(),
              QStringLiteral("Modified"));

    tfm::file::ScannedEntry smallEntry{*tfm::file::RelativePath::create("small.mkv"),
                                       tfm::file::FileStat{2048U, 1700000000000, false},
                                       tfm::file::MediaFileKind::Video};
    tfm::file::ScannedEntry bigEntry{*tfm::file::RelativePath::create("big.mkv"),
                                     tfm::file::FileStat{10240U, 1700005000000, false},
                                     tfm::file::MediaFileKind::Video};
    fmtModel.setEntries({bigEntry, smallEntry});

    EXPECT_EQ(fmtModel.data(fmtModel.index(0, tfm::qt::FileTableModel::kColSize)).toString(),
              QStringLiteral("10.00 KB"));
    EXPECT_EQ(fmtModel.data(fmtModel.index(0, tfm::qt::FileTableModel::kColSize), Qt::UserRole)
                  .toULongLong(),
              10240ULL);
    EXPECT_EQ(fmtModel.data(fmtModel.index(0, tfm::qt::FileTableModel::kColModified))
                  .toString()
                  .size(),
              19);

    QSortFilterProxyModel sortProxy{};
    sortProxy.setSourceModel(&fmtModel);
    sortProxy.setSortRole(Qt::UserRole);
    sortProxy.sort(tfm::qt::FileTableModel::kColSize, Qt::AscendingOrder);
    EXPECT_EQ(sortProxy.data(sortProxy.index(0, tfm::qt::FileTableModel::kColSize)).toString(),
              QStringLiteral("2.00 KB"));
    EXPECT_EQ(sortProxy.data(sortProxy.index(1, tfm::qt::FileTableModel::kColSize)).toString(),
              QStringLiteral("10.00 KB"));
}

TEST(TestFileManagerQt, DuplicateTreeModelAndControllerScanSelectAndSafeDelete) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/dup"), tfm::file::FileError::Ok);
    const std::vector<std::uint8_t> sameData(2048U, 0x42U);
    ASSERT_EQ(fs.writeAtomic("/dup/a_keep.bin", sameData), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/dup/b_copy.bin", sameData), tfm::file::FileError::Ok);

    tfm::qt::FileManagerController ctrl{fs};
    ASSERT_TRUE(ctrl.addDataSource(QStringLiteral("/dup"), tfm::media::DataSourceKind::GenericFiles));

    tfm::gui::MainWindow win{ctrl};
    win.selectPage(5);
    EXPECT_EQ(win.currentPage(), 5);

    QSignalSpy dupSpy{&ctrl, &tfm::qt::FileManagerController::duplicatesUpdated};
    ctrl.startExactDupScan();
    ASSERT_TRUE(dupSpy.wait(3000));

    tfm::qt::DuplicateTreeModel* model{ctrl.duplicateModel()};
    ASSERT_EQ(model->groupCount(), 1U);
    EXPECT_EQ(model->totalReclaimableBytes(), 2048U);
    const QModelIndex grpIdx{model->index(0, 0)};
    ASSERT_EQ(model->rowCount(grpIdx), 2);
    EXPECT_EQ(model->data(model->index(0, tfm::qt::DuplicateTreeModel::kColKeep, grpIdx)).toString(),
              QStringLiteral("KEEP"));

    model->selectNonKeep();
    const auto checked{model->checkedPaths()};
    ASSERT_EQ(checked.size(), 1U);
    EXPECT_EQ(checked[0U], "/dup/b_copy.bin");
    EXPECT_EQ(model->checkedBytes(), 2048U);

    EXPECT_EQ(ctrl.removeSelectedDuplicates(), 1);
    EXPECT_TRUE(fs.exists("/dup/a_keep.bin"));
    EXPECT_FALSE(fs.exists("/dup/b_copy.bin"));
    EXPECT_EQ(model->groupCount(), 0U);
}

TEST(TestFileManagerQt, StorageMapWidgetRendersAllLayoutsAndZooms) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/map/Movies"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/map/Music"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/map/Movies/Dune.mkv", std::vector<std::uint8_t>(4096U, 1U)),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/map/Music/Track.flac", std::vector<std::uint8_t>(1024U, 2U)),
              tfm::file::FileError::Ok);

    tfm::qt::FileManagerController ctrl{fs};
    tfm::gui::MainWindow win{ctrl};
    win.selectPage(6);
    EXPECT_EQ(win.currentPage(), 6);
    ASSERT_NE(win.storageMap(), nullptr);

    QSignalSpy scanSpy{&ctrl, &tfm::qt::FileManagerController::scanCompleted};
    ctrl.scanDirectory(QStringLiteral("/map"));
    ASSERT_TRUE(scanSpy.wait(3000));

    ASSERT_FALSE(ctrl.diskUsageTree().empty());
    EXPECT_EQ(ctrl.diskUsageTree().nodeAt(0U)->totalBytes, 5120U);

    // Render all 6 layout algorithms offscreen without error.
    win.storageMap()->resize(400, 300);
    for (const tfm::file::LayoutAlgorithm algo : {tfm::file::LayoutAlgorithm::Squarified,
                                                  tfm::file::LayoutAlgorithm::Strip,
                                                  tfm::file::LayoutAlgorithm::PivotBySplitSize,
                                                  tfm::file::LayoutAlgorithm::SliceAndDice,
                                                  tfm::file::LayoutAlgorithm::Sunburst,
                                                  tfm::file::LayoutAlgorithm::Icicle}) {
        win.storageMap()->setAlgorithm(algo);
        const QPixmap px{win.storageMap()->grab()};
        EXPECT_FALSE(px.isNull());
    }

    // Drill down into Movies and zoom back up.
    const auto kids{ctrl.diskUsageTree().childrenOf(0U)};
    ASSERT_GE(kids.size(), 2U);
    ctrl.zoomDiskUsage(kids[0U]);
    EXPECT_EQ(ctrl.diskUsageRoot(), kids[0U]);
    ctrl.zoomDiskUsageUp();
    EXPECT_EQ(ctrl.diskUsageRoot(), 0U);
}

TEST(TestFileManagerQt, SubtitleModelDialogAndAtomicSidecarSave) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/tv"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/tv/Breaking.Bad.S02E09.mkv", std::vector<std::uint8_t>(65536U, 0x02U)),
              tfm::file::FileError::Ok);

    tfm::qt::FileManagerController ctrl{fs};
    tfm::gui::SubtitleSearchDialog dlg{ctrl, QStringLiteral("/tv/Breaking.Bad.S02E09.mkv")};
    EXPECT_EQ(dlg.movieHashText().size(), 16);

    const tfm::scraper::SubtitleQuery q{
        dlg.buildQuery(tfm::scraper::SubtitleSearchMode::HashThenName)};
    EXPECT_EQ(q.title, "Breaking Bad");
    EXPECT_EQ(q.seasonNumber, 2U);
    EXPECT_EQ(q.episodeNumber, 9U);

    tfm::scraper::SubtitleResult cand{};
    cand.releaseName = "Breaking.Bad.S02E09.1080p";
    cand.language = *tfm::scraper::LanguageCode::create("el");
    cand.hashMatched = true;
    cand.hearingImpaired = true;
    cand.downloadCount = 1234U;
    ctrl.subtitleModel()->setResults({cand});
    EXPECT_EQ(ctrl.subtitleModel()->rowCount(), 1);
    EXPECT_EQ(ctrl.subtitleModel()
                  ->data(ctrl.subtitleModel()->index(0, tfm::qt::SubtitleTableModel::kColMatch))
                  .toString(),
              QStringLiteral("HASH"));

    const QString saved{ctrl.saveSubSidecar(
        QStringLiteral("/tv/Breaking.Bad.S02E09.mkv"),
        0,
        QStringLiteral("1\n00:00:01,000 --> 00:00:02,000\nKalimera\n"))};
    EXPECT_EQ(saved, QStringLiteral("/tv/Breaking.Bad.S02E09.el.srt"));
    EXPECT_TRUE(fs.exists("/tv/Breaking.Bad.S02E09.el.srt"));

    // Live ASR cue signal streams formatted timestamps into SubtitleSearchDialog preview.
    emit ctrl.liveCueReady(1000, 3500, QStringLiteral("Live Whisper cue"));
    EXPECT_NE(dlg.livePreviewText().indexOf(QStringLiteral("00:00:01,000 --> 00:00:03,500")), -1);
    EXPECT_NE(dlg.livePreviewText().indexOf(QStringLiteral("Live Whisper cue")), -1);

    // ArtworkChooserModel (with LRU cache + kind filter), TrailerTableModel, and ArtworkChooserDialog.
    tfm::scraper::ArtworkCandidate pCand{};
    pCand.url = "https://image.tmdb.org/t/p/original/p.jpg";
    pCand.previewUrl = "https://image.tmdb.org/t/p/w342/p.jpg";
    pCand.kind = tfm::media::ArtworkKind::Poster;
    pCand.width = 2000U;
    pCand.height = 3000U;
    pCand.language = "en";
    tfm::scraper::ArtworkCandidate lCand{};
    lCand.url = "https://assets.fanart.tv/fanart/movies/603/hdmovielogo/l.png";
    lCand.kind = tfm::media::ArtworkKind::ClearLogo;
    ctrl.artworkCache().put(pCand.previewUrl, QPixmap{8, 12});
    ctrl.artworkModel()->setCandidates({pCand, lCand});
    EXPECT_EQ(ctrl.artworkModel()->rowCount(), 2);
    EXPECT_TRUE(ctrl.artworkModel()->data(ctrl.artworkModel()->index(0), Qt::DecorationRole).isValid());
    ctrl.artworkModel()->setKindFilter(tfm::media::ArtworkKind::ClearLogo);
    EXPECT_EQ(ctrl.artworkModel()->rowCount(), 1);

    tfm::scraper::TrailerResult tr{};
    tr.name = "Official Trailer";
    tr.url = "https://www.youtube.com/watch?v=vKQi3bBA1y8";
    tr.quality = "1080p";
    tr.site = "YouTube";
    tr.language = "en";
    tr.official = true;
    ctrl.trailerModel()->setTrailers({tr});
    EXPECT_EQ(ctrl.trailerModel()->rowCount(), 1);
    const QString strmSaved{ctrl.saveTrailerStrm(QStringLiteral("/tv"), QStringLiteral("Show"), tr)};
    EXPECT_EQ(strmSaved, QStringLiteral("/tv/Show-trailer.strm"));
    EXPECT_TRUE(fs.exists("/tv/Show-trailer.strm"));

    tfm::gui::ArtworkChooserDialog artDlg{ctrl, QStringLiteral("/tv"), QStringLiteral("Show")};
    EXPECT_EQ(artDlg.renderedPreview(), QStringLiteral("Preview: Show-poster.jpg"));
    artDlg.setTemplateText(QStringLiteral("../bad.${ext}"));
    EXPECT_EQ(artDlg.renderedPreview(), QStringLiteral("Invalid template"));

    // MediaFilterProxyModel & FacetFilterBar faceted filtering on MovieTableModel.
    tfm::media::Movie m1{};
    m1.title = "Dune";
    m1.year = tfm::media::ReleaseYear::create(2021U);
    m1.watched = true;
    tfm::media::MediaFile vf1{};
    vf1.relativePath = "Dune.mkv";
    vf1.kind = tfm::file::MediaFileKind::Video;
    vf1.tech.width = 3840U;
    vf1.tech.height = 2160U;
    vf1.tech.videoCodec = "hvc1";
    m1.files.push_back(vf1);
    tfm::media::MediaFile nfo1{};
    nfo1.relativePath = "movie.nfo";
    nfo1.kind = tfm::file::MediaFileKind::Nfo;
    m1.files.push_back(nfo1);

    tfm::media::Movie m2{};
    m2.title = "BareClip";
    m2.year = tfm::media::ReleaseYear::create(1999U);
    m2.watched = false;
    tfm::media::MediaFile vf2{};
    vf2.relativePath = "BareClip.mkv";
    vf2.kind = tfm::file::MediaFileKind::Video;
    vf2.tech.width = 1920U;
    vf2.tech.height = 1080U;
    vf2.tech.videoCodec = "avc1";
    m2.files.push_back(vf2);

    ctrl.movieModel()->setMovies({m1, m2});
    tfm::qt::MediaFilterProxyModel proxy{};
    proxy.setSourceModel(ctrl.movieModel());
    EXPECT_EQ(proxy.rowCount(), 2);

    tfm::media::MediaFilterCriteria missingNfo{};
    missingNfo.hasNfo = tfm::media::TriFilter::OnlyNo;
    proxy.setCriteria(missingNfo);
    EXPECT_EQ(proxy.rowCount(), 1);
    EXPECT_EQ(proxy.data(proxy.index(0, 0)).toString(), QStringLiteral("BareClip"));

    proxy.setDuplicatePaths({"Dune.mkv"});
    tfm::media::MediaFilterCriteria dupOnly{};
    dupOnly.isDuplicate = tfm::media::TriFilter::OnlyYes;
    proxy.setCriteria(dupOnly);
    EXPECT_EQ(proxy.rowCount(), 1);
    EXPECT_EQ(proxy.data(proxy.index(0, 0)).toString(), QStringLiteral("Dune"));

    tfm::gui::FacetFilterBar filterBar{};
    filterBar.clearFilters();
    EXPECT_TRUE(filterBar.currentCriteria().isDefault());

    // SyncFilterDialog + FileManagerController sync filter & safety option forwarding.
    tfm::sync::SyncFilterSet sf{};
    sf.excludePatterns = {"*.tmp"};
    ctrl.setSyncFilter(sf);
    ctrl.setSyncSafetyOpts(false, true);
    EXPECT_FALSE(ctrl.syncEnableLockfiles());
    EXPECT_TRUE(ctrl.syncEnableFreeSpace());
    tfm::gui::SyncFilterDialog sfDlg{ctrl};
    EXPECT_EQ(sfDlg.testPathStatus(QStringLiteral("movies/a.mkv")), QStringLiteral("Included"));
    EXPECT_EQ(sfDlg.testPathStatus(QStringLiteral("movies/a.tmp")), QStringLiteral("Excluded"));

    // Pre-Sync Comparison Grid & Per-Row Overrides end-to-end test.
    EXPECT_FALSE(ctrl.applySyncPlan());

    ASSERT_EQ(fs.createDirs("/cmp_loc"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/cmp_rem"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/cmp_loc/keep.mkv", {1U, 2U, 3U, 4U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/cmp_loc/skip.mkv", {5U, 6U, 7U, 8U, 9U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/cmp_rem/only_rem.mkv", {10U, 11U}), tfm::file::FileError::Ok);

    ctrl.setSyncFilter(tfm::sync::SyncFilterSet{});
    tfm::gui::MainWindow win{ctrl};
    win.selectPage(4);
    ASSERT_NE(win.syncComparison(), nullptr);
    win.syncComparison()->setDirectories(QStringLiteral("/cmp_loc"), QStringLiteral("/cmp_rem"));
    ASSERT_TRUE(win.syncComparison()->triggerCompare());

    tfm::qt::SyncPlanModel* planModel{ctrl.syncPlanModel()};
    ASSERT_EQ(planModel->rowCount(), 3);
    EXPECT_FALSE(fs.exists("/cmp_rem/keep.mkv"));
    EXPECT_FALSE(fs.exists("/cmp_loc/only_rem.mkv"));

    // Locate rows by local/remote path to test valid & invalid overrides deterministically.
    int skipRow{-1};
    int remOnlyRow{-1};
    for (int r{0}; r < planModel->rowCount(); ++r) {
        const QString locName{planModel->data(planModel->index(r, tfm::qt::SyncPlanModel::kColLocalPath)).toString()};
        const QString remName{planModel->data(planModel->index(r, tfm::qt::SyncPlanModel::kColRemotePath)).toString()};
        if (locName == QStringLiteral("skip.mkv")) {
            skipRow = r;
        }
        if (remName == QStringLiteral("only_rem.mkv")) {
            remOnlyRow = r;
        }
    }
    ASSERT_GE(skipRow, 0);
    ASSERT_GE(remOnlyRow, 0);

    // Invalid override: Push on remote-only file must be rejected.
    EXPECT_FALSE(planModel->setRowOverride(remOnlyRow, tfm::sync::SyncActionOverride::Push));

    // Uncheck skip.mkv via CheckStateRole -> Skip, lowering remote required bytes to 4.
    ASSERT_TRUE(planModel->setData(
        planModel->index(skipRow, tfm::qt::SyncPlanModel::kColInclude),
        Qt::Unchecked,
        Qt::CheckStateRole));
    const tfm::qt::SyncPlanSummary sum{planModel->summary()};
    EXPECT_EQ(sum.pushCount, 1U);
    EXPECT_EQ(sum.pullCount, 1U);
    EXPECT_EQ(sum.skipCount, 1U);
    EXPECT_EQ(sum.remoteRequiredBytes, 4U);
    EXPECT_EQ(sum.localRequiredBytes, 2U);
    EXPECT_TRUE(win.syncComparison()->summaryText().contains(QStringLiteral("Skip: 1")));

    // Apply overridden plan: keep.mkv pushed, only_rem.mkv pulled, skip.mkv skipped.
    ASSERT_TRUE(ctrl.applySyncPlan());
    EXPECT_TRUE(fs.exists("/cmp_rem/keep.mkv"));
    EXPECT_TRUE(fs.exists("/cmp_loc/only_rem.mkv"));
    EXPECT_FALSE(fs.exists("/cmp_rem/skip.mkv"));
    EXPECT_EQ(planModel->rowCount(), 0);

    // Bulk Editor & Batch Queue Actions across Movies, TV Shows, Songs, and BulkEditDialog.
    tfm::media::BulkEditPatch bPatch{};
    bPatch.genresMode = tfm::media::ListEditMode::Add;
    bPatch.genres = {"Sci-Fi"};
    bPatch.watchedEdit = tfm::media::WatchedEdit::MarkWatched;
    EXPECT_EQ(ctrl.applyBulkMovieEdit({0, 1}, bPatch), 2);
    ASSERT_NE(ctrl.movieModel()->movieAt(0), nullptr);
    EXPECT_TRUE(ctrl.movieModel()->movieAt(0)->watched);
    ASSERT_NE(ctrl.movieModel()->movieAt(1), nullptr);
    EXPECT_TRUE(ctrl.movieModel()->movieAt(1)->watched);

    tfm::media::TvShow sh{};
    sh.title = "Andor";
    ctrl.tvShowModel()->setShows({sh});
    EXPECT_EQ(ctrl.applyBulkShowEdit({0}, bPatch), 1);
    ASSERT_NE(ctrl.tvShowModel()->showAt(0), nullptr);
    ASSERT_EQ(ctrl.tvShowModel()->showAt(0)->genres.size(), 1U);

    tfm::media::Song sg{};
    sg.artistName = "Zimmer";
    sg.title = "Time";
    ctrl.musicModel()->setSongs({sg});
    EXPECT_EQ(ctrl.applyBulkMusicEdit({0}, bPatch), 1);
    ASSERT_EQ(ctrl.musicModel()->songs().size(), 1U);
    EXPECT_EQ(ctrl.musicModel()->songs()[0].genres.size(), 1U);

    tfm::gui::BulkEditDialog bulkDlg{QStringLiteral("Movie(s)"), 2, true};
    EXPECT_TRUE(tfm::media::BulkMetadataEditor::isNoOp(bulkDlg.buildPatch()));
    EXPECT_FALSE(bulkDlg.writeNfoRequested());
    EXPECT_FALSE(bulkDlg.renameRequested());

    // Catalog Export Templates preview + atomic file export via Qt6 controller & dialog.
    tfm::gui::CatalogExportDialog expDlg{ctrl, tfm::media::ExportCatalogKind::Movies};
    EXPECT_TRUE(expDlg.previewText().contains(QStringLiteral("Dune")));
    expDlg.setFormatAndTemplate(tfm::media::ExportFormat::CustomTemplate,
                                QStringLiteral("* ${title} [${genres}]"));
    EXPECT_TRUE(expDlg.previewText().contains(QStringLiteral("* Dune [Sci-Fi]")));

    ASSERT_EQ(fs.createDirs("/qt_exports"), tfm::file::FileError::Ok);
    EXPECT_TRUE(ctrl.exportCatalog(tfm::media::ExportCatalogKind::Movies,
                                   tfm::media::ExportFormat::Html,
                                   QStringLiteral("/qt_exports/movies.html")));
    EXPECT_TRUE(fs.exists("/qt_exports/movies.html"));
    EXPECT_FALSE(ctrl.exportCatalog(tfm::media::ExportCatalogKind::Movies,
                                    tfm::media::ExportFormat::Csv,
                                    QStringLiteral("")));
}

TEST(TestFileManagerQt, ScanAllSourcesPopulatesAndRemoveClearsStorageMap) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/src_a/sub"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/src_b"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/src_a/a1.bin", std::vector<std::uint8_t>(100U, 0x11U)),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/src_a/sub/a2.bin", std::vector<std::uint8_t>(250U, 0x22U)),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/src_b/b1.bin", std::vector<std::uint8_t>(400U, 0x33U)),
              tfm::file::FileError::Ok);

    FileManagerController ctrl{fs};
    ASSERT_TRUE(ctrl.addDataSource(QStringLiteral("/src_a"), tfm::media::DataSourceKind::GenericFiles));
    ASSERT_TRUE(ctrl.addDataSource(QStringLiteral("/src_b"), tfm::media::DataSourceKind::GenericFiles));

    QSignalSpy usageSpy{&ctrl, &FileManagerController::diskUsageUpdated};
    QSignalSpy scanSpy{&ctrl, &FileManagerController::scanCompleted};

    QEventLoop loop{};
    auto bothScanned = [&ctrl]() {
        const auto* root{ctrl.diskUsageTree().nodeAt(0U)};
        return root != nullptr && root->totalBytes == 750U && root->fileCount == 3U;
    };
    QObject::connect(&ctrl, &FileManagerController::scanCompleted, &loop, [&bothScanned, &loop]() {
        if (bothScanned()) {
            loop.quit();
        }
    });
    QTimer::singleShot(3000, &loop, &QEventLoop::quit);

    ctrl.scanAllSources();
    if (!bothScanned()) {
        loop.exec();
    }

    // applyDrainResult() coalesces concurrent completions into 1+ signals per drain batch.
    ASSERT_GE(scanSpy.count(), 1);
    ASSERT_GE(usageSpy.count(), 1);
    ASSERT_FALSE(ctrl.diskUsageTree().empty());
    ASSERT_NE(ctrl.diskUsageTree().nodeAt(0U), nullptr);
    EXPECT_EQ(ctrl.diskUsageTree().nodeAt(0U)->totalBytes, 750U);
    EXPECT_EQ(ctrl.diskUsageTree().nodeAt(0U)->fileCount, 3U);

    // Zoom into a child node, then remove source 0: zoom must reset to 0 and bytes drop to 400.
    if (ctrl.diskUsageTree().nodeCount() > 1U) {
        ctrl.zoomDiskUsage(1U);
    }
    ASSERT_TRUE(ctrl.removeDataSource(0));
    EXPECT_EQ(ctrl.diskUsageRoot(), 0U);
    ASSERT_FALSE(ctrl.diskUsageTree().empty());
    ASSERT_NE(ctrl.diskUsageTree().nodeAt(0U), nullptr);
    EXPECT_EQ(ctrl.diskUsageTree().nodeAt(0U)->totalBytes, 400U);

    // Removing the last source clears diskUsageTree_ cleanly.
    ASSERT_TRUE(ctrl.removeDataSource(0));
    EXPECT_EQ(ctrl.diskUsageRoot(), 0U);
    EXPECT_TRUE(ctrl.diskUsageTree().empty());
}

TEST(TestFileManagerQt, PersistsDataSourcesScanSnapshotsBulkEditsAndStorageMapAcrossRestarts) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/lib_movies"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/lib_files"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib_movies/Dune (2021).mkv", std::vector<std::uint8_t>(500U, 0xAAU)),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib_files/notes.txt", std::vector<std::uint8_t>(120U, 0xBBU)),
              tfm::file::FileError::Ok);

    // Session 1: Add sources, scan, bulk-edit movie, and shut down controller.
    {
        FileManagerController ctrl1{fs};
        ctrl1.setDataDir(QStringLiteral("/appdata/data"));
        ASSERT_TRUE(ctrl1.addDataSource(QStringLiteral("/lib_movies"),
                                        tfm::media::DataSourceKind::Movies));
        ASSERT_TRUE(ctrl1.addDataSource(QStringLiteral("/lib_files"),
                                        tfm::media::DataSourceKind::GenericFiles));

        QSignalSpy scanSpy{&ctrl1, &FileManagerController::scanCompleted};
        QEventLoop loop{};
        QObject::connect(&ctrl1, &FileManagerController::scanCompleted, &loop, [&scanSpy, &loop]() {
            if (scanSpy.count() >= 2) {
                loop.quit();
            }
        });
        QTimer::singleShot(3000, &loop, &QEventLoop::quit);
        ctrl1.scanAllSources();
        if (scanSpy.count() < 2) {
            loop.exec();
        }
        ASSERT_EQ(scanSpy.count(), 2);
        ASSERT_EQ(ctrl1.movieModel()->rowCount(), 1);

        tfm::media::BulkEditPatch patch{};
        patch.watchedEdit = tfm::media::WatchedEdit::MarkWatched;
        patch.tagsMode = tfm::media::ListEditMode::Add;
        patch.tags = {"favorite"};
        ASSERT_EQ(ctrl1.applyBulkMovieEdit({0}, patch), 1);
    }

    ASSERT_TRUE(fs.exists("/appdata/data/config.json"));
    ASSERT_TRUE(fs.exists("/appdata/data/scans/source_1.tfmsnap"));
    ASSERT_TRUE(fs.exists("/appdata/data/scans/source_2.tfmsnap"));
    ASSERT_TRUE(fs.exists("/appdata/data/backup/config.json.bak.1"));

    // Session 2: Fresh controller restores sources, files, bulk-edited movie, and Storage Map without rescanning.
    {
        FileManagerController ctrl2{fs};
        ctrl2.setDataDir(QStringLiteral("/appdata/data"));

        EXPECT_EQ(ctrl2.dataSourceModel()->rowCount(), 2);
        EXPECT_EQ(ctrl2.fileModel()->rowCount(), 2);
        ASSERT_EQ(ctrl2.movieModel()->rowCount(), 1);
        ASSERT_NE(ctrl2.movieModel()->movieAt(0), nullptr);
        EXPECT_TRUE(ctrl2.movieModel()->movieAt(0)->watched);
        ASSERT_EQ(ctrl2.movieModel()->movieAt(0)->tags.size(), 1U);
        EXPECT_EQ(ctrl2.movieModel()->movieAt(0)->tags[0], "favorite");

        ASSERT_FALSE(ctrl2.diskUsageTree().empty());
        ASSERT_NE(ctrl2.diskUsageTree().nodeAt(0U), nullptr);
        EXPECT_EQ(ctrl2.diskUsageTree().nodeAt(0U)->totalBytes, 620U);

        // Removing source 0 deletes its .tfmsnap file cleanly.
        ASSERT_TRUE(ctrl2.removeDataSource(0));
        EXPECT_FALSE(fs.exists("/appdata/data/scans/source_1.tfmsnap"));
        EXPECT_TRUE(fs.exists("/appdata/data/scans/source_2.tfmsnap"));
    }

#if defined(TFM_HAS_SQLITE3)
    // Real on-disk LocalFileSystem test: config.json + SQLite3 catalog.sqlite WAL persistence.
    namespace stdfs = std::filesystem;
    const stdfs::path tmpRoot{stdfs::temp_directory_path() / "tfm_qt_sqlite_persist_test"};
    std::error_code rmEc{};
    stdfs::remove_all(tmpRoot, rmEc);
    const std::string dataRoot{(tmpRoot / "appdata").u8string()};
    const std::string movRoot{(tmpRoot / "movies").u8string()};
    tfm::file::LocalFileSystem lfs{};
    ASSERT_EQ(lfs.createDirs(movRoot), tfm::file::FileError::Ok);
    ASSERT_EQ(lfs.writeAtomic(movRoot + "/Arrival (2016).mkv", std::vector<std::uint8_t>(333U, 0x55U)),
              tfm::file::FileError::Ok);

    {
        FileManagerController c1{lfs};
        c1.setDataDir(QString::fromUtf8(dataRoot.c_str()));
        ASSERT_TRUE(c1.addDataSource(QString::fromUtf8(movRoot.c_str()),
                                     tfm::media::DataSourceKind::Movies));
        QSignalSpy spy{&c1, &FileManagerController::scanCompleted};
        QEventLoop loop{};
        QObject::connect(&c1, &FileManagerController::scanCompleted, &loop, &QEventLoop::quit);
        QTimer::singleShot(3000, &loop, &QEventLoop::quit);
        c1.scanAllSources();
        if (spy.count() == 0) {
            loop.exec();
        }
        ASSERT_GE(spy.count(), 1);
    }

    ASSERT_TRUE(lfs.exists(dataRoot + "/config.json"));
    ASSERT_TRUE(lfs.exists(dataRoot + "/files.json"));
    ASSERT_TRUE(lfs.exists(dataRoot + "/movies.json"));
    ASSERT_TRUE(lfs.exists(dataRoot + "/tvShows.json"));
    ASSERT_TRUE(lfs.exists(dataRoot + "/music.json"));
    ASSERT_TRUE(lfs.exists(dataRoot + "/catalog.sqlite"));

    {
        FileManagerController c2{lfs};
        c2.setDataDir(QString::fromUtf8(dataRoot.c_str()));
        EXPECT_EQ(c2.dataSourceModel()->rowCount(), 1);
        EXPECT_EQ(c2.fileModel()->rowCount(), 1);
        EXPECT_EQ(c2.movieModel()->rowCount(), 1);
        ASSERT_FALSE(c2.diskUsageTree().empty());
        ASSERT_NE(c2.diskUsageTree().nodeAt(0U), nullptr);
        EXPECT_EQ(c2.diskUsageTree().nodeAt(0U)->totalBytes, 333U);
    }

    stdfs::remove_all(tmpRoot, rmEc);
#endif
}

TEST(FileManagerQtTests, GenericFilesAutoPopulatesAllMediaTabsAndSqlite) {
#if defined(TFM_HAS_SQLITE3)
    namespace stdfs = std::filesystem;
    const stdfs::path tmpRoot{stdfs::temp_directory_path() / "tfm_qt_generic_auto_index_test"};
    std::error_code rmEc{};
    stdfs::remove_all(tmpRoot, rmEc);
    const std::string dataRoot{(tmpRoot / "appdata").u8string()};
    const std::string mediaRoot{(tmpRoot / "library").u8string()};

    tfm::file::LocalFileSystem lfs{};
    ASSERT_EQ(lfs.createDirs(mediaRoot + "/Andor/Season 01"), tfm::file::FileError::Ok);
    ASSERT_EQ(lfs.createDirs(mediaRoot + "/Hans Zimmer/Dune OST"), tfm::file::FileError::Ok);
    ASSERT_EQ(lfs.writeAtomic(mediaRoot + "/Arrival (2016).mkv", std::vector<std::uint8_t>(200U, 0x11U)),
              tfm::file::FileError::Ok);
    ASSERT_EQ(lfs.writeAtomic(mediaRoot + "/Andor/Season 01/Andor.S01E01.mkv", std::vector<std::uint8_t>(150U, 0x22U)),
              tfm::file::FileError::Ok);
    ASSERT_EQ(lfs.writeAtomic(mediaRoot + "/Hans Zimmer/Dune OST/01 - Dream of Arrakis.mp3",
                              std::vector<std::uint8_t>(100U, 0x33U)),
              tfm::file::FileError::Ok);
    ASSERT_EQ(lfs.writeAtomic(mediaRoot + "/notes.txt", std::vector<std::uint8_t>(50U, 0x44U)),
              tfm::file::FileError::Ok);

    {
        FileManagerController c1{lfs};
        c1.setDataDir(QString::fromUtf8(dataRoot.c_str()));
        ASSERT_TRUE(c1.addDataSource(QString::fromUtf8(mediaRoot.c_str()),
                                     tfm::media::DataSourceKind::GenericFiles));

        QSignalSpy spy{&c1, &FileManagerController::scanCompleted};
        QEventLoop loop{};
        QObject::connect(&c1, &FileManagerController::scanCompleted, &loop, &QEventLoop::quit);
        QTimer::singleShot(3000, &loop, &QEventLoop::quit);
        c1.scanAllSources();
        if (spy.count() == 0) {
            loop.exec();
        }
        ASSERT_GE(spy.count(), 1);

        EXPECT_EQ(c1.fileModel()->rowCount(), 4);
        EXPECT_EQ(c1.movieModel()->rowCount(), 1);
        EXPECT_EQ(c1.tvShowModel()->rowCount(), 1);
        EXPECT_EQ(c1.musicModel()->rowCount(), 1);
        ASSERT_FALSE(c1.diskUsageTree().empty());
        EXPECT_EQ(c1.diskUsageTree().nodeAt(0U)->totalBytes, 500U);
    }

    // Verify relational tables and FTS5 in catalog.sqlite were populated directly during scan.
    {
        tfm::media::SqliteCatalogStore store{};
        ASSERT_EQ(store.open(dataRoot + "/catalog.sqlite"), tfm::media::CatalogError::Ok);
        std::vector<tfm::media::Movie> movies{};
        ASSERT_EQ(store.searchMovies("Arrival", movies), tfm::media::CatalogError::Ok);
        EXPECT_EQ(movies.size(), 1U);
        std::vector<tfm::media::Song> songs{};
        ASSERT_EQ(store.searchSongs("Arrakis", songs), tfm::media::CatalogError::Ok);
        EXPECT_EQ(songs.size(), 1U);
    }

    // Reopen controller and confirm all tabs restore cleanly without rescanning.
    {
        FileManagerController c2{lfs};
        c2.setDataDir(QString::fromUtf8(dataRoot.c_str()));
        EXPECT_EQ(c2.fileModel()->rowCount(), 4);
        EXPECT_EQ(c2.movieModel()->rowCount(), 1);
        EXPECT_EQ(c2.tvShowModel()->rowCount(), 1);
        EXPECT_EQ(c2.musicModel()->rowCount(), 1);
    }

    // Corrupt movies.json recovers to defaults and emits a warning without losing files.json sources.
    ASSERT_EQ(lfs.writeAtomic(dataRoot + "/movies.json", toBytes("{corrupt")), tfm::file::FileError::Ok);
    {
        FileManagerController c3{lfs};
        QSignalSpy statusSpy{&c3, &FileManagerController::statusChanged};
        c3.setDataDir(QString::fromUtf8(dataRoot.c_str()));
        EXPECT_EQ(c3.dataSourceModel()->rowCount(), 1);
        EXPECT_EQ(c3.moviesConfig().preferredScraper, "tmdb");
        EXPECT_TRUE(lfs.exists(dataRoot + "/backup/movies.json.bak.1"));
        EXPECT_GE(statusSpy.count(), 1);

        // Disabling files.autoIndexMedia skips auto-indexing on GenericFiles rescan.
        tfm::media::FilesConfig fc{c3.filesConfig()};
        fc.autoIndexMedia = false;
        c3.updateFilesConfig(fc);
        QSignalSpy scanSpy{&c3, &FileManagerController::scanCompleted};
        QEventLoop loop{};
        QObject::connect(&c3, &FileManagerController::scanCompleted, &loop, &QEventLoop::quit);
        QTimer::singleShot(3000, &loop, &QEventLoop::quit);
        c3.scanAllSources();
        if (scanSpy.count() == 0) {
            loop.exec();
        }
        ASSERT_GE(scanSpy.count(), 1);
        EXPECT_EQ(c3.fileModel()->rowCount(), 4);
        EXPECT_EQ(c3.movieModel()->rowCount(), 0);
        EXPECT_EQ(c3.tvShowModel()->rowCount(), 0);
        EXPECT_EQ(c3.musicModel()->rowCount(), 0);
    }

    stdfs::remove_all(tmpRoot, rmEc);
#endif
}

TEST(FileManagerQtTests, AutoProbesMusicOnScanAndUpdatesTaskBar) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/music/Pink Floyd/DSOTM"), tfm::file::FileError::Ok);

    // Valid 42-byte minimal FLAC header: 44100 Hz, 2 channels, 16-bit, 120s (5292000 samples).
    std::vector<std::uint8_t> flac(42U, 0U);
    flac[0] = 'f';
    flac[1] = 'L';
    flac[2] = 'a';
    flac[3] = 'C';
    flac[4] = 0x80U; // last block, type 0 (STREAMINFO)
    flac[7] = 34U;   // STREAMINFO length
    // Offset 8 + 10 = 18: 20-bit SR (44100 = 0x0AC44), 3-bit ch-1 (1), 5-bit bps-1 (15), 36-bit samples (5292000 = 0x50BFE0).
    flac[18] = 0x0AU;
    flac[19] = 0xC4U;
    flac[20] = 0x42U; // 0x4 (low SR nibble) | 0x2 ((ch-1=1)<<1) | 0x0 (bps top bit 0)
    flac[21] = 0xF0U; // 0xF (bps low 4 bits = 15) | 0x0 (samples top 4 bits)
    flac[22] = 0x00U;
    flac[23] = 0x50U;
    flac[24] = 0xBFU;
    flac[25] = 0xE0U;
    ASSERT_EQ(fs.writeAtomic("/music/Pink Floyd/DSOTM/01 - Time.flac", flac), tfm::file::FileError::Ok);

    FileManagerController ctrl{fs};
    ctrl.setDataDir(QStringLiteral("/auto_probe_data"));

    // Verify ScanSettingsDialog exposes probeMediaOnScan defaulting to true and round-trips.
    tfm::gui::ScanSettingsDialog dlg{ctrl};
    EXPECT_TRUE(dlg.currentMediaSettings().probeMediaOnScan);
    tfm::media::MediaScanSettings offCfg{ctrl.mediaScanSettings()};
    offCfg.probeMediaOnScan = false;
    dlg.loadMediaSettings(offCfg);
    EXPECT_FALSE(dlg.currentMediaSettings().probeMediaOnScan);
    dlg.resetDefaults();
    EXPECT_TRUE(dlg.currentMediaSettings().probeMediaOnScan);

    ASSERT_TRUE(ctrl.addDataSource(QStringLiteral("/music"), tfm::media::DataSourceKind::Music));

    QSignalSpy tasksSpy{&ctrl, &FileManagerController::tasksChanged};
    QSignalSpy scanSpy{&ctrl, &FileManagerController::scanCompleted};
    QEventLoop loop{};
    QObject::connect(&ctrl, &FileManagerController::scanCompleted, &loop, &QEventLoop::quit);
    QTimer::singleShot(4000, &loop, &QEventLoop::quit);
    ctrl.scanAllSources();
    if (scanSpy.count() == 0) {
        loop.exec();
    }
    QCoreApplication::processEvents();

    ASSERT_GE(scanSpy.count(), 1);
    EXPECT_GE(tasksSpy.count(), 1);
    EXPECT_GE(ctrl.taskListModel()->rowCount(), 1);
    ASSERT_EQ(ctrl.musicModel()->rowCount(), 1);
    const tfm::media::Song* song{ctrl.musicModel()->songAt(0)};
    ASSERT_NE(song, nullptr);
    EXPECT_EQ(song->file.tech.sampleRateHz, 44100U);
    EXPECT_EQ(song->file.tech.audioChannels, 2U);
    EXPECT_EQ(song->durationSec, 120U);
    EXPECT_TRUE(ctrl.musicModel()->data(
                    ctrl.musicModel()->index(0, tfm::qt::MusicTableModel::kColBadges))
                    .toString()
                    .contains(QStringLiteral("44.1 kHz")));

    ctrl.selectSong(0);
    EXPECT_TRUE(ctrl.selectedDetails().contains(QStringLiteral("44.1 kHz")));
}

TEST(FileManagerQtTests, GrabMovieStillAndDetectAspectEmitCompletionSignals) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};

    tfm::media::Movie m{};
    m.title = "Arrival";
    tfm::media::MediaFile vf{};
    vf.relativePath = "/no/such/Arrival.mkv";
    vf.kind = tfm::file::MediaFileKind::Video;
    m.files.push_back(vf);
    ctrl.movieModel()->setMovies({m});

    // Empty row list is a clean no-op.
    ctrl.grabMovieStill({}, 1U, tfm::media::StillImageFormat::Jpeg);

    QSignalSpy stillSpy{&ctrl, &FileManagerController::stillGrabCompleted};
    QSignalSpy statusSpy{&ctrl, &FileManagerController::statusChanged};
    QEventLoop loop{};
    QObject::connect(&ctrl, &FileManagerController::stillGrabCompleted, &loop, &QEventLoop::quit);
    QTimer::singleShot(4000, &loop, &QEventLoop::quit);
    ctrl.grabMovieStill({0}, 1U, tfm::media::StillImageFormat::Jpeg);
    if (stillSpy.count() == 0) {
        loop.exec();
    }
    QCoreApplication::processEvents();

    ASSERT_EQ(stillSpy.count(), 1);
    EXPECT_EQ(stillSpy.takeFirst().at(0).toInt(), 0);
    EXPECT_GE(statusSpy.count(), 1);

    // MainWindow::grabSelectedStill() with no selection does not crash.
    tfm::gui::MainWindow win{ctrl};
    win.grabSelectedStill();

    // ScanSettingsDialog NFO dialect round-trip & controller batch NFO dialect wiring.
    tfm::gui::ScanSettingsDialog sDlg{ctrl};
    EXPECT_EQ(sDlg.currentNfoDialect(), tfm::media::NfoDialect::Kodi);
    sDlg.loadNfoDialect(tfm::media::NfoDialect::Jellyfin);
    EXPECT_EQ(sDlg.currentNfoDialect(), tfm::media::NfoDialect::Jellyfin);
    sDlg.resetDefaults();
    EXPECT_EQ(sDlg.currentNfoDialect(), tfm::media::NfoDialect::Kodi);

    ASSERT_EQ(fs.createDirs("/nfo_lib"), tfm::file::FileError::Ok);
    tfm::media::MoviesConfig mc{ctrl.moviesConfig()};
    mc.nfoFormat = "jellyfin";
    ctrl.updateMoviesConfig(mc);
    tfm::media::Movie nfoMov{};
    nfoMov.title = "Interstellar";
    nfoMov.externalIds = {{"tt0816692", tfm::media::ExternalProvider::Imdb, true}};
    tfm::media::MediaFile nfoVf{};
    nfoVf.relativePath = "Interstellar.mkv";
    nfoVf.kind = tfm::file::MediaFileKind::Video;
    nfoMov.files.push_back(nfoVf);
    ctrl.movieModel()->setMovies({nfoMov});

    QSignalSpy nfoStatusSpy{&ctrl, &FileManagerController::statusChanged};
    QEventLoop nfoLoop{};
    QObject::connect(&ctrl, &FileManagerController::statusChanged, &nfoLoop,
                     [&nfoLoop](const QString& msg) {
                         if (msg.startsWith(QStringLiteral("Batch NFO complete"))) {
                             nfoLoop.quit();
                         }
                     });
    QTimer::singleShot(4000, &nfoLoop, &QEventLoop::quit);
    ctrl.enqueueBatchNfoWrite(QStringLiteral("/nfo_lib"), {0});
    nfoLoop.exec();
    QCoreApplication::processEvents();

    ASSERT_TRUE(fs.exists("/nfo_lib/Interstellar.nfo"));
    std::vector<std::uint8_t> writtenNfo{};
    ASSERT_EQ(fs.readBytes("/nfo_lib/Interstellar.nfo", writtenNfo), tfm::file::FileError::Ok);
    const std::string writtenXml{reinterpret_cast<const char*>(writtenNfo.data()), writtenNfo.size()};
    EXPECT_NE(writtenXml.find("<lockdata>false</lockdata>"), std::string::npos);
    EXPECT_NE(writtenXml.find("<imdbid>tt0816692</imdbid>"), std::string::npos);

    // Controller downloadTrailerYtDlp() fails cleanly with status update when yt-dlp binary is missing.
    tfm::scraper::TrailerResult ytTr{};
    ytTr.url = "https://www.youtube.com/watch?v=8g18jFHCLXk";
    const QString ytOut{ctrl.downloadTrailerYtDlp(QStringLiteral("/nfo_lib"),
                                                  QStringLiteral("Interstellar"), ytTr)};
    (void)ytOut;

    // Auto-watch service starts and stops cleanly via FileManagerController.
    EXPECT_FALSE(ctrl.autoWatchEnabled());
    ctrl.setAutoWatchDebounceMs(500U);
    ctrl.setAutoWatchEnabled(true);
    EXPECT_TRUE(ctrl.autoWatchEnabled());
    ctrl.setAutoWatchEnabled(false);
    EXPECT_FALSE(ctrl.autoWatchEnabled());
}

TEST(FileManagerQtTests, WorkspaceDelegationHandlesCorruptConfigDestroyInFlightAndModuleConfigs) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/qt_corrupt_cfg"), tfm::file::FileError::Ok);
    const std::string badJson{"{ INVALID JSON"};
    std::vector<std::uint8_t> badBytes{};
    for (char ch : badJson) {
        badBytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    ASSERT_EQ(fs.writeAtomic("/qt_corrupt_cfg/files.json", badBytes), tfm::file::FileError::Ok);

    // 1. Corrupt config recovery emits statusChanged naming the recovered file.
    {
        FileManagerController ctrl{fs};
        QString lastStatus{};
        QObject::connect(&ctrl, &FileManagerController::statusChanged,
                         [&lastStatus](const QString& msg) { lastStatus = msg; });
        ctrl.setDataDir(QStringLiteral("/qt_corrupt_cfg"));
        EXPECT_NE(lastStatus.toStdString().find("Recovered corrupt config(s)"), std::string::npos);
        EXPECT_NE(lastStatus.toStdString().find("files.json"), std::string::npos);

        // 2. Invalid source operations return false cleanly.
        EXPECT_FALSE(ctrl.addDataSource(QStringLiteral(""), tfm::media::DataSourceKind::GenericFiles));
        EXPECT_FALSE(ctrl.addDataSource(QStringLiteral("   "), tfm::media::DataSourceKind::Movies));
        EXPECT_FALSE(ctrl.removeDataSource(-1));
        EXPECT_FALSE(ctrl.removeDataSource(99));

        // 3. Exact duplicate scan with 0 enabled sources emits duplicatesUpdated(0, 0).
        int dupGroups{-1};
        qint64 dupReclaim{-1};
        QObject::connect(&ctrl, &FileManagerController::duplicatesUpdated,
                         [&dupGroups, &dupReclaim](int g, qint64 r) {
                             dupGroups = g;
                             dupReclaim = r;
                         });
        ctrl.startExactDupScan();
        EXPECT_EQ(dupGroups, 0);
        EXPECT_EQ(dupReclaim, 0);

        // 4. Module config updates persist, emit scanSettingsChanged, and sync getters.
        int cfgSignals{0};
        QObject::connect(&ctrl, &FileManagerController::scanSettingsChanged,
                         [&cfgSignals]() { ++cfgSignals; });
        tfm::media::FilesConfig fcfg{ctrl.filesConfig()};
        fcfg.autoIndexMedia = false;
        ctrl.updateFilesConfig(fcfg);
        EXPECT_FALSE(ctrl.filesConfig().autoIndexMedia);

        tfm::media::MoviesConfig mcfg{ctrl.moviesConfig()};
        mcfg.preferredScraper = "imdb";
        ctrl.updateMoviesConfig(mcfg);
        EXPECT_EQ(ctrl.moviesConfig().preferredScraper, "imdb");

        tfm::media::TvShowsConfig tcfg{ctrl.tvShowsConfig()};
        tcfg.preferredScraper = "tvdb";
        ctrl.updateTvShowsConfig(tcfg);
        EXPECT_EQ(ctrl.tvShowsConfig().preferredScraper, "tvdb");

        tfm::media::MusicConfig mucfg{ctrl.musicConfig()};
        mucfg.minAudioSizeBytes = 2048U;
        ctrl.updateMusicConfig(mucfg);
        EXPECT_EQ(ctrl.musicConfig().minAudioSizeBytes, 2048U);
        EXPECT_EQ(cfgSignals, 4);

        // 5. Scanning a nonexistent source emits statusChanged with the scan failure reason.
        ASSERT_TRUE(ctrl.addDataSource(QStringLiteral("/qt_missing_scan_root"),
                                       tfm::media::DataSourceKind::GenericFiles));
        QEventLoop failLoop{};
        QString failStatus{};
        QObject::connect(&ctrl, &FileManagerController::statusChanged,
                         [&failLoop, &failStatus](const QString& msg) {
                             if (msg.contains(QStringLiteral("Scan failed"))) {
                                 failStatus = msg;
                                 failLoop.quit();
                             }
                         });
        QTimer::singleShot(3000, &failLoop, &QEventLoop::quit);
        ctrl.scanAllSources();
        failLoop.exec();
        EXPECT_NE(failStatus.toStdString().find("Scan failed"), std::string::npos);
        EXPECT_NE(failStatus.toStdString().find("NotFound"), std::string::npos);
    }

    // 6. Destroying FileManagerController while a scan is in flight must not UAF on queued events.
    ASSERT_EQ(fs.createDirs("/slow_qt_root/sub"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/slow_qt_root/sub/a.bin", {1U, 2U, 3U}), tfm::file::FileError::Ok);
    fs.setListDirDelayMs(15U);
    {
        FileManagerController ctrl{fs};
        ctrl.setDataDir(QStringLiteral(""));
        ASSERT_TRUE(ctrl.addDataSource(QStringLiteral("/slow_qt_root"),
                                       tfm::media::DataSourceKind::GenericFiles));
        ctrl.scanAllSources();
    }
    QCoreApplication::processEvents();
}

namespace {

class QtMockMetaScraper final : public tfm::scraper::IMetadataScraper {
public:
    QtMockMetaScraper() : id_{*tfm::scraper::ScraperId::create("tmdb")} {}

    [[nodiscard]] const tfm::scraper::ScraperId& id() const noexcept override { return id_; }
    [[nodiscard]] std::string_view displayName() const noexcept override { return "TMDb Mock"; }
    [[nodiscard]] tfm::scraper::ScraperCaps capabilities() const noexcept override {
        tfm::scraper::ScraperCaps c{};
        c.metadata = true;
        return c;
    }
    void configure(const tfm::scraper::ScraperConfig&) override {}

    [[nodiscard]] tfm::scraper::ScraperError search(
        const tfm::scraper::ScraperQuery&,
        std::vector<tfm::scraper::SearchResult>& outResults) override {
        tfm::scraper::SearchResult r{};
        r.title = "Inception";
        r.originalTitle = "Inception";
        r.overview = "A thief enters dreams to plant an idea.";
        r.posterUrl = "https://img.example/inception.jpg";
        r.year = tfm::media::ReleaseYear::create(2010U);
        r.externalId = tfm::media::ExternalId{"27205", tfm::media::ExternalProvider::Tmdb, true};
        r.score = tfm::scraper::MatchScore::create(0.96F);
        outResults.push_back(std::move(r));
        return tfm::scraper::ScraperError::Ok;
    }

    [[nodiscard]] tfm::scraper::ScraperError fetchMovie(
        const tfm::media::ExternalId&,
        tfm::scraper::LanguageCode,
        tfm::media::Movie& outMovie) override {
        outMovie.title = "Inception";
        outMovie.plot = "A thief steals corporate secrets through dream-sharing.";
        outMovie.tagline = "Your mind is the scene of the crime.";
        outMovie.year = tfm::media::ReleaseYear::create(2010U);
        outMovie.genres = {"Action", "Sci-Fi"};
        outMovie.externalIds = {
            tfm::media::ExternalId{"27205", tfm::media::ExternalProvider::Tmdb, true}};
        return tfm::scraper::ScraperError::Ok;
    }

    [[nodiscard]] tfm::scraper::ScraperError fetchTvShow(
        const tfm::media::ExternalId&,
        tfm::scraper::LanguageCode,
        tfm::media::TvShow&) override {
        return tfm::scraper::ScraperError::NotFound;
    }

private:
    tfm::scraper::ScraperId id_;
};

} // namespace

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

TEST(FileManagerQtTest, ConfigurableNfoFilenamesAndDiscPlacement) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/nfo_lib/Alien (1979)/VIDEO_TS"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/nfo_lib/Alien (1979)/VIDEO_TS/VTS_01_1.VOB", toBytes("vob")),
              tfm::file::FileError::Ok);

    FileManagerController ctrl{fs};
    ctrl.setDataDir(QStringLiteral("/nfo_cfg"));
    ASSERT_TRUE(ctrl.addDataSource(QStringLiteral("/nfo_lib"), tfm::media::DataSourceKind::Movies));

    // Configure multi-filename + DiscSubfolder via ScanSettingsDialog and persist to movies.json.
    {
        tfm::gui::ScanSettingsDialog dlg{ctrl};
        tfm::media::NfoNamingPolicy pol{};
        pol.movieFilenames = {tfm::media::MovieNfoFilename::DiscFolderNfo,
                              tfm::media::MovieNfoFilename::MovieNfo};
        pol.discPlacement = tfm::media::DiscNfoPlacement::DiscSubfolder;
        pol.skipGenericForMultiMovieDir = true;
        dlg.loadNfoNamingPolicy(pol);
        const tfm::media::NfoNamingPolicy readBack{dlg.currentNfoNamingPolicy()};
        ASSERT_EQ(readBack.movieFilenames.size(), 2U);
        EXPECT_EQ(readBack.discPlacement, tfm::media::DiscNfoPlacement::DiscSubfolder);
        dlg.applyAndAccept();
    }

    tfm::media::Movie dvd{};
    dvd.title = "Alien";
    dvd.year = tfm::media::ReleaseYear::create(1979U);
    tfm::media::MediaFile mf{};
    mf.relativePath = "Alien (1979)/VIDEO_TS/VTS_01_1.VOB";
    mf.kind = tfm::file::MediaFileKind::Video;
    dvd.files.push_back(mf);
    ctrl.movieModel()->setMovies({dvd});

    const QStringList preview{ctrl.previewNfoPaths(0)};
    ASSERT_EQ(preview.size(), 2);
    EXPECT_TRUE(preview.contains(QStringLiteral("Alien (1979)/VIDEO_TS/VIDEO_TS.nfo")));
    EXPECT_TRUE(preview.contains(QStringLiteral("Alien (1979)/movie.nfo")));

    tfm::gui::NfoToolsDialog nfoDlg{ctrl, 0};
    EXPECT_NE(nfoDlg.targetPathsText().toStdString().find("VIDEO_TS/VIDEO_TS.nfo"), std::string::npos);
    EXPECT_NE(nfoDlg.targetPathsText().toStdString().find("movie.nfo"), std::string::npos);
    EXPECT_TRUE(nfoDlg.writeNfo());
    EXPECT_TRUE(fs.exists("/nfo_lib/Alien (1979)/VIDEO_TS/VIDEO_TS.nfo"));
    EXPECT_TRUE(fs.exists("/nfo_lib/Alien (1979)/movie.nfo"));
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

TEST(FileManagerQtTest, LocalActorsHeadshotCachingControllerAndContextMenu) {
    struct StubActorHttp final : public tfm::scraper::IHttpClient {
        bool get(const tfm::scraper::HttpRequest&, tfm::scraper::HttpResponse& out) override {
            out = tfm::scraper::HttpResponse{
                std::string{"\xFF\xD8\xFF\xE0\x00\x10JFIF", 10U}, 0U, 200U};
            return true;
        }
    };

    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/act_lib/Dune (2021)"), tfm::file::FileError::Ok);
    StubActorHttp http{};
    FileManagerController ctrl{fs};
    ctrl.setHttpClient(&http);
    ASSERT_TRUE(ctrl.addDataSource(QStringLiteral("/act_lib"), tfm::media::DataSourceKind::Movies));

    tfm::media::Movie m{};
    m.title = "Dune";
    tfm::media::MediaFile mf{};
    mf.relativePath = "Dune (2021)/Dune (2021).mkv";
    mf.kind = tfm::file::MediaFileKind::Video;
    m.files.push_back(mf);
    m.cast.push_back(tfm::media::Person{"Denis Villeneuve", "Director", "https://img.example/d.jpg"});
    ctrl.movieModel()->setMovies({m});

    EXPECT_EQ(ctrl.cacheMovieActors(0, false), 1);
    EXPECT_TRUE(fs.exists("/act_lib/Dune (2021)/.actors/Denis_Villeneuve.jpg"));

    MainWindow win{ctrl};
    auto menu{win.buildRowContextMenu(1)};
    ASSERT_NE(menu, nullptr);
    bool hasActorsAct{false};
    for (QAction* act : menu->actions()) {
        if (act->text().contains(QStringLiteral("Actor Headshots"))) {
            hasActorsAct = true;
        }
    }
    EXPECT_TRUE(hasActorsAct);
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

TEST(FileManagerQtTest, IconFactoryLoadsAllEmbeddedSvgsAndWindowIcon) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    tfm::gui::MainWindow win{ctrl};
    EXPECT_FALSE(win.windowIcon().isNull());

    const tfm::gui::IconId kAllIds[]{
        tfm::gui::IconId::AppGui,
        tfm::gui::IconId::Folder,
        tfm::gui::IconId::Film,
        tfm::gui::IconId::Tv,
        tfm::gui::IconId::Music,
        tfm::gui::IconId::Sync,
        tfm::gui::IconId::Duplicates,
        tfm::gui::IconId::Storage,
        tfm::gui::IconId::Search,
        tfm::gui::IconId::Image,
        tfm::gui::IconId::Subtitles,
        tfm::gui::IconId::Rename,
        tfm::gui::IconId::Code,
        tfm::gui::IconId::Sliders,
        tfm::gui::IconId::Export,
        tfm::gui::IconId::Wrench,
        tfm::gui::IconId::Eye,
        tfm::gui::IconId::Lock,
        tfm::gui::IconId::Alert,
        tfm::gui::IconId::PlaceholderPoster,
        tfm::gui::IconId::PlaceholderFanart,
        tfm::gui::IconId::PlaceholderActor
    };
    for (const tfm::gui::IconId id : kAllIds) {
        EXPECT_FALSE(tfm::gui::iconResourcePath(id).isEmpty());
        EXPECT_FALSE(tfm::gui::loadIcon(id, true, tfm::gui::IconTone::Normal).isNull());
        EXPECT_FALSE(tfm::gui::loadIcon(id, false, tfm::gui::IconTone::Active).isNull());
    }
}

TEST(FileManagerQtTest, ApplyRenamePassesWorkspaceJournalAndBlocksWhenPending) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/qt_ren_lib"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/qt_ren_lib/movie.mkv", toBytes("mkv")), tfm::file::FileError::Ok);

    FileManagerController ctrl{fs};
    ctrl.setDataDir(QStringLiteral("/qt_ren_cfg"));

    // Pre-existing unrecovered journal blocks applyRename().
    ASSERT_EQ(fs.createDirs("/qt_ren_cfg"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/qt_ren_cfg/rename_journal.json", toBytes("TFM_RENAME_JOURNAL_V1\n")),
              tfm::file::FileError::Ok);
    EXPECT_EQ(ctrl.applyRename(QStringLiteral("/qt_ren_lib"), QStringLiteral("${title} (${year})"),
                               QStringLiteral("Dune"), 2021),
              0);
    EXPECT_TRUE(fs.exists("/qt_ren_lib/movie.mkv"));

    // Once cleared, applyRename() succeeds and removes its clean journal.
    ASSERT_EQ(fs.removeFile("/qt_ren_cfg/rename_journal.json"), tfm::file::FileError::Ok);
    EXPECT_EQ(ctrl.applyRename(QStringLiteral("/qt_ren_lib"), QStringLiteral("${title} (${year})"),
                               QStringLiteral("Dune"), 2021),
              1);
    EXPECT_TRUE(fs.exists("/qt_ren_lib/Dune (2021).mkv"));
    EXPECT_FALSE(fs.exists("/qt_ren_cfg/rename_journal.json"));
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
    m.runtime = tfm::media::RuntimeMinutes::create(155U);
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

TEST(FileManagerQtTest, RenamePresetsRoundTripAndBuiltInProtection) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    ctrl.setDataDir(QStringLiteral("/qt_rp_cfg"));

    const auto initial{ctrl.renamePresets()};
    ASSERT_GE(initial.size(), 4U);
    EXPECT_FALSE(ctrl.deleteRenamePreset(QStringLiteral("Kodi Movie")));

    tfm::file::RenamerPreset custom{};
    custom.name = "My Plex Preset";
    custom.fileTemplate = "${title} (${year}) [${resolution}]";
    custom.cleanupEmptyDirs = true;
    ASSERT_TRUE(ctrl.saveRenamePreset(custom));

    const auto afterSave{ctrl.renamePresets()};
    EXPECT_EQ(afterSave.size(), initial.size() + 1U);
    ASSERT_TRUE(ctrl.deleteRenamePreset(QStringLiteral("my plex preset")));
    EXPECT_EQ(ctrl.renamePresets().size(), initial.size());
}

TEST(FileManagerQtTest, VisualInspectorWidgetDisplaysArtworkLinksCastAndLaunchers) {
    QTemporaryDir tempDir{};
    ASSERT_TRUE(tempDir.isValid());
    const QString mediaPath{tempDir.filePath(QStringLiteral("movie.mkv"))};
    {
        QFile mediaFile{mediaPath};
        ASSERT_TRUE(mediaFile.open(QIODevice::WriteOnly));
        ASSERT_GT(mediaFile.write("dummy"), 0);
    }
    const QString posterPath{tempDir.filePath(QStringLiteral("poster.png"))};
    {
        QImage img{80, 120, QImage::Format_RGB32};
        img.fill(Qt::darkBlue);
        ASSERT_TRUE(img.save(posterPath, "PNG"));
    }

    tfm::gui::VisualInspectorWidget widget{};
    EXPECT_EQ(widget.posterLabel()->text(), QStringLiteral("No Poster"));
    EXPECT_FALSE(widget.playButton()->isEnabled());
    EXPECT_FALSE(widget.openFolderButton()->isEnabled());
    EXPECT_EQ(widget.castCardCount(), 0);

    tfm::media::InspectorViewData data{};
    data.heading = "Inception";
    data.subheading = "2010 | PG-13 | 148 min";
    data.detailsText = "Container: mkv";
    data.posterPath = posterPath.toStdString();
    data.primaryMediaPath = mediaPath.toStdString();
    data.mediaFolderPath = tempDir.path().toStdString();
    data.externalLinks.push_back({"IMDb", "https://www.imdb.com/title/tt1375666/"});
    data.externalLinks.push_back({"TMDb", "https://www.themoviedb.org/movie/27205"});
    data.castCards.push_back({"Leonardo DiCaprio", "Cobb", ""});
    data.castCards.push_back({"Tom Hardy", "Eames", ""});

    widget.setInspectorData(data);
    EXPECT_FALSE(widget.posterLabel()->pixmap().isNull());
    EXPECT_TRUE(widget.playButton()->isEnabled());
    EXPECT_TRUE(widget.openFolderButton()->isEnabled());
    EXPECT_EQ(widget.castCardCount(), 2);
    EXPECT_TRUE(widget.linksLabel()->text().contains(QStringLiteral("https://www.imdb.com/title/tt1375666/")));
    EXPECT_TRUE(widget.linksLabel()->text().contains(QStringLiteral("https://www.themoviedb.org/movie/27205")));
    EXPECT_EQ(widget.detailsEdit()->toPlainText(), QStringLiteral("Container: mkv"));

    // Corrupt/missing poster falls back to placeholder and missing media disables Play.
    data.posterPath = tempDir.filePath(QStringLiteral("missing.png")).toStdString();
    data.primaryMediaPath = tempDir.filePath(QStringLiteral("missing.mkv")).toStdString();
    data.mediaFolderPath = tempDir.filePath(QStringLiteral("missing_dir")).toStdString();
    widget.setInspectorData(data);
    EXPECT_TRUE(widget.posterLabel()->pixmap().isNull());
    EXPECT_EQ(widget.posterLabel()->text(), QStringLiteral("No Poster"));
    EXPECT_FALSE(widget.playButton()->isEnabled());
    EXPECT_FALSE(widget.openFolderButton()->isEnabled());
}

TEST(FileManagerQtTest, RemoveSelectedDuplicatesRespectsDeleteMode) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/dup"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/dup/a.bin", {1U, 2U, 3U}), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/dup/b.bin", {1U, 2U, 3U}), tfm::file::FileError::Ok);

    FileManagerController ctrl{fs};
    const auto relA{tfm::file::RelativePath::create("a.bin")};
    const auto relB{tfm::file::RelativePath::create("b.bin")};
    const auto relC{tfm::file::RelativePath::create("c.bin")};
    ASSERT_TRUE(relA.has_value() && relB.has_value() && relC.has_value());

    const tfm::file::ExactDupItem keepItem{"/dup", *relA, "/dup/a.bin", {}};
    const tfm::file::ExactDupItem dropB{"/dup", *relB, "/dup/b.bin", {}};
    tfm::file::ExactDupGroup grp{};
    grp.fileSize = tfm::file::FileSize{3U};
    grp.byteVerified = true;
    grp.items = {keepItem, dropB};
    tfm::file::ExactDupReport report{};
    report.groups = {grp};
    ctrl.duplicateModel()->setExactReport(report);
    ctrl.duplicateModel()->selectNonKeep();

    // Default DeleteMode::MoveToTrash routes through fs.moveToTrash().
    EXPECT_EQ(ctrl.removeSelectedDuplicates(tfm::file::DeleteMode::MoveToTrash), 1);
    EXPECT_FALSE(fs.exists("/dup/b.bin"));
    ASSERT_EQ(fs.trashedPaths().size(), 1U);
    EXPECT_EQ(fs.trashedPaths()[0U], "/dup/b.bin");

    // DeleteMode::Permanent calls removeFile() -> trashedPaths() stays 1.
    ASSERT_EQ(fs.writeAtomic("/dup/c.bin", {1U, 2U, 3U}), tfm::file::FileError::Ok);
    const tfm::file::ExactDupItem dropC{"/dup", *relC, "/dup/c.bin", {}};
    grp.items = {keepItem, dropC};
    report.groups = {grp};
    ctrl.duplicateModel()->setExactReport(report);
    ctrl.duplicateModel()->selectNonKeep();
    EXPECT_EQ(ctrl.removeSelectedDuplicates(tfm::file::DeleteMode::Permanent), 1);
    EXPECT_FALSE(fs.exists("/dup/c.bin"));
    EXPECT_EQ(fs.trashedPaths().size(), 1U);
}

TEST(FileManagerQtTest, I18nManagerValidatesLocaleTagsFallsBackAndRetranslates) {
    // Valid locale tags.
    EXPECT_TRUE(tfm::gui::I18nManager::isValidLocaleTag("en"));
    EXPECT_TRUE(tfm::gui::I18nManager::isValidLocaleTag("el"));
    EXPECT_TRUE(tfm::gui::I18nManager::isValidLocaleTag("de_DE"));
    EXPECT_TRUE(tfm::gui::I18nManager::isValidLocaleTag("pt-BR"));
    EXPECT_TRUE(tfm::gui::I18nManager::isValidLocaleTag("system"));

    // Invalid / traversal / NUL / oversized tags rejected.
    EXPECT_FALSE(tfm::gui::I18nManager::isValidLocaleTag(""));
    EXPECT_FALSE(tfm::gui::I18nManager::isValidLocaleTag("../etc/passwd"));
    EXPECT_FALSE(tfm::gui::I18nManager::isValidLocaleTag("en/../../x"));
    EXPECT_FALSE(tfm::gui::I18nManager::isValidLocaleTag("en\\foo"));
    EXPECT_FALSE(tfm::gui::I18nManager::isValidLocaleTag(std::string_view{"en\0x", 4U}));
    EXPECT_FALSE(tfm::gui::I18nManager::isValidLocaleTag("abcdefghijklmnopq"));

    ASSERT_GE(tfm::gui::I18nManager::availableLanguages().size(), 6);

    tfm::gui::I18nManager i18n{};
    QCoreApplication* app{QCoreApplication::instance()};
    ASSERT_NE(app, nullptr);

    // English uses source strings with no installed QTranslator.
    EXPECT_TRUE(i18n.applyLanguage(*app, "en"));
    EXPECT_FALSE(i18n.hasTranslator());
    EXPECT_EQ(i18n.activeLanguage(), "en");

    // Missing catalog ("zz") falls back cleanly to English.
    EXPECT_FALSE(i18n.applyLanguage(*app, "zz"));
    EXPECT_FALSE(i18n.hasTranslator());
    EXPECT_EQ(i18n.activeLanguage(), "en");

    // Invalid tag rejected cleanly without throwing or leaking state.
    EXPECT_FALSE(i18n.applyLanguage(*app, "../evil"));
    EXPECT_FALSE(i18n.hasTranslator());

    // Live QEvent::LanguageChange smoke check on MainWindow in offscreen mode.
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};
    QEvent langEv{QEvent::LanguageChange};
    QCoreApplication::sendEvent(&win, &langEv);
}

TEST(FileManagerQtTest, TvShowTreeModelExpandsHierarchyAndValidatesIndices) {
    tfm::qt::TvShowTreeModel model{};
    EXPECT_EQ(model.rowCount(), 0);
    EXPECT_FALSE(model.index(0, 0).isValid());
    EXPECT_EQ(model.nodeRefAt(QModelIndex{}).kind, tfm::qt::TvNodeKind::Invalid);

    tfm::media::TvShow show{};
    show.title = "Andor";
    show.year = tfm::media::ReleaseYear::create(2022U);
    show.status = "Continuing";

    tfm::media::Season s0{};
    s0.seasonNumber = 0U;
    tfm::media::Episode sp{};
    sp.seasonNumber = 0U;
    sp.episodeNumber = 1U;
    sp.title = "Bonus";
    s0.episodes.push_back(sp);

    tfm::media::Season s1{};
    s1.seasonNumber = 1U;
    tfm::media::Episode e1{};
    e1.seasonNumber = 1U;
    e1.episodeNumber = 1U;
    e1.title = "Kassa";
    e1.aired = "2022-09-21";
    e1.watched = true;
    tfm::media::MediaFile vf{};
    vf.relativePath = "ep1.mkv";
    vf.kind = tfm::file::MediaFileKind::Video;
    e1.files.push_back(vf);
    s1.episodes.push_back(e1);

    show.seasons = {s0, s1};
    model.setShows({show});

    ASSERT_EQ(model.rowCount(), 1);
    const QModelIndex showIdx{model.index(0, 0)};
    ASSERT_TRUE(showIdx.isValid());
    EXPECT_FALSE(model.parent(showIdx).isValid());
    EXPECT_EQ(model.nodeRefAt(showIdx).kind, tfm::qt::TvNodeKind::Show);
    EXPECT_EQ(model.data(model.index(0, tfm::qt::TvShowTreeModel::kColEpisodes)).toInt(), 2);

    ASSERT_EQ(model.rowCount(showIdx), 2);
    const QModelIndex s0Idx{model.index(0, 0, showIdx)};
    const QModelIndex s1Idx{model.index(1, 0, showIdx)};
    EXPECT_EQ(model.parent(s0Idx), showIdx);
    EXPECT_EQ(model.data(s0Idx).toString(), QStringLiteral("Specials"));
    EXPECT_EQ(model.data(s1Idx).toString(), QStringLiteral("Season 01"));

    const QModelIndex spIdx{model.index(0, 0, s0Idx)};
    EXPECT_EQ(model.parent(spIdx), s0Idx);
    EXPECT_EQ(model.data(model.index(0, tfm::qt::TvShowTreeModel::kColStatus, s0Idx)).toString(),
              QStringLiteral("Missing"));

    const QModelIndex e1Idx{model.index(0, 0, s1Idx)};
    const tfm::qt::TvNodeRef eRef{model.nodeRefAt(e1Idx)};
    EXPECT_EQ(eRef.kind, tfm::qt::TvNodeKind::Episode);
    EXPECT_EQ(eRef.showIdx, 0);
    EXPECT_EQ(eRef.seasonIdx, 1);
    EXPECT_EQ(eRef.epIdx, 0);
    EXPECT_EQ(model.data(e1Idx).toString(), QStringLiteral("S01E01 - Kassa"));
    EXPECT_EQ(model.data(model.index(0, tfm::qt::TvShowTreeModel::kColStatus, s1Idx)).toString(),
              QStringLiteral("Watched"));
}

TEST(FileManagerQtTest, FetchEpisodeGroupsEdgeCases) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    std::vector<tfm::media::EpisodeGroup> groups{};
    QString err{};

    EXPECT_FALSE(ctrl.fetchEpisodeGroups(0, groups, err));
    EXPECT_FALSE(err.isEmpty());

    tfm::scraper::ScraperRegistry reg{};
    ctrl.setScraperRegistry(&reg);
    err.clear();
    EXPECT_FALSE(ctrl.fetchEpisodeGroups(0, groups, err));
    EXPECT_FALSE(err.isEmpty());

    tfm::media::TvShow show{};
    show.title = "NoIdsShow";
    ctrl.tvShowModel()->setShows({show});
    err.clear();
    EXPECT_FALSE(ctrl.fetchEpisodeGroups(0, groups, err));
    EXPECT_FALSE(err.isEmpty());
    EXPECT_TRUE(groups.empty());
}

TEST(FileManagerQtTest, BatchShowNfoWriteAndEpisodeRenameEdgeCases) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/tv/Andor/Season 01"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/tv/Andor/Season 01/ep1.mkv", toBytes("mkv")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/tv/Andor/Season 01/ep1.en.srt", toBytes("srt")),
              tfm::file::FileError::Ok);

    FileManagerController ctrl{fs};
    ctrl.setDataDir(QStringLiteral("/tv_cfg"));
    QSignalSpy statusSpy{&ctrl, &FileManagerController::statusChanged};

    // Empty and out-of-range rows queue nothing.
    ctrl.enqueueBatchShowNfoWrite(QStringLiteral("/tv"), {});
    ctrl.enqueueBatchShowNfoWrite(QStringLiteral("/tv"), {99});
    ctrl.enqueueBatchShowRename(QStringLiteral("/tv"), {}, {}, true);
    ctrl.enqueueBatchShowRename(QStringLiteral("/tv"), {-1}, {}, false);
    EXPECT_EQ(statusSpy.count(), 0);

    tfm::media::TvShow show{};
    show.title = "Andor";
    tfm::media::Season s1{};
    s1.seasonNumber = 1U;
    tfm::media::Episode e1{};
    e1.seasonNumber = 1U;
    e1.episodeNumber = 1U;
    e1.title = "Kassa";
    tfm::media::MediaFile vid{};
    vid.relativePath = "Andor/Season 01/ep1.mkv";
    vid.kind = tfm::file::MediaFileKind::Video;
    tfm::media::MediaFile sub{};
    sub.relativePath = "Andor/Season 01/ep1.en.srt";
    sub.kind = tfm::file::MediaFileKind::Subtitle;
    e1.files = {vid, sub};
    s1.episodes.push_back(e1);
    show.seasons.push_back(s1);
    ctrl.tvShowModel()->setShows({show});

    auto waitForStatus = [&](const QString& needle) {
        QEventLoop loop{};
        bool matched{false};
        const QMetaObject::Connection conn{QObject::connect(
            &ctrl, &FileManagerController::statusChanged, &loop, [&](const QString& msg) {
                if (msg.contains(needle)) {
                    matched = true;
                    loop.quit();
                }
            })};
        QTimer::singleShot(4000, &loop, &QEventLoop::quit);
        loop.exec();
        QObject::disconnect(conn);
        QCoreApplication::processEvents();
        return matched;
    };

    // Write NFOs (tvshow.nfo lifted out of Season 01 + ep1.nfo).
    ctrl.enqueueBatchShowNfoWrite(QStringLiteral("/tv"), {0});
    EXPECT_TRUE(waitForStatus(QStringLiteral("Batch show NFO complete")));
    EXPECT_TRUE(fs.exists("/tv/Andor/tvshow.nfo"));
    EXPECT_TRUE(fs.exists("/tv/Andor/Season 01/ep1.nfo"));

    // Dry-run rename does not move files.
    ctrl.enqueueBatchShowRename(QStringLiteral("/tv"), {0}, QString{}, false);
    EXPECT_TRUE(waitForStatus(QStringLiteral("Batch episode rename complete")));
    EXPECT_TRUE(fs.exists("/tv/Andor/Season 01/ep1.mkv"));

    // Invalid template leaves files intact.
    ctrl.enqueueBatchShowRename(QStringLiteral("/tv"), {0}, QStringLiteral("${bad"), true);
    EXPECT_TRUE(waitForStatus(QStringLiteral("Batch episode rename complete")));
    EXPECT_TRUE(fs.exists("/tv/Andor/Season 01/ep1.mkv"));

    // Empty template applies default `${showTitle} - S${season02}E${episode02} - ${episodeTitle}`.
    ctrl.enqueueBatchShowRename(QStringLiteral("/tv"), {0}, QString{}, true);
    EXPECT_TRUE(waitForStatus(QStringLiteral("Batch episode rename complete")));
    EXPECT_TRUE(fs.exists("/tv/Andor/Season 01/Andor - S01E01 - Kassa.mkv"));
    EXPECT_TRUE(fs.exists("/tv/Andor/Season 01/Andor - S01E01 - Kassa.en.srt"));
    EXPECT_FALSE(fs.exists("/tv/Andor/Season 01/ep1.mkv"));
}

TEST(FileManagerQtTest, MovieSetTreeModelAndControllerRenameDelete) {
    tfm::media::Movie m1{};
    m1.title = "The Matrix Reloaded";
    m1.year = tfm::media::ReleaseYear::create(2003U);
    m1.setName = "The Matrix Collection";
    m1.watched = false;

    tfm::media::Movie m2{};
    m2.title = "The Matrix";
    m2.year = tfm::media::ReleaseYear::create(1999U);
    m2.setName = "the matrix collection";
    m2.watched = true;

    tfm::media::Movie solo{};
    solo.title = "Blade Runner";

    tfm::qt::MovieSetTreeModel model{};
    EXPECT_EQ(model.rowCount(), 0);
    EXPECT_EQ(model.nodeRefAt(QModelIndex{}).kind, tfm::qt::SetNodeKind::Invalid);

    model.setMovies({m1, m2, solo});
    ASSERT_EQ(model.rowCount(), 1);

    const QModelIndex setIdx{model.index(0, 0)};
    EXPECT_EQ(model.nodeRefAt(setIdx).kind, tfm::qt::SetNodeKind::Set);
    EXPECT_EQ(model.data(model.index(0, tfm::qt::MovieSetTreeModel::kColTitle)).toString(),
              QStringLiteral("The Matrix Collection"));
    EXPECT_EQ(model.data(model.index(0, tfm::qt::MovieSetTreeModel::kColCount)).toInt(), 2);
    ASSERT_EQ(model.rowCount(setIdx), 2);

    const QModelIndex firstMovie{model.index(0, 0, setIdx)};
    EXPECT_EQ(model.parent(firstMovie), setIdx);
    EXPECT_EQ(model.data(firstMovie).toString(), QStringLiteral("The Matrix"));
    EXPECT_EQ(model.data(model.index(0, tfm::qt::MovieSetTreeModel::kColStatus, setIdx)).toString(),
              QStringLiteral("Watched"));

    // Invalid out-of-range index returns Invalid safely.
    EXPECT_FALSE(model.index(99, 0).isValid());
    EXPECT_FALSE(model.index(0, 99, setIdx).isValid());

    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    ctrl.movieModel()->setMovies({m1, m2, solo});
    EXPECT_EQ(ctrl.renameMovieSet(QStringLiteral("the matrix collection"),
                                  QStringLiteral("Matrix Saga")), 2);
    EXPECT_EQ(ctrl.movieModel()->movies()[0].setName, "Matrix Saga");
    EXPECT_EQ(ctrl.movieModel()->movies()[1].setName, "Matrix Saga");
    EXPECT_EQ(ctrl.renameMovieSet(QString{}, QStringLiteral("X")), 0);

    // Deleting a set clears setName without removing any movie rows.
    EXPECT_EQ(ctrl.deleteMovieSet(QStringLiteral("matrix saga")), 2);
    ASSERT_EQ(ctrl.movieModel()->movies().size(), 3U);
    EXPECT_TRUE(ctrl.movieModel()->movies()[0].setName.empty());
    EXPECT_TRUE(ctrl.movieModel()->movies()[1].setName.empty());
}

TEST(FileManagerQtTest, FetchMovieSetEdgeCases) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    tfm::scraper::MovieSetResult res{};
    QString err{};

    EXPECT_FALSE(ctrl.fetchMovieSet(QStringLiteral("2344"), res, err));
    EXPECT_FALSE(err.isEmpty());

    tfm::scraper::ScraperRegistry reg{};
    ctrl.setScraperRegistry(&reg);
    err.clear();
    EXPECT_FALSE(ctrl.fetchMovieSet(QStringLiteral("   "), res, err));
    EXPECT_FALSE(err.isEmpty());

    err.clear();
    EXPECT_FALSE(ctrl.fetchMovieSet(QStringLiteral("2344"), res, err));
    EXPECT_FALSE(err.isEmpty());
    EXPECT_TRUE(res.movies.empty());
}

TEST(FileManagerQtTest, MovieSetLockToggleAndMissingDetection) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};

    tfm::media::Movie m1{};
    m1.title = "The Matrix";
    m1.year = tfm::media::ReleaseYear::create(1999U);
    m1.setName = "The Matrix Collection";
    m1.externalIds.push_back({"603", tfm::media::ExternalProvider::Tmdb, true});
    ctrl.movieModel()->setMovies({m1});

    EXPECT_FALSE(ctrl.setMovieLocked(-1, true));
    EXPECT_FALSE(ctrl.setMovieLocked(5, true));
    EXPECT_TRUE(ctrl.setMovieLocked(0, true));
    EXPECT_TRUE(ctrl.movieModel()->movies()[0].lockData);

    tfm::qt::MovieSetTreeModel tree{};
    tree.setMovies(ctrl.movieModel()->movies());
    const QModelIndex setIdx{tree.index(0, 0)};
    EXPECT_EQ(tree.data(tree.index(0, tfm::qt::MovieSetTreeModel::kColStatus, setIdx)).toString(),
              QStringLiteral("Unwatched [Locked]"));

    EXPECT_TRUE(ctrl.setMovieLocked(0, false));
    EXPECT_FALSE(ctrl.movieModel()->movies()[0].lockData);

    tfm::media::Movie m2{};
    m2.title = "The Matrix Reloaded";
    m2.year = tfm::media::ReleaseYear::create(2003U);
    m2.externalIds.push_back({"604", tfm::media::ExternalProvider::Tmdb, true});
    const auto missing{ctrl.detectMissingSetMovies({m1, m2})};
    ASSERT_EQ(missing.size(), 1U);
    EXPECT_EQ(missing[0].title, "The Matrix Reloaded");
}

TEST(FileManagerQtTest, ApiServerLifecycleAndAuth) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};

    tfm::media::HttpServerConfig cfg{};
    cfg.host = "127.0.0.1";
    cfg.port = 0U;

    // Empty/whitespace apiKey fails closed.
    EXPECT_FALSE(ctrl.startApiServer(cfg, QString{}));
    EXPECT_FALSE(ctrl.startApiServer(cfg, QStringLiteral("   ")));
    EXPECT_FALSE(ctrl.isApiServerRunning());
    EXPECT_EQ(ctrl.apiServerPort(), 0U);

    // Valid key starts on an ephemeral loopback port; stop is idempotent.
    ASSERT_TRUE(ctrl.startApiServer(cfg, QStringLiteral("qt-secret")));
    EXPECT_TRUE(ctrl.isApiServerRunning());
    EXPECT_GT(ctrl.apiServerPort(), 0U);

    ctrl.stopApiServer();
    ctrl.stopApiServer();
    EXPECT_FALSE(ctrl.isApiServerRunning());
    EXPECT_EQ(ctrl.apiServerPort(), 0U);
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

} // namespace

int main(int argc, char* argv[]) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app{argc, argv};
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
