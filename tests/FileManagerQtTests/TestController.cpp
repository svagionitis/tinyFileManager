/// @file TestController.cpp
/// @brief FileManagerController, workspace, persistence, and API tests.
#include "TestQtHelpers.h"

#include <cstdint>

#include <string>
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
        EXPECT_EQ(c3.moviesConfig().scrape.preferredScraper, "tmdb");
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
        mcfg.scrape.preferredScraper = "imdb";
        ctrl.updateMoviesConfig(mcfg);
        EXPECT_EQ(ctrl.moviesConfig().scrape.preferredScraper, "imdb");

        tfm::media::TvShowsConfig tcfg{ctrl.tvShowsConfig()};
        tcfg.scrape.preferredScraper = "tvdb";
        ctrl.updateTvShowsConfig(tcfg);
        EXPECT_EQ(ctrl.tvShowsConfig().scrape.preferredScraper, "tvdb");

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

TEST(TestFileManagerQt, BuildMetaPolicyAndScrapeOptsMapScrapeSettings) {
    tfm::media::ScrapeSettings s{tfm::media::ScrapeSettings::defaultMovies()};
    s.preferredScraper = "tmdb";
    s.fallbackScrapers = {"tmdb", "imdb", "", "omdb"};
    s.artworkScrapers = {"fanart", "tmdb"};
    s.fieldProviders["ratings"] = {"imdb", "omdb"};
    s.fieldProviders["plot"] = {"tmdb"};
    s.language = "de";
    s.certificationCountry = "DE";
    s.releaseDateCountry = "GR";

    const tfm::scraper::MetaPolicy pol{tfm::qt::FileManagerController::buildMetaPolicy(s)};
    EXPECT_EQ(pol.coreOrder, (std::vector<std::string>{"tmdb", "imdb", "omdb"}));
    EXPECT_EQ(pol.artworkOrder, (std::vector<std::string>{"fanart", "tmdb"}));
    EXPECT_EQ(pol.ratingOrder, (std::vector<std::string>{"imdb", "omdb"}));
    ASSERT_EQ(pol.fieldOrder.count("plot"), 1U);
    EXPECT_EQ(pol.fieldOrder.at("plot"), (std::vector<std::string>{"tmdb"}));

    const tfm::scraper::ScrapeOptions opts{tfm::qt::FileManagerController::buildScrapeOpts(s)};
    EXPECT_EQ(opts.language.view(), "de");
    EXPECT_EQ(opts.certificationCountry, "DE");
    EXPECT_EQ(opts.releaseDateCountry, "GR");
}

