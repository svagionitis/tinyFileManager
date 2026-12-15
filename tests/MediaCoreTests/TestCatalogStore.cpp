/// @file TestCatalogStore.cpp
/// @brief CRUD, constraint, and search tests for MemoryCatalogStore and SqliteCatalogStore.

#include <cstdint>

#include <string>
#include <vector>

#include <gtest/gtest.h>

#if defined(TFM_HAS_SQLITE3)
#include <cstdio>
#include <sqlite3.h>
#endif

#include "ICatalogStore.h"
#include "IMediaDecoder.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MemoryCatalogStore.h"
#include "PerceptualHash.h"
#include "SqliteCatalogStore.h"

namespace {

void verifyCatalogContract(tfm::media::ICatalogStore& store) {
    EXPECT_GE(store.schemaVersion(), 1U);

    tfm::media::DataSource src{};
    src.name = "Movies";
    src.rootPath = "/media/movies";
    src.kind = tfm::media::DataSourceKind::Movies;
    ASSERT_EQ(store.upsertSource(src), tfm::media::CatalogError::Ok);
    EXPECT_TRUE(src.id.isValid());

    std::vector<tfm::media::DataSource> sources{};
    ASSERT_EQ(store.listSources(sources), tfm::media::CatalogError::Ok);
    ASSERT_EQ(sources.size(), 1U);
    EXPECT_EQ(sources[0].name, "Movies");

    tfm::media::Movie m1{};
    m1.sourceId = src.id;
    m1.title = "The Matrix";
    m1.plot = "A hacker learns the truth about reality.";
    m1.year = tfm::media::ReleaseYear::create(1999U);
    ASSERT_EQ(store.upsertMovie(m1), tfm::media::CatalogError::Ok);
    EXPECT_TRUE(m1.id.isValid());

    tfm::media::Movie fetched{};
    ASSERT_EQ(store.findMovie(m1.id, fetched), tfm::media::CatalogError::Ok);
    EXPECT_EQ(fetched.title, "The Matrix");

    std::vector<tfm::media::Movie> hits{};
    ASSERT_EQ(store.searchMovies("Matrix", hits), tfm::media::CatalogError::Ok);
    ASSERT_EQ(hits.size(), 1U);

    ASSERT_EQ(store.removeMovie(m1.id), tfm::media::CatalogError::Ok);
    EXPECT_EQ(store.findMovie(m1.id, fetched), tfm::media::CatalogError::NotFound);

    // Episode must fail foreign-key constraint when show does not exist.
    tfm::media::Episode orphan{};
    orphan.showId = tfm::media::MediaId{9999U};
    orphan.seasonNumber = 1U;
    orphan.episodeNumber = 1U;
    orphan.title = "Pilot";
    EXPECT_EQ(store.upsertEpisode(orphan), tfm::media::CatalogError::ConstraintViolation);

    tfm::media::TvShow show{};
    show.sourceId = src.id;
    show.title = "Breaking Bad";
    ASSERT_EQ(store.upsertTvShow(show), tfm::media::CatalogError::Ok);

    orphan.showId = show.id;
    ASSERT_EQ(store.upsertEpisode(orphan), tfm::media::CatalogError::Ok);

    std::vector<tfm::media::Episode> eps{};
    ASSERT_EQ(store.listEpisodes(show.id, eps), tfm::media::CatalogError::Ok);
    ASSERT_EQ(eps.size(), 1U);
    EXPECT_EQ(eps[0].title, "Pilot");
}

void verifyFpCacheContract(tfm::media::ICatalogStore& store) {
    EXPECT_GE(store.schemaVersion(), 3U);

    tfm::media::CachedFingerprint rec{};
    rec.sourceId = tfm::media::MediaId{7U};
    rec.relativePath = "Movies/Matrix.mkv";
    rec.fileSize = 1024000U;
    rec.mtimeMs = 1700000123000;
    rec.fpKind = static_cast<std::uint8_t>(tfm::media::MediaFpKind::VideoPhash);
    rec.algoVersion = tfm::media::kPerceptualAlgoVersion;
    rec.durationMs = 8160000U;
    tfm::media::serializeVideoFp({0x0123456789ABCDEFULL, 0xFEDCBA9876543210ULL}, rec.payload);

    ASSERT_EQ(store.upsertFingerprint(rec), tfm::media::CatalogError::Ok);

    tfm::media::CachedFingerprint loaded{};
    ASSERT_EQ(store.findFingerprint(rec.sourceId, rec.relativePath, rec.fpKind, rec.algoVersion, loaded),
              tfm::media::CatalogError::Ok);
    EXPECT_EQ(loaded.fileSize, rec.fileSize);
    EXPECT_EQ(loaded.mtimeMs, rec.mtimeMs);
    EXPECT_EQ(loaded.durationMs, rec.durationMs);
    EXPECT_EQ(loaded.payload, rec.payload);

    // Wrong kind or algo version must not collide.
    EXPECT_EQ(store.findFingerprint(rec.sourceId,
                                    rec.relativePath,
                                    static_cast<std::uint8_t>(tfm::media::MediaFpKind::AudioSubband),
                                    rec.algoVersion,
                                    loaded),
              tfm::media::CatalogError::NotFound);
    EXPECT_EQ(store.findFingerprint(rec.sourceId, rec.relativePath, rec.fpKind, rec.algoVersion + 1U, loaded),
              tfm::media::CatalogError::NotFound);

    // Upsert on same composite key overwrites in place.
    rec.fileSize = 2048000U;
    rec.mtimeMs = 1700000999000;
    ASSERT_EQ(store.upsertFingerprint(rec), tfm::media::CatalogError::Ok);
    ASSERT_EQ(store.findFingerprint(rec.sourceId, rec.relativePath, rec.fpKind, rec.algoVersion, loaded),
              tfm::media::CatalogError::Ok);
    EXPECT_EQ(loaded.fileSize, 2048000U);
    EXPECT_EQ(loaded.mtimeMs, 1700000999000);

    // Remove deletes all entries for (sourceId, relPath).
    ASSERT_EQ(store.removeFingerprint(rec.sourceId, rec.relativePath), tfm::media::CatalogError::Ok);
    EXPECT_EQ(store.findFingerprint(rec.sourceId, rec.relativePath, rec.fpKind, rec.algoVersion, loaded),
              tfm::media::CatalogError::NotFound);
    EXPECT_EQ(store.removeFingerprint(rec.sourceId, rec.relativePath), tfm::media::CatalogError::NotFound);
}

TEST(CatalogStoreTests, MemoryCatalogStorePassesFullContract) {
    tfm::media::MemoryCatalogStore store{};
    verifyCatalogContract(store);
    verifyFpCacheContract(store);
}

#if defined(TFM_HAS_SQLITE3)
TEST(CatalogStoreTests, SqliteCatalogStorePassesFullContract) {
    tfm::media::SqliteCatalogStore store{};
    ASSERT_EQ(store.open(":memory:"), tfm::media::CatalogError::Ok);
    verifyCatalogContract(store);
    verifyFpCacheContract(store);
}

TEST(CatalogStoreTests, SqliteCatalogStoreUpgradesSchemaV2ToV3Idempotently) {
    // Seed a real v2 SQLite database file, then re-open via SqliteCatalogStore to verify v2->v3 upgrade.
    const std::string dbPath{"tfm_test_v2_to_v3_upgrade.sqlite"};
    (void)std::remove(dbPath.c_str());

    sqlite3* rawDb{nullptr};
    ASSERT_EQ(sqlite3_open(dbPath.c_str(), &rawDb), SQLITE_OK);
    const char* const v2Ddl{
        "CREATE TABLE schema_migrations (version INTEGER PRIMARY KEY);"
        "CREATE TABLE data_sources ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL, root_path TEXT NOT NULL, kind INTEGER NOT NULL);"
        "CREATE TABLE movies ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, source_id INTEGER NOT NULL, title TEXT NOT NULL,"
        "  original_title TEXT, plot TEXT, year INTEGER, runtime INTEGER, watched INTEGER NOT NULL DEFAULT 0);"
        "CREATE VIRTUAL TABLE movies_fts USING fts5(title, plot, content='movies', content_rowid='id');"
        "CREATE TABLE tv_shows ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, source_id INTEGER NOT NULL, title TEXT NOT NULL, plot TEXT, status TEXT);"
        "CREATE TABLE episodes ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, show_id INTEGER NOT NULL REFERENCES tv_shows(id) ON DELETE CASCADE,"
        "  season_num INTEGER NOT NULL, episode_num INTEGER NOT NULL, title TEXT NOT NULL, aired TEXT, plot TEXT);"
        "CREATE TABLE generic_files ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, source_id INTEGER NOT NULL, rel_path TEXT NOT NULL, notes TEXT);"
        "CREATE TABLE artists (id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL, sort_name TEXT, biography TEXT);"
        "CREATE TABLE albums (id INTEGER PRIMARY KEY AUTOINCREMENT, artist_id INTEGER, title TEXT NOT NULL, artist_name TEXT, year INTEGER, review TEXT);"
        "CREATE TABLE songs ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, source_id INTEGER NOT NULL, artist_id INTEGER, album_id INTEGER,"
        "  title TEXT NOT NULL, artist_name TEXT, album_title TEXT, track_num INTEGER, disc_num INTEGER, year INTEGER, duration_sec INTEGER);"
        "CREATE VIRTUAL TABLE songs_fts USING fts5(title, artist_name, album_title, content='songs', content_rowid='id');"
        "INSERT INTO data_sources(id, name, root_path, kind) VALUES (1, 'Movies', '/movies', 1);"
        "INSERT INTO movies(id, source_id, title, plot, year, runtime, watched) VALUES (1, 1, 'Inception', 'Dreams', 2010, 148, 0);"
        "INSERT INTO schema_migrations(version) VALUES (1), (2);"};
    ASSERT_EQ(sqlite3_exec(rawDb, v2Ddl, nullptr, nullptr, nullptr), SQLITE_OK);
    sqlite3_close(rawDb);

    {
        tfm::media::SqliteCatalogStore store{};
        ASSERT_EQ(store.open(dbPath), tfm::media::CatalogError::Ok);
        EXPECT_EQ(store.schemaVersion(), tfm::media::SqliteCatalogStore::kCurrentSchemaVersion);

        tfm::media::Movie preserved{};
        ASSERT_EQ(store.findMovie(tfm::media::MediaId{1U}, preserved), tfm::media::CatalogError::Ok);
        EXPECT_EQ(preserved.title, "Inception");

        verifyFpCacheContract(store);
    }

    (void)std::remove(dbPath.c_str());
    (void)std::remove((dbPath + "-wal").c_str());
    (void)std::remove((dbPath + "-shm").c_str());
}
#endif

} // namespace
