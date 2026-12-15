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
    ManagedDataSource s1{};
    s1.source.id = MediaId{1U};
    s1.source.name = "Movies \"HD\"";
    s1.source.rootPath = "D:/Media/Movies";
    s1.source.kind = DataSourceKind::Movies;
    s1.enabled = true;
    s1.lastItemCount = 42U;
    ManagedDataSource s2{};
    s2.source.id = MediaId{2U};
    s2.source.name = "Docs";
    s2.source.rootPath = "D:/Docs";
    s2.source.kind = DataSourceKind::GenericFiles;
    s2.enabled = false;
    s2.lastItemCount = 7U;
    cfg.dataSources = {s1, s2};

    MockFileSystem fs{};
    ASSERT_EQ(AppConfig::save(fs, "/cfg/config.json", cfg), FileError::Ok);

    AppConfig loaded{};
    ASSERT_EQ(AppConfig::load(fs, "/cfg/config.json", loaded), FileError::Ok);
    EXPECT_EQ(loaded.version, AppConfig::kCurrentVersion);
    EXPECT_EQ(loaded.catalogDbPath, "data/catalog.sqlite");
    ASSERT_EQ(loaded.dataSources.size(), 2U);
    EXPECT_EQ(loaded.dataSources[0].source.id.value(), 1U);
    EXPECT_EQ(loaded.dataSources[0].source.name, "Movies \"HD\"");
    EXPECT_EQ(loaded.dataSources[0].source.rootPath, "D:/Media/Movies");
    EXPECT_EQ(loaded.dataSources[0].source.kind, DataSourceKind::Movies);
    EXPECT_TRUE(loaded.dataSources[0].enabled);
    EXPECT_EQ(loaded.dataSources[0].lastItemCount, 42U);
    EXPECT_FALSE(loaded.dataSources[1].enabled);

    // Forward-compatibility: unknown keys are safely skipped.
    AppConfig fwd{};
    EXPECT_TRUE(AppConfig::fromJson(
        "{\"version\":1,\"futureKey\":{\"nested\":[1,true,null]},\"dataSources\":[]}", fwd));
    EXPECT_EQ(fwd.version, 1U);

    // Malformed & oversized JSON rejected cleanly.
    AppConfig bad{};
    EXPECT_FALSE(AppConfig::fromJson("{bad", bad));
    EXPECT_FALSE(AppConfig::fromJson("", bad));
    const std::string huge(AppConfig::kMaxConfigBytes + 16U, ' ');
    EXPECT_FALSE(AppConfig::fromJson(huge, bad));

    // Missing config file returns default Ok.
    AppConfig missing{};
    EXPECT_EQ(AppConfig::load(fs, "/cfg/missing.json", missing), FileError::Ok);
    EXPECT_TRUE(missing.dataSources.empty());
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

} // namespace
