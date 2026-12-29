/// @file SqliteCatalogStore.cpp
/// @brief SQLite3 catalog lifecycle, migrations, sources, and no-SQLite stubs.
#include "SqliteCatalogStore.h"
#include "SqliteCatalogHelpers.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

#include <string>
#include <string_view>
#include <vector>

#if defined(TFM_HAS_SQLITE3)
#include <sqlite3.h>
#endif

#include "ICatalogStore.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"

namespace tfm::media {

#if defined(TFM_HAS_SQLITE3)

SqliteCatalogStore::~SqliteCatalogStore() {
    close();
}

void SqliteCatalogStore::close() noexcept {
    if (db_ != nullptr) {
        static_cast<void>(
            sqlite3_wal_checkpoint_v2(db_, nullptr, SQLITE_CHECKPOINT_TRUNCATE, nullptr, nullptr));
        sqlite3_close(db_);
        db_ = nullptr;
    }
    schemaVersion_ = 0U;
}

CatalogError SqliteCatalogStore::backupTo(std::string_view destPath) const {
    if (destPath.empty() || (destPath.find('\0') != std::string_view::npos) || (db_ == nullptr)) {
        return CatalogError::IoError;
    }

    const std::string dstStr{destPath};
    sqlite3* dstDb{nullptr};
    if ((sqlite3_open(dstStr.c_str(), &dstDb) != SQLITE_OK) || (dstDb == nullptr)) {
        if (dstDb != nullptr) {
            sqlite3_close(dstDb);
        }
        return CatalogError::IoError;
    }

    sqlite3_backup* const bk{sqlite3_backup_init(dstDb, "main", db_, "main")};
    if (bk == nullptr) {
        sqlite3_close(dstDb);
        return CatalogError::IoError;
    }
    const int stepRc{sqlite3_backup_step(bk, -1)};
    const int finishRc{sqlite3_backup_finish(bk)};
    const int closeRc{sqlite3_close(dstDb)};
    if ((stepRc != SQLITE_DONE) || (finishRc != SQLITE_OK) || (closeRc != SQLITE_OK)) {
        return CatalogError::IoError;
    }
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::quickCheck(std::string& outDetail) const {
    outDetail.clear();
    if (db_ == nullptr) {
        outDetail = "database not open";
        return CatalogError::IoError;
    }

    sqlite3_stmt* raw{nullptr};
    if (sqlite3_prepare_v2(db_, "PRAGMA quick_check;", -1, &raw, nullptr) != SQLITE_OK) {
        outDetail = "quick_check prepare failed";
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    const int rc{sqlite3_step(stmt.get())};
    if (rc != SQLITE_ROW) {
        outDetail = "quick_check step failed";
        return CatalogError::IoError;
    }
    outDetail = colText(stmt.get(), 0);
    if (outDetail != "ok") {
        return CatalogError::IoError;
    }
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::open(std::string_view dbPath) {
    close();
    const std::string pathStr{dbPath};
    if (sqlite3_open(pathStr.c_str(), &db_) != SQLITE_OK || db_ == nullptr) {
        close();
        return CatalogError::IoError;
    }

    const char* const pragmas{"PRAGMA journal_mode=WAL; PRAGMA synchronous=FULL; PRAGMA foreign_keys=ON;"};
    if (sqlite3_exec(db_, pragmas, nullptr, nullptr, nullptr) != SQLITE_OK) {
        close();
        return CatalogError::IoError;
    }

    return applyMigrations();
}

CatalogError SqliteCatalogStore::applyMigrations() {
    const char* const ddl{
        "CREATE TABLE IF NOT EXISTS schema_migrations (version INTEGER PRIMARY KEY);"
        "CREATE TABLE IF NOT EXISTS data_sources ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL, root_path TEXT NOT NULL, kind INTEGER NOT NULL);"
        "CREATE TABLE IF NOT EXISTS movies ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, source_id INTEGER NOT NULL, title TEXT NOT NULL,"
        "  original_title TEXT, plot TEXT, year INTEGER, runtime_sec INTEGER NOT NULL DEFAULT 0, watched INTEGER NOT NULL DEFAULT 0);"
        "CREATE VIRTUAL TABLE IF NOT EXISTS movies_fts USING fts5(title, plot, content='movies', content_rowid='id');"
        "CREATE TABLE IF NOT EXISTS tv_shows ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, source_id INTEGER NOT NULL, title TEXT NOT NULL, plot TEXT, status TEXT);"
        "CREATE TABLE IF NOT EXISTS episodes ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, show_id INTEGER NOT NULL REFERENCES tv_shows(id) ON DELETE CASCADE,"
        "  season_num INTEGER NOT NULL, episode_num INTEGER NOT NULL, title TEXT NOT NULL, aired TEXT, plot TEXT);"
        "CREATE TABLE IF NOT EXISTS generic_files ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, source_id INTEGER NOT NULL, rel_path TEXT NOT NULL, notes TEXT);"
        "CREATE TABLE IF NOT EXISTS artists ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL, sort_name TEXT, biography TEXT);"
        "CREATE TABLE IF NOT EXISTS albums ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, artist_id INTEGER, title TEXT NOT NULL, artist_name TEXT, year INTEGER, review TEXT);"
        "CREATE TABLE IF NOT EXISTS songs ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, source_id INTEGER NOT NULL, artist_id INTEGER, album_id INTEGER,"
        "  title TEXT NOT NULL, artist_name TEXT, album_title TEXT, track_num INTEGER, disc_num INTEGER, year INTEGER, duration_sec INTEGER);"
        "CREATE VIRTUAL TABLE IF NOT EXISTS songs_fts USING fts5(title, artist_name, album_title, content='songs', content_rowid='id');"
        "CREATE TABLE IF NOT EXISTS file_fingerprints ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, source_id INTEGER NOT NULL, rel_path TEXT NOT NULL,"
        "  file_size INTEGER NOT NULL, mtime_ms INTEGER NOT NULL, fp_kind INTEGER NOT NULL,"
        "  algo_version INTEGER NOT NULL, duration_ms INTEGER NOT NULL DEFAULT 0, payload BLOB NOT NULL,"
        "  UNIQUE(source_id, rel_path, fp_kind, algo_version));"
        "CREATE INDEX IF NOT EXISTS idx_fp_source_path ON file_fingerprints(source_id, rel_path);"
        "CREATE TABLE IF NOT EXISTS scanned_files ("
        "  source_id INTEGER NOT NULL, rel_path TEXT NOT NULL,"
        "  size_bytes INTEGER NOT NULL DEFAULT 0, mtime_ms INTEGER NOT NULL DEFAULT 0,"
        "  is_dir INTEGER NOT NULL DEFAULT 0, device_id INTEGER NOT NULL DEFAULT 0,"
        "  file_id INTEGER NOT NULL DEFAULT 0, media_kind INTEGER NOT NULL DEFAULT 0,"
        "  PRIMARY KEY (source_id, rel_path),"
        "  FOREIGN KEY (source_id) REFERENCES data_sources(id) ON DELETE CASCADE);"
        "CREATE TABLE IF NOT EXISTS source_snapshots ("
        "  source_id INTEGER PRIMARY KEY, kind INTEGER NOT NULL DEFAULT 0,"
        "  saved_epoch_ms INTEGER NOT NULL DEFAULT 0, payload_blob BLOB NOT NULL,"
        "  FOREIGN KEY (source_id) REFERENCES data_sources(id) ON DELETE CASCADE);"
        "CREATE TABLE IF NOT EXISTS movie_sets ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  name TEXT NOT NULL UNIQUE COLLATE NOCASE,"
        "  overview TEXT NOT NULL DEFAULT '');"
        "CREATE TABLE IF NOT EXISTS field_provenance ("
        "  media_kind INTEGER NOT NULL,"
        "  entity_id INTEGER NOT NULL,"
        "  field_key TEXT NOT NULL,"
        "  provider_id TEXT NOT NULL,"
        "  updated_at_ms INTEGER NOT NULL,"
        "  is_manual_edit INTEGER NOT NULL CHECK (is_manual_edit IN (0, 1)),"
        "  PRIMARY KEY (media_kind, entity_id, field_key));"
        "CREATE INDEX IF NOT EXISTS idx_field_prov_stale "
        "  ON field_provenance (is_manual_edit, updated_at_ms);"
        "INSERT OR IGNORE INTO schema_migrations(version) VALUES (1);"
        "INSERT OR IGNORE INTO schema_migrations(version) VALUES (2);"
        "INSERT OR IGNORE INTO schema_migrations(version) VALUES (3);"
        "INSERT OR IGNORE INTO schema_migrations(version) VALUES (4);"
        "INSERT OR IGNORE INTO schema_migrations(version) VALUES (5);"
    };

    if (sqlite3_exec(db_, ddl, nullptr, nullptr, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }

    // Add nullable set_id column to existing v1-v4 movies tables safely.
    bool hasSetId{false};
    sqlite3_stmt* infoRaw{nullptr};
    if (sqlite3_prepare_v2(db_, "PRAGMA table_info(movies);", -1, &infoRaw, nullptr) == SQLITE_OK) {
        const StmtGuard infoStmt{infoRaw};
        while (sqlite3_step(infoStmt.get()) == SQLITE_ROW) {
            if (colText(infoStmt.get(), 1) == "set_id") {
                hasSetId = true;
                break;
            }
        }
    }
    if (!hasSetId) {
        if (sqlite3_exec(db_, "ALTER TABLE movies ADD COLUMN set_id INTEGER;",
                         nullptr, nullptr, nullptr) != SQLITE_OK) {
            return CatalogError::IoError;
        }
    }

    schemaVersion_ = kCurrentSchemaVersion;
    return CatalogError::Ok;
}

std::uint32_t SqliteCatalogStore::schemaVersion() const noexcept {
    return schemaVersion_;
}

CatalogError SqliteCatalogStore::upsertSource(DataSource& source) {
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    const char* const sql{
        source.id.isValid()
            ? "INSERT OR REPLACE INTO data_sources(id, name, root_path, kind) VALUES (?1, ?2, ?3, ?4);"
            : "INSERT INTO data_sources(name, root_path, kind) VALUES (?1, ?2, ?3);"};
    if (sqlite3_prepare_v2(db_, sql, -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    int idx{1};
    if (source.id.isValid()) {
        sqlite3_bind_int64(stmt.get(), idx++, static_cast<sqlite3_int64>(source.id.value()));
    }
    sqlite3_bind_text(stmt.get(), idx++, source.name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), idx++, source.rootPath.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt.get(), idx, static_cast<int>(source.kind));

    if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
        return CatalogError::IoError;
    }
    if (!source.id.isValid()) {
        source.id = MediaId{static_cast<std::uint64_t>(sqlite3_last_insert_rowid(db_))};
    }
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::listSources(std::vector<DataSource>& outSources) const {
    outSources.clear();
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    if (sqlite3_prepare_v2(db_, "SELECT id, name, root_path, kind FROM data_sources ORDER BY id;",
                           -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
        DataSource src{};
        src.id = MediaId{static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 0))};
        src.name = colText(stmt.get(), 1);
        src.rootPath = colText(stmt.get(), 2);
        src.kind = static_cast<DataSourceKind>(sqlite3_column_int(stmt.get(), 3));
        outSources.push_back(src);
    }
    return CatalogError::Ok;
}


#else

SqliteCatalogStore::~SqliteCatalogStore() = default;
void SqliteCatalogStore::close() noexcept { schemaVersion_ = 0U; }
CatalogError SqliteCatalogStore::backupTo(std::string_view) const { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::quickCheck(std::string& outDetail) const {
    outDetail = "sqlite3 disabled";
    return CatalogError::IoError;
}
CatalogError SqliteCatalogStore::open(std::string_view) { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::applyMigrations() { return CatalogError::IoError; }
std::uint32_t SqliteCatalogStore::schemaVersion() const noexcept { return 0U; }
CatalogError SqliteCatalogStore::upsertSource(DataSource&) { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::listSources(std::vector<DataSource>&) const { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::upsertMovie(Movie&) { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::findMovie(MediaId, Movie&) const { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::searchMovies(std::string_view, std::vector<Movie>&) const { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::removeMovie(MediaId) { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::upsertMovieSet(MovieSet&) { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::findMovieSet(MediaId, MovieSet&) const { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::listMovieSets(std::vector<MovieSet>&) const { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::removeMovieSet(MediaId) { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::upsertTvShow(TvShow&) { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::findTvShow(MediaId, TvShow&) const { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::upsertEpisode(Episode&) { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::listEpisodes(MediaId, std::vector<Episode>&) const { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::upsertGeneric(GenericFileEntry&) { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::findGeneric(MediaId, GenericFileEntry&) const { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::upsertArtist(Artist&) { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::findArtist(MediaId, Artist&) const { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::upsertAlbum(Album&) { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::findAlbum(MediaId, Album&) const { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::upsertSong(Song&) { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::findSong(MediaId, Song&) const { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::searchSongs(std::string_view, std::vector<Song>&) const { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::listAlbumSongs(MediaId, std::vector<Song>&) const { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::removeSong(MediaId) { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::upsertFingerprint(const CachedFingerprint&) { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::findFingerprint(MediaId, std::string_view, std::uint8_t, std::uint32_t, CachedFingerprint&) const { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::removeFingerprint(MediaId, std::string_view) { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::replaceSourceScan(const SourceCatalogSnapshot&) { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::loadSourceScan(MediaId, SourceCatalogSnapshot&) const { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::removeSourceData(MediaId) { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::loadProvenance(ProvenanceTarget, MediaId, FieldProvenanceMap&) const { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::saveProvenance(ProvenanceTarget, MediaId, const FieldProvenanceMap&) { return CatalogError::IoError; }
CatalogError SqliteCatalogStore::clearProvenance(ProvenanceTarget, MediaId) { return CatalogError::IoError; }

#endif

} // namespace tfm::media
