/// @file TestAppConfigAndSqliteScan.cpp
/// @brief Edge-case tests for AppConfig (`config.json`) and SqliteCatalogStore v4 scan persistence.
#include <cstdint>
#include <cstdio>

#include <filesystem>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "AppConfig.h"
#include "CatalogSnapshotCodec.h"
#include "DataSourceRegistry.h"
#include "FileClassifier.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "ICatalogStore.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MockFileSystem.h"
#include "SqliteCatalogStore.h"

namespace {

using tfm::file::FileError;
using tfm::file::FileSize;
using tfm::file::FileStat;
using tfm::file::MediaFileKind;
using tfm::file::RelativePath;
using tfm::file::ScannedEntry;
using tfm::media::AppConfig;
using tfm::media::CatalogError;
using tfm::media::DataSource;
using tfm::media::DataSourceKind;
using tfm::media::Episode;
using tfm::media::ManagedDataSource;
using tfm::media::MediaFile;
using tfm::media::MediaId;
using tfm::media::Movie;
using tfm::media::Season;
using tfm::media::Song;
using tfm::media::SourceCatalogSnapshot;
using tfm::media::SqliteCatalogStore;
using tfm::media::TvShow;
using tfm::test::MockFileSystem;

TEST(TestAppConfigAndSqliteScan, AppConfigJsonRoundTripUnknownFieldsAndErrorGuards) {
    AppConfig cfg{};
    cfg.catalogDbPath = "data/catalog.sqlite";
    cfg.language = "el";
    cfg.uiTheme = "dark";
    cfg.ffmpegPath = "C:/bin/ffmpeg.exe";
    cfg.gstreamerPath = "C:/bin/gst-launch.exe";
    cfg.whisperPath = "C:/bin/whisper.exe";
    cfg.ytDlpPath = "C:/bin/yt-dlp.exe";
    cfg.autoWatchEnabled = true;
    cfg.autoWatchDebounceMs = 1500U;

    MockFileSystem fs{};
    ASSERT_EQ(AppConfig::save(fs, "/cfg/config.json", cfg), FileError::Ok);

    AppConfig loaded{};
    ASSERT_EQ(AppConfig::load(fs, "/cfg/config.json", loaded), FileError::Ok);
    EXPECT_EQ(loaded.version, AppConfig::kCurrentVersion);
    EXPECT_EQ(loaded.catalogDbPath, "data/catalog.sqlite");
    EXPECT_EQ(loaded.language, "el");
    EXPECT_EQ(loaded.uiTheme, "dark");
    EXPECT_EQ(loaded.ffmpegPath, "C:/bin/ffmpeg.exe");
    EXPECT_EQ(loaded.gstreamerPath, "C:/bin/gst-launch.exe");
    EXPECT_EQ(loaded.whisperPath, "C:/bin/whisper.exe");
    EXPECT_EQ(loaded.ytDlpPath, "C:/bin/yt-dlp.exe");
    EXPECT_TRUE(loaded.autoWatchEnabled);
    EXPECT_EQ(loaded.autoWatchDebounceMs, 1500U);

    // Forward-compatibility: unknown keys are safely skipped.
    AppConfig fwd{};
    EXPECT_TRUE(AppConfig::fromJson(
        "{\"version\":1,\"futureKey\":{\"nested\":[1,true,null]},\"language\":\"de\"}", fwd));
    EXPECT_EQ(fwd.version, 1U);
    EXPECT_EQ(fwd.language, "de");

    // Malformed & oversized JSON rejected cleanly.
    AppConfig bad{};
    EXPECT_FALSE(AppConfig::fromJson("{bad", bad));
    EXPECT_FALSE(AppConfig::fromJson("", bad));
    const std::string huge(AppConfig::kMaxConfigBytes + 16U, ' ');
    EXPECT_FALSE(AppConfig::fromJson(huge, bad));

    // Missing config file returns default Ok.
    AppConfig missing{};
    EXPECT_EQ(AppConfig::load(fs, "/cfg/missing.json", missing), FileError::Ok);
    EXPECT_EQ(missing.language, "en");
}

#if defined(TFM_HAS_SQLITE3)
TEST(TestAppConfigAndSqliteScan, SqlitePersistsReopensCascadesAndResistsSqlInjection) {
    const std::filesystem::path tmpDb{
        std::filesystem::temp_directory_path() / "tfm_test_scan_v4.sqlite"};
    const std::string dbPath{tmpDb.u8string()};
    (void)std::remove(dbPath.c_str());
    (void)std::remove((dbPath + "-wal").c_str());
    (void)std::remove((dbPath + "-shm").c_str());

    const std::string sqliName{"evil'; DROP TABLE scanned_files; --.mkv"};

    // Session 1: write source + scan snapshot with SQL-injection filename.
    {
        SqliteCatalogStore store{};
        ASSERT_EQ(store.open(dbPath), CatalogError::Ok);
        EXPECT_EQ(store.schemaVersion(), SqliteCatalogStore::kCurrentSchemaVersion);

        DataSource src{};
        src.id = MediaId{3U};
        src.name = "NAS Movies";
        src.rootPath = "/nas/movies";
        src.kind = DataSourceKind::Movies;
        ASSERT_EQ(store.upsertSource(src), CatalogError::Ok);

        SourceCatalogSnapshot snap{};
        snap.sourceId = MediaId{3U};
        snap.kind = DataSourceKind::Movies;
        snap.savedEpochMs = 1700000009999;

        FileStat st{};
        st.sizeBytes = 12345U;
        st.mtimeMs = 1700000001000;
        snap.files.push_back(
            ScannedEntry{RelativePath::create(sqliName).value(), st, MediaFileKind::Video});

        Movie m{};
        m.id = MediaId{10U};
        m.sourceId = MediaId{3U};
        m.title = "Dune";
        m.watched = true;
        m.tags = {"4K"};
        MediaFile mf{};
        mf.relativePath = sqliName;
        mf.size = FileSize{12345U};
        mf.kind = MediaFileKind::Video;
        m.files.push_back(mf);
        snap.movies.push_back(m);

        TvShow show{};
        show.sourceId = MediaId{3U};
        show.title = "Andor";
        Season season{};
        season.seasonNumber = 1U;
        Episode ep{};
        ep.seasonNumber = 1U;
        ep.episodeNumber = 1U;
        ep.title = "Kassa";
        ep.watched = true;
        season.episodes.push_back(ep);
        show.seasons.push_back(season);
        snap.shows.push_back(show);

        Song song{};
        song.sourceId = MediaId{3U};
        song.artistName = "Hans Zimmer";
        song.albumTitle = "Dune OST";
        song.title = "Dream of Arrakis";
        song.durationSec = 187U;
        snap.songs.push_back(song);

        ASSERT_EQ(store.replaceSourceScan(snap), CatalogError::Ok);
    }

    // Session 2: reopen SQLite DB and verify full restore, relational FTS5 tables, and cascade delete.
    {
        SqliteCatalogStore store{};
        ASSERT_EQ(store.open(dbPath), CatalogError::Ok);

        SourceCatalogSnapshot loaded{};
        ASSERT_EQ(store.loadSourceScan(MediaId{3U}, loaded), CatalogError::Ok);
        ASSERT_EQ(loaded.files.size(), 1U);
        EXPECT_EQ(loaded.files[0].path.str(), sqliName);
        EXPECT_EQ(loaded.files[0].stat.sizeBytes, 12345U);
        ASSERT_EQ(loaded.movies.size(), 1U);
        EXPECT_EQ(loaded.movies[0].title, "Dune");
        EXPECT_TRUE(loaded.movies[0].watched);
        ASSERT_EQ(loaded.shows.size(), 1U);
        ASSERT_EQ(loaded.songs.size(), 1U);

        std::vector<Movie> movieHits{};
        ASSERT_EQ(store.searchMovies("Dune", movieHits), CatalogError::Ok);
        ASSERT_EQ(movieHits.size(), 1U);
        EXPECT_EQ(movieHits[0].title, "Dune");

        std::vector<Song> songHits{};
        ASSERT_EQ(store.searchSongs("Arrakis", songHits), CatalogError::Ok);
        ASSERT_EQ(songHits.size(), 1U);
        EXPECT_EQ(songHits[0].title, "Dream of Arrakis");

        ASSERT_EQ(store.removeSourceData(MediaId{3U}), CatalogError::Ok);
        SourceCatalogSnapshot afterDel{};
        EXPECT_EQ(store.loadSourceScan(MediaId{3U}, afterDel), CatalogError::NotFound);

        movieHits.clear();
        ASSERT_EQ(store.searchMovies("Dune", movieHits), CatalogError::Ok);
        EXPECT_TRUE(movieHits.empty());
        songHits.clear();
        ASSERT_EQ(store.searchSongs("Arrakis", songHits), CatalogError::Ok);
        EXPECT_TRUE(songHits.empty());
    }

    (void)std::remove(dbPath.c_str());
    (void)std::remove((dbPath + "-wal").c_str());
    (void)std::remove((dbPath + "-shm").c_str());
}
#endif

TEST(AppConfigAndSqliteScan, ApiConfigRoundTripsAndClampsInvalidDefaults) {
    AppConfig cfg{};
    cfg.apiEnabled = true;
    cfg.apiHost = "0.0.0.0";
    cfg.apiPort = 8081U;
    cfg.apiKey = "s3cr3t";
    const std::string json{AppConfig::toJson(cfg)};

    AppConfig loaded{};
    ASSERT_TRUE(AppConfig::fromJson(json, loaded));
    EXPECT_TRUE(loaded.apiEnabled);
    EXPECT_EQ(loaded.apiHost, "0.0.0.0");
    EXPECT_EQ(loaded.apiPort, 8081U);
    EXPECT_EQ(loaded.apiKey, "s3cr3t");

    // Absent keys keep defaults; port 0 / >65535 and empty host fall back safely.
    AppConfig fb{};
    ASSERT_TRUE(AppConfig::fromJson(R"({"apiHost":"","apiPort":99999})", fb));
    EXPECT_FALSE(fb.apiEnabled);
    EXPECT_EQ(fb.apiHost, "127.0.0.1");
    EXPECT_EQ(fb.apiPort, 7878U);
    EXPECT_TRUE(fb.apiKey.empty());
}

} // namespace