TEST(TestFileManagerQt, RunScraperDoctorOffThreadAndRedacted) {
    struct LocalStubHttp final : tfm::scraper::IHttpClient {
        [[nodiscard]] bool get(const tfm::scraper::HttpRequest&,
                               tfm::scraper::HttpResponse& out) override {
            out = tfm::scraper::HttpResponse{};
            out.statusCode = 200U;
            out.body = R"({"results":[]})";
            return true;
        }
    };

    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    ctrl.setDataDir(QStringLiteral("/doctor_data"));

    auto waitForDoctor = [&](const QString& slug) -> std::pair<int, int> {
        int gotCount{-1};
        int gotUnhealthy{-1};
        int emissions{0};
        QEventLoop loop{};
        const QMetaObject::Connection conn{
            QObject::connect(&ctrl, &FileManagerController::scraperDoctorCompleted,
                             &loop, [&](int count, int unhealthy) {
                                 gotCount = count;
                                 gotUnhealthy = unhealthy;
                                 ++emissions;
                                 loop.quit();
                             })};
        QTimer::singleShot(4000, &loop, &QEventLoop::quit);
        ctrl.runScraperDoctor(slug);
        if (emissions == 0) {
            loop.exec();
        }
        QObject::disconnect(conn);
        QCoreApplication::processEvents();
        EXPECT_GE(emissions, 1);
        return {gotCount, gotUnhealthy};
    };

    // No registry -> (0, 0).
    EXPECT_EQ(waitForDoctor(QStringLiteral("tmdb")), (std::pair<int, int>{0, 0}));
    EXPECT_TRUE(ctrl.lastScraperDoctorResults().empty());

    LocalStubHttp http{};
    tfm::scraper::ScraperRegistry reg{};
    reg.registerBuiltins(http);
    ctrl.setScraperRegistry(&reg);

    // Unknown slug -> (0, 0).
    EXPECT_EQ(waitForDoctor(QStringLiteral("no_such_provider")), (std::pair<int, int>{0, 0}));

    // Save secret key for tmdb.
    tfm::scraper::ScraperConfig cfg{
        tfm::scraper::ScraperConfigStore::defaultsFor("tmdb", ctrl.scraperConfigSchema(QStringLiteral("tmdb")))};
    cfg.apiKey = tfm::scraper::ApiKey{"tier2-secret-key"};
    ASSERT_TRUE(ctrl.saveScraperConfig(QStringLiteral("tmdb"), cfg));

    // Without HTTP client -> NoHttpClient (1 unhealthy).
    EXPECT_EQ(waitForDoctor(QStringLiteral("tmdb")), (std::pair<int, int>{1, 1}));
    ASSERT_EQ(ctrl.lastScraperDoctorResults().size(), 1U);
    EXPECT_EQ(ctrl.lastScraperDoctorResults()[0U].status,
              tfm::scraper::ProviderHealth::NoHttpClient);

    // With HTTP client -> Ok, redacted.
    ctrl.setHttpClient(&http);
    EXPECT_EQ(waitForDoctor(QStringLiteral("tmdb")), (std::pair<int, int>{1, 0}));
    const auto res{ctrl.lastScraperDoctorResults()};
    ASSERT_EQ(res.size(), 1U);
    EXPECT_EQ(res[0U].status, tfm::scraper::ProviderHealth::Ok);
    EXPECT_TRUE(res[0U].hasApiKey);
    EXPECT_EQ(tfm::scraper::formatDiagJson(res).find("tier2-secret-key"), std::string::npos);

    // Empty slug probes all 32 registered providers.
    const auto allRes{waitForDoctor(QString{})};
    EXPECT_EQ(allRes.first, 32);
    EXPECT_EQ(static_cast<std::size_t>(ctrl.lastScraperDoctorResults().size()), 32U);
}

TEST(FileManagerQtTest, MatchPinsPersistAndStaleRefreshProtectsManualEdits) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/data"), tfm::file::FileError::Ok);
    tfm::qt::FileManagerController ctrl{fs};

    const QString pinsPath{QStringLiteral("/data/match_pins.json")};
    EXPECT_FALSE(ctrl.loadMatchPins(pinsPath)); // Not created yet, but binds path.
    ASSERT_TRUE(ctrl.pinScrapeCandidate(
        tfm::scraper::ScraperMediaKind::Movie, QStringLiteral("Dune"), 2021,
        QStringLiteral("tmdb"), QStringLiteral("438631")));
    ASSERT_TRUE(ctrl.rejectScrapeCandidate(
        tfm::scraper::ScraperMediaKind::Movie, QStringLiteral("Dune"), 2021,
        QStringLiteral("tmdb"), QStringLiteral("100")));
    EXPECT_TRUE(fs.exists("/data/match_pins.json"));

    // Reload into a fresh controller instance to verify disk persistence.
    tfm::qt::FileManagerController reloaded{fs};
    ASSERT_TRUE(reloaded.loadMatchPins(pinsPath));
    EXPECT_EQ(reloaded.matchPinStore().size(), 1U);

    // Seed a movie and verify refreshStaleMovieFields preserves manual edit and refreshes stale.
    tfm::media::Movie local{};
    local.title = "Manual Title";
    local.plot = "Old plot";
    ctrl.movieModel()->setMovies({local});

    tfm::media::FieldProvenanceMap prov{};
    tfm::media::markFieldManual(prov, "title", 1000LL);
    prov["plot"] = tfm::media::FieldOrigin{"tmdb", 1000LL, false};

    tfm::media::Movie scraped{};
    scraped.title = "Scraper Title";
    scraped.plot = "Fresh plot";

    const std::int64_t nowMs{1000LL + (40LL * 86400000LL)};
    const int updated{ctrl.refreshStaleMovieFields(0, scraped, prov, nowMs, 30LL, "imdb")};
    EXPECT_EQ(updated, 1);
    ASSERT_EQ(ctrl.movieModel()->movies().size(), 1U);
    EXPECT_EQ(ctrl.movieModel()->movies()[0U].title, "Manual Title");
    EXPECT_EQ(ctrl.movieModel()->movies()[0U].plot, "Fresh plot");
    EXPECT_EQ(prov["plot"].providerId, "imdb");
}

TEST(FileManagerQtTests, HttpLogPinsAndRetryHelpersWorkAndStayBounded) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};

    QSignalSpy logSpy{&ctrl, &FileManagerController::httpLogRecorded};
    tfm::scraper::HttpLogEvent ev{};
    ev.method = "GET";
    ev.host = "api.themoviedb.org";
    ev.statusCode = 200U;
    ev.elapsedMs = 42U;
    ev.bodyBytes = 512U;
    ctrl.recordHttpLog(ev);
    ASSERT_EQ(logSpy.count(), 1);
    ASSERT_EQ(ctrl.httpLogLines().size(), 1);
    EXPECT_EQ(ctrl.httpLogLines()[0],
              QStringLiteral("GET api.themoviedb.org -> 200 (42 ms, 512 B)"));

    for (int i{0}; i < 270; ++i) {
        ctrl.recordHttpLog(ev);
    }
    EXPECT_EQ(ctrl.httpLogLines().size(), 256);
    ctrl.clearHttpLog();
    EXPECT_TRUE(ctrl.httpLogLines().isEmpty());

    ASSERT_TRUE(ctrl.pinScrapeCandidate(
        tfm::scraper::ScraperMediaKind::Movie, QStringLiteral("Heat"), 1995,
        QStringLiteral("tmdb"), QStringLiteral("949")));
    ASSERT_TRUE(ctrl.rejectScrapeCandidate(
        tfm::scraper::ScraperMediaKind::Movie, QStringLiteral("Heat"), 1995,
        QStringLiteral("imdb"), QStringLiteral("tt0113277")));
    const auto pins{ctrl.listPinEntries()};
    ASSERT_EQ(pins.size(), 1U);
    const QString key{QString::fromStdString(pins[0].first)};
    EXPECT_TRUE(ctrl.unpinByKey(key));
    EXPECT_EQ(ctrl.listPinEntries().size(), 1U);
    EXPECT_TRUE(ctrl.clearRejectionsByKey(key));
    EXPECT_TRUE(ctrl.listPinEntries().empty());

    ASSERT_TRUE(ctrl.enqueueRetryItem(
        "movie:a", tfm::scraper::ScraperMediaKind::Movie, "tmdb",
        tfm::scraper::ScraperError::NetworkError, 1000LL, 5000LL));
    ASSERT_TRUE(ctrl.enqueueRetryItem(
        "movie:b", tfm::scraper::ScraperMediaKind::Movie, "tvdb",
        tfm::scraper::ScraperError::RateLimited, 1000LL, 1000LL));
    const auto items{ctrl.listRetryItems()};
    ASSERT_EQ(items.size(), 2U);
    EXPECT_EQ(items[0].itemKey, "movie:b");
    EXPECT_TRUE(ctrl.dropRetryItem(QStringLiteral("movie:b")));
    EXPECT_EQ(ctrl.listRetryItems().size(), 1U);
    ctrl.clearRetryQueue();
    EXPECT_TRUE(ctrl.listRetryItems().empty());
}

} // namespace
