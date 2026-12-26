/// @file SqliteCatalogStore.cpp
/// @brief Implementation of SQLite3-backed ICatalogStore with WAL mode and FTS5 search.
#include "SqliteCatalogStore.h"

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

namespace {

class StmtGuard final {
public:
    explicit StmtGuard(sqlite3_stmt* stmt = nullptr) noexcept : stmt_{stmt} {}
    ~StmtGuard() {
        if (stmt_ != nullptr) {
            sqlite3_finalize(stmt_);
        }
    }
    StmtGuard(const StmtGuard&) = delete;
    StmtGuard& operator=(const StmtGuard&) = delete;

    [[nodiscard]] sqlite3_stmt* get() const noexcept { return stmt_; }

private:
    sqlite3_stmt* stmt_{nullptr};
};

constexpr std::size_t kMaxFingerprintBlobBytes{65536U};

std::string colText(sqlite3_stmt* stmt, int col) {
    const unsigned char* const ptr{sqlite3_column_text(stmt, col)};
    return (ptr != nullptr) ? std::string{reinterpret_cast<const char*>(ptr)} : std::string{};
}

} // namespace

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
        "  original_title TEXT, plot TEXT, year INTEGER, runtime INTEGER, watched INTEGER NOT NULL DEFAULT 0);"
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

CatalogError SqliteCatalogStore::upsertMovie(Movie& movie) {
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    const char* const sql{
        movie.id.isValid()
            ? "INSERT OR REPLACE INTO movies(id, source_id, title, original_title, plot, year, runtime, watched, set_id) "
              "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9);"
            : "INSERT INTO movies(source_id, title, original_title, plot, year, runtime, watched, set_id) "
              "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8);"};
    if (sqlite3_prepare_v2(db_, sql, -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    int idx{1};
    if (movie.id.isValid()) {
        sqlite3_bind_int64(stmt.get(), idx++, static_cast<sqlite3_int64>(movie.id.value()));
    }
    sqlite3_bind_int64(stmt.get(), idx++, static_cast<sqlite3_int64>(movie.sourceId.value()));
    sqlite3_bind_text(stmt.get(), idx++, movie.title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), idx++, movie.originalTitle.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), idx++, movie.plot.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt.get(), idx++, movie.year.has_value() ? static_cast<int>(movie.year->value()) : 0);
    sqlite3_bind_int(stmt.get(), idx++, movie.runtime.has_value() ? static_cast<int>(movie.runtime->value()) : 0);
    sqlite3_bind_int(stmt.get(), idx++, movie.watched ? 1 : 0);
    if (movie.setId.isValid()) {
        sqlite3_bind_int64(stmt.get(), idx, static_cast<sqlite3_int64>(movie.setId.value()));
    } else {
        sqlite3_bind_null(stmt.get(), idx);
    }

    if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
        return CatalogError::IoError;
    }
    if (!movie.id.isValid()) {
        movie.id = MediaId{static_cast<std::uint64_t>(sqlite3_last_insert_rowid(db_))};
    }
    (void)sqlite3_exec(db_, "INSERT INTO movies_fts(movies_fts) VALUES('rebuild');", nullptr, nullptr, nullptr);
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::findMovie(MediaId id, Movie& outMovie) const {
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    const char* const sql{
        "SELECT id, source_id, title, original_title, plot, year, runtime, watched, set_id "
        "FROM movies WHERE id = ?1;"};
    if (sqlite3_prepare_v2(db_, sql, -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(id.value()));
    if (sqlite3_step(stmt.get()) != SQLITE_ROW) {
        return CatalogError::NotFound;
    }
    outMovie = Movie{};
    outMovie.id = MediaId{static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 0))};
    outMovie.sourceId = MediaId{static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 1))};
    outMovie.title = colText(stmt.get(), 2);
    outMovie.originalTitle = colText(stmt.get(), 3);
    outMovie.plot = colText(stmt.get(), 4);
    const int yr{sqlite3_column_int(stmt.get(), 5)};
    if (yr > 0 && yr <= 0xFFFF) {
        outMovie.year = ReleaseYear::create(static_cast<std::uint16_t>(yr));
    }
    const int rt{sqlite3_column_int(stmt.get(), 6)};
    if (rt > 0 && rt <= 0xFFFF) {
        outMovie.runtime = RuntimeMinutes::create(static_cast<std::uint16_t>(rt));
    }
    outMovie.watched = (sqlite3_column_int(stmt.get(), 7) != 0);
    if (sqlite3_column_type(stmt.get(), 8) != SQLITE_NULL) {
        const sqlite3_int64 rawSetId{sqlite3_column_int64(stmt.get(), 8)};
        if (rawSetId > 0) {
            outMovie.setId = MediaId{static_cast<std::uint64_t>(rawSetId)};
        }
    }
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::searchMovies(std::string_view query,
                                              std::vector<Movie>& outMovies) const {
    outMovies.clear();
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    const char* const sql{
        query.empty()
            ? "SELECT id FROM movies ORDER BY id;"
            : "SELECT rowid FROM movies_fts WHERE movies_fts MATCH ?1 ORDER BY rowid;"};
    if (sqlite3_prepare_v2(db_, sql, -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    const std::string qStr{query};
    if (!query.empty()) {
        sqlite3_bind_text(stmt.get(), 1, qStr.c_str(), -1, SQLITE_TRANSIENT);
    }
    while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
        Movie m{};
        const MediaId id{static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 0))};
        if (findMovie(id, m) == CatalogError::Ok) {
            outMovies.push_back(m);
        }
    }
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::removeMovie(MediaId id) {
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    if (sqlite3_prepare_v2(db_, "DELETE FROM movies WHERE id = ?1;", -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(id.value()));
    if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
        return CatalogError::IoError;
    }
    return (sqlite3_changes(db_) > 0) ? CatalogError::Ok : CatalogError::NotFound;
}

CatalogError SqliteCatalogStore::upsertTvShow(TvShow& show) {
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    const char* const sql{
        show.id.isValid()
            ? "INSERT OR REPLACE INTO tv_shows(id, source_id, title, plot, status) VALUES (?1, ?2, ?3, ?4, ?5);"
            : "INSERT INTO tv_shows(source_id, title, plot, status) VALUES (?1, ?2, ?3, ?4);"};
    if (sqlite3_prepare_v2(db_, sql, -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    int idx{1};
    if (show.id.isValid()) {
        sqlite3_bind_int64(stmt.get(), idx++, static_cast<sqlite3_int64>(show.id.value()));
    }
    sqlite3_bind_int64(stmt.get(), idx++, static_cast<sqlite3_int64>(show.sourceId.value()));
    sqlite3_bind_text(stmt.get(), idx++, show.title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), idx++, show.plot.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), idx, show.status.c_str(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
        return CatalogError::IoError;
    }
    if (!show.id.isValid()) {
        show.id = MediaId{static_cast<std::uint64_t>(sqlite3_last_insert_rowid(db_))};
    }
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::findTvShow(MediaId id, TvShow& outShow) const {
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    if (sqlite3_prepare_v2(db_, "SELECT id, source_id, title, plot, status FROM tv_shows WHERE id = ?1;",
                           -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(id.value()));
    if (sqlite3_step(stmt.get()) != SQLITE_ROW) {
        return CatalogError::NotFound;
    }
    outShow = TvShow{};
    outShow.id = MediaId{static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 0))};
    outShow.sourceId = MediaId{static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 1))};
    outShow.title = colText(stmt.get(), 2);
    outShow.plot = colText(stmt.get(), 3);
    outShow.status = colText(stmt.get(), 4);
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::upsertEpisode(Episode& episode) {
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    const char* const sql{
        episode.id.isValid()
            ? "INSERT OR REPLACE INTO episodes(id, show_id, season_num, episode_num, title, aired, plot) "
              "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7);"
            : "INSERT INTO episodes(show_id, season_num, episode_num, title, aired, plot) "
              "VALUES (?1, ?2, ?3, ?4, ?5, ?6);"};
    if (sqlite3_prepare_v2(db_, sql, -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    int idx{1};
    if (episode.id.isValid()) {
        sqlite3_bind_int64(stmt.get(), idx++, static_cast<sqlite3_int64>(episode.id.value()));
    }
    sqlite3_bind_int64(stmt.get(), idx++, static_cast<sqlite3_int64>(episode.showId.value()));
    sqlite3_bind_int(stmt.get(), idx++, static_cast<int>(episode.seasonNumber));
    sqlite3_bind_int(stmt.get(), idx++, static_cast<int>(episode.episodeNumber));
    sqlite3_bind_text(stmt.get(), idx++, episode.title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), idx++, episode.aired.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), idx, episode.plot.c_str(), -1, SQLITE_TRANSIENT);
    const int rc{sqlite3_step(stmt.get())};
    if (rc == SQLITE_CONSTRAINT) {
        return CatalogError::ConstraintViolation;
    }
    if (rc != SQLITE_DONE) {
        return CatalogError::IoError;
    }
    if (!episode.id.isValid()) {
        episode.id = MediaId{static_cast<std::uint64_t>(sqlite3_last_insert_rowid(db_))};
    }
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::listEpisodes(MediaId showId,
                                              std::vector<Episode>& outEpisodes) const {
    outEpisodes.clear();
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    const char* const sql{
        "SELECT id, show_id, season_num, episode_num, title, aired, plot "
        "FROM episodes WHERE show_id = ?1 ORDER BY season_num, episode_num;"};
    if (sqlite3_prepare_v2(db_, sql, -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(showId.value()));
    while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
        Episode ep{};
        ep.id = MediaId{static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 0))};
        ep.showId = MediaId{static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 1))};
        ep.seasonNumber = static_cast<std::uint16_t>(sqlite3_column_int(stmt.get(), 2));
        ep.episodeNumber = static_cast<std::uint16_t>(sqlite3_column_int(stmt.get(), 3));
        ep.title = colText(stmt.get(), 4);
        ep.aired = colText(stmt.get(), 5);
        ep.plot = colText(stmt.get(), 6);
        outEpisodes.push_back(ep);
    }
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::upsertGeneric(GenericFileEntry& entry) {
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    const char* const sql{
        entry.id.isValid()
            ? "INSERT OR REPLACE INTO generic_files(id, source_id, rel_path, notes) VALUES (?1, ?2, ?3, ?4);"
            : "INSERT INTO generic_files(source_id, rel_path, notes) VALUES (?1, ?2, ?3);"};
    if (sqlite3_prepare_v2(db_, sql, -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    int idx{1};
    if (entry.id.isValid()) {
        sqlite3_bind_int64(stmt.get(), idx++, static_cast<sqlite3_int64>(entry.id.value()));
    }
    sqlite3_bind_int64(stmt.get(), idx++, static_cast<sqlite3_int64>(entry.sourceId.value()));
    sqlite3_bind_text(stmt.get(), idx++, entry.file.relativePath.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), idx, entry.notes.c_str(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
        return CatalogError::IoError;
    }
    if (!entry.id.isValid()) {
        entry.id = MediaId{static_cast<std::uint64_t>(sqlite3_last_insert_rowid(db_))};
    }
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::findGeneric(MediaId id, GenericFileEntry& outEntry) const {
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    if (sqlite3_prepare_v2(db_, "SELECT id, source_id, rel_path, notes FROM generic_files WHERE id = ?1;",
                           -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(id.value()));
    if (sqlite3_step(stmt.get()) != SQLITE_ROW) {
        return CatalogError::NotFound;
    }
    outEntry = GenericFileEntry{};
    outEntry.id = MediaId{static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 0))};
    outEntry.sourceId = MediaId{static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 1))};
    outEntry.file.relativePath = colText(stmt.get(), 2);
    outEntry.notes = colText(stmt.get(), 3);
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::upsertArtist(Artist& artist) {
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    const char* const sql{
        artist.id.isValid()
            ? "INSERT OR REPLACE INTO artists(id, name, sort_name, biography) VALUES (?1, ?2, ?3, ?4);"
            : "INSERT INTO artists(name, sort_name, biography) VALUES (?1, ?2, ?3);"};
    if (sqlite3_prepare_v2(db_, sql, -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    int idx{1};
    if (artist.id.isValid()) {
        sqlite3_bind_int64(stmt.get(), idx++, static_cast<sqlite3_int64>(artist.id.value()));
    }
    sqlite3_bind_text(stmt.get(), idx++, artist.name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), idx++, artist.sortName.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), idx, artist.biography.c_str(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
        return CatalogError::IoError;
    }
    if (!artist.id.isValid()) {
        artist.id = MediaId{static_cast<std::uint64_t>(sqlite3_last_insert_rowid(db_))};
    }
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::findArtist(MediaId id, Artist& outArtist) const {
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    if (sqlite3_prepare_v2(db_, "SELECT id, name, sort_name, biography FROM artists WHERE id = ?1;",
                           -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(id.value()));
    if (sqlite3_step(stmt.get()) != SQLITE_ROW) {
        return CatalogError::NotFound;
    }
    outArtist = Artist{};
    outArtist.id = MediaId{static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 0))};
    outArtist.name = colText(stmt.get(), 1);
    outArtist.sortName = colText(stmt.get(), 2);
    outArtist.biography = colText(stmt.get(), 3);
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::upsertAlbum(Album& album) {
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    const char* const sql{
        album.id.isValid()
            ? "INSERT OR REPLACE INTO albums(id, artist_id, title, artist_name, year, review) VALUES (?1, ?2, ?3, ?4, ?5, ?6);"
            : "INSERT INTO albums(artist_id, title, artist_name, year, review) VALUES (?1, ?2, ?3, ?4, ?5);"};
    if (sqlite3_prepare_v2(db_, sql, -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    int idx{1};
    if (album.id.isValid()) {
        sqlite3_bind_int64(stmt.get(), idx++, static_cast<sqlite3_int64>(album.id.value()));
    }
    sqlite3_bind_int64(stmt.get(), idx++, static_cast<sqlite3_int64>(album.artistId.value()));
    sqlite3_bind_text(stmt.get(), idx++, album.title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), idx++, album.artistName.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt.get(), idx++, album.year.has_value() ? static_cast<int>(album.year->value()) : 0);
    sqlite3_bind_text(stmt.get(), idx, album.review.c_str(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
        return CatalogError::IoError;
    }
    if (!album.id.isValid()) {
        album.id = MediaId{static_cast<std::uint64_t>(sqlite3_last_insert_rowid(db_))};
    }
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::findAlbum(MediaId id, Album& outAlbum) const {
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    if (sqlite3_prepare_v2(db_, "SELECT id, artist_id, title, artist_name, year, review FROM albums WHERE id = ?1;",
                           -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(id.value()));
    if (sqlite3_step(stmt.get()) != SQLITE_ROW) {
        return CatalogError::NotFound;
    }
    outAlbum = Album{};
    outAlbum.id = MediaId{static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 0))};
    outAlbum.artistId = MediaId{static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 1))};
    outAlbum.title = colText(stmt.get(), 2);
    outAlbum.artistName = colText(stmt.get(), 3);
    const int yr{sqlite3_column_int(stmt.get(), 4)};
    if (yr > 0 && yr <= 0xFFFF) {
        outAlbum.year = ReleaseYear::create(static_cast<std::uint16_t>(yr));
    }
    outAlbum.review = colText(stmt.get(), 5);
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::upsertSong(Song& song) {
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    const char* const sql{
        song.id.isValid()
            ? "INSERT OR REPLACE INTO songs(id, source_id, artist_id, album_id, title, artist_name, album_title, track_num, disc_num, year, duration_sec) "
              "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11);"
            : "INSERT INTO songs(source_id, artist_id, album_id, title, artist_name, album_title, track_num, disc_num, year, duration_sec) "
              "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10);"};
    if (sqlite3_prepare_v2(db_, sql, -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    int idx{1};
    if (song.id.isValid()) {
        sqlite3_bind_int64(stmt.get(), idx++, static_cast<sqlite3_int64>(song.id.value()));
    }
    sqlite3_bind_int64(stmt.get(), idx++, static_cast<sqlite3_int64>(song.sourceId.value()));
    sqlite3_bind_int64(stmt.get(), idx++, static_cast<sqlite3_int64>(song.artistId.value()));
    sqlite3_bind_int64(stmt.get(), idx++, static_cast<sqlite3_int64>(song.albumId.value()));
    sqlite3_bind_text(stmt.get(), idx++, song.title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), idx++, song.artistName.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), idx++, song.albumTitle.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt.get(), idx++, song.trackNumber.has_value() ? static_cast<int>(song.trackNumber->value()) : 0);
    sqlite3_bind_int(stmt.get(), idx++, song.discNumber.has_value() ? static_cast<int>(song.discNumber->value()) : 0);
    sqlite3_bind_int(stmt.get(), idx++, song.year.has_value() ? static_cast<int>(song.year->value()) : 0);
    sqlite3_bind_int64(stmt.get(), idx, static_cast<sqlite3_int64>(song.durationSec));
    if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
        return CatalogError::IoError;
    }
    if (!song.id.isValid()) {
        song.id = MediaId{static_cast<std::uint64_t>(sqlite3_last_insert_rowid(db_))};
    }
    (void)sqlite3_exec(db_, "INSERT INTO songs_fts(songs_fts) VALUES('rebuild');", nullptr, nullptr, nullptr);
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::findSong(MediaId id, Song& outSong) const {
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    const char* const sql{
        "SELECT id, source_id, artist_id, album_id, title, artist_name, album_title, track_num, disc_num, year, duration_sec "
        "FROM songs WHERE id = ?1;"};
    if (sqlite3_prepare_v2(db_, sql, -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(id.value()));
    if (sqlite3_step(stmt.get()) != SQLITE_ROW) {
        return CatalogError::NotFound;
    }
    outSong = Song{};
    outSong.id = MediaId{static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 0))};
    outSong.sourceId = MediaId{static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 1))};
    outSong.artistId = MediaId{static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 2))};
    outSong.albumId = MediaId{static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 3))};
    outSong.title = colText(stmt.get(), 4);
    outSong.artistName = colText(stmt.get(), 5);
    outSong.albumTitle = colText(stmt.get(), 6);
    const int trk{sqlite3_column_int(stmt.get(), 7)};
    if (trk > 0 && trk <= 0xFFFF) {
        outSong.trackNumber = TrackNumber::create(static_cast<std::uint16_t>(trk));
    }
    const int dsc{sqlite3_column_int(stmt.get(), 8)};
    if (dsc > 0 && dsc <= 0xFFFF) {
        outSong.discNumber = DiscNumber::create(static_cast<std::uint16_t>(dsc));
    }
    const int yr{sqlite3_column_int(stmt.get(), 9)};
    if (yr > 0 && yr <= 0xFFFF) {
        outSong.year = ReleaseYear::create(static_cast<std::uint16_t>(yr));
    }
    outSong.durationSec = static_cast<std::uint32_t>(sqlite3_column_int64(stmt.get(), 10));
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::searchSongs(std::string_view query,
                                             std::vector<Song>& outSongs) const {
    outSongs.clear();
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    const char* const sql{
        query.empty()
            ? "SELECT id FROM songs ORDER BY id;"
            : "SELECT rowid FROM songs_fts WHERE songs_fts MATCH ?1 ORDER BY rowid;"};
    if (sqlite3_prepare_v2(db_, sql, -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    const std::string qStr{query};
    if (!query.empty()) {
        sqlite3_bind_text(stmt.get(), 1, qStr.c_str(), -1, SQLITE_TRANSIENT);
    }
    while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
        Song s{};
        const MediaId id{static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 0))};
        if (findSong(id, s) == CatalogError::Ok) {
            outSongs.push_back(s);
        }
    }
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::listAlbumSongs(MediaId albumId,
                                                std::vector<Song>& outSongs) const {
    outSongs.clear();
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    const char* const sql{"SELECT id FROM songs WHERE album_id = ?1 ORDER BY disc_num, track_num;"};
    if (sqlite3_prepare_v2(db_, sql, -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(albumId.value()));
    while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
        Song s{};
        const MediaId id{static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 0))};
        if (findSong(id, s) == CatalogError::Ok) {
            outSongs.push_back(s);
        }
    }
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::removeSong(MediaId id) {
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    if (sqlite3_prepare_v2(db_, "DELETE FROM songs WHERE id = ?1;", -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(id.value()));
    if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
        return CatalogError::IoError;
    }
    return (sqlite3_changes(db_) > 0) ? CatalogError::Ok : CatalogError::NotFound;
}

CatalogError SqliteCatalogStore::upsertFingerprint(const CachedFingerprint& record) {
    if (db_ == nullptr || record.relativePath.empty() ||
        record.payload.size() > kMaxFingerprintBlobBytes) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    const char* const sql{
        "INSERT INTO file_fingerprints("
        "  source_id, rel_path, file_size, mtime_ms, fp_kind, algo_version, duration_ms, payload) "
        "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8) "
        "ON CONFLICT(source_id, rel_path, fp_kind, algo_version) DO UPDATE SET "
        "  file_size = excluded.file_size, mtime_ms = excluded.mtime_ms, "
        "  duration_ms = excluded.duration_ms, payload = excluded.payload;"};
    if (sqlite3_prepare_v2(db_, sql, -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(record.sourceId.value()));
    sqlite3_bind_text(stmt.get(), 2, record.relativePath.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt.get(), 3, static_cast<sqlite3_int64>(record.fileSize));
    sqlite3_bind_int64(stmt.get(), 4, static_cast<sqlite3_int64>(record.mtimeMs));
    sqlite3_bind_int(stmt.get(), 5, static_cast<int>(record.fpKind));
    sqlite3_bind_int64(stmt.get(), 6, static_cast<sqlite3_int64>(record.algoVersion));
    sqlite3_bind_int64(stmt.get(), 7, static_cast<sqlite3_int64>(record.durationMs));
    const void* const blobPtr{record.payload.empty() ? static_cast<const void*>("") : record.payload.data()};
    sqlite3_bind_blob(stmt.get(), 8, blobPtr, static_cast<int>(record.payload.size()), SQLITE_TRANSIENT);
    if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
        return CatalogError::IoError;
    }
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::findFingerprint(MediaId sourceId,
                                                 std::string_view relPath,
                                                 std::uint8_t fpKind,
                                                 std::uint32_t algoVersion,
                                                 CachedFingerprint& outRecord) const {
    outRecord = CachedFingerprint{};
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    const char* const sql{
        "SELECT file_size, mtime_ms, duration_ms, payload FROM file_fingerprints "
        "WHERE source_id = ?1 AND rel_path = ?2 AND fp_kind = ?3 AND algo_version = ?4;"};
    if (sqlite3_prepare_v2(db_, sql, -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    const std::string pathStr{relPath};
    sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(sourceId.value()));
    sqlite3_bind_text(stmt.get(), 2, pathStr.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt.get(), 3, static_cast<int>(fpKind));
    sqlite3_bind_int64(stmt.get(), 4, static_cast<sqlite3_int64>(algoVersion));
    const int rc{sqlite3_step(stmt.get())};
    if (rc != SQLITE_ROW) {
        return (rc == SQLITE_DONE) ? CatalogError::NotFound : CatalogError::IoError;
    }

    const int blobBytes{sqlite3_column_bytes(stmt.get(), 3)};
    if (blobBytes < 0 || static_cast<std::size_t>(blobBytes) > kMaxFingerprintBlobBytes) {
        return CatalogError::IoError;
    }

    outRecord.sourceId = sourceId;
    outRecord.relativePath = pathStr;
    outRecord.fileSize = static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 0));
    outRecord.mtimeMs = static_cast<std::int64_t>(sqlite3_column_int64(stmt.get(), 1));
    outRecord.fpKind = fpKind;
    outRecord.algoVersion = algoVersion;
    outRecord.durationMs = static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 2));
    if (blobBytes > 0) {
        const void* const rawBlob{sqlite3_column_blob(stmt.get(), 3)};
        if (rawBlob == nullptr) {
            return CatalogError::IoError;
        }
        const std::size_t count{static_cast<std::size_t>(blobBytes)};
        outRecord.payload.resize(count);
        std::memcpy(outRecord.payload.data(), rawBlob, count);
    }
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::removeFingerprint(MediaId sourceId, std::string_view relPath) {
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    if (sqlite3_prepare_v2(db_, "DELETE FROM file_fingerprints WHERE source_id = ?1 AND rel_path = ?2;",
                           -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    const std::string pathStr{relPath};
    sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(sourceId.value()));
    sqlite3_bind_text(stmt.get(), 2, pathStr.c_str(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
        return CatalogError::IoError;
    }
    return (sqlite3_changes(db_) > 0) ? CatalogError::Ok : CatalogError::NotFound;
}

CatalogError SqliteCatalogStore::replaceSourceScan(const SourceCatalogSnapshot& snap) {
    if (db_ == nullptr || !snap.sourceId.isValid()) {
        return CatalogError::IoError;
    }

    std::vector<std::uint8_t> blob{};
    if (!CatalogSnapshotCodec::encode(snap, blob)) {
        return CatalogError::IoError;
    }

    if (sqlite3_exec(db_, "BEGIN IMMEDIATE;", nullptr, nullptr, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }

    auto rollback = [this]() noexcept {
        (void)sqlite3_exec(db_, "ROLLBACK;", nullptr, nullptr, nullptr);
    };

    const sqlite3_int64 sid{static_cast<sqlite3_int64>(snap.sourceId.value())};

    // Ensure parent data_sources row exists for FK integrity.
    {
        sqlite3_stmt* raw{nullptr};
        if (sqlite3_prepare_v2(
                db_,
                "INSERT OR IGNORE INTO data_sources(id, name, root_path, kind) VALUES (?1, '', '', ?2);",
                -1, &raw, nullptr) != SQLITE_OK) {
            rollback();
            return CatalogError::IoError;
        }
        const StmtGuard stmt{raw};
        sqlite3_bind_int64(stmt.get(), 1, sid);
        sqlite3_bind_int(stmt.get(), 2, static_cast<int>(snap.kind));
        if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
            rollback();
            return CatalogError::IoError;
        }
    }

    // Replace relational scanned_files rows for this source.
    {
        sqlite3_stmt* raw{nullptr};
        if (sqlite3_prepare_v2(db_, "DELETE FROM scanned_files WHERE source_id = ?1;",
                               -1, &raw, nullptr) != SQLITE_OK) {
            rollback();
            return CatalogError::IoError;
        }
        const StmtGuard stmt{raw};
        sqlite3_bind_int64(stmt.get(), 1, sid);
        if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
            rollback();
            return CatalogError::IoError;
        }
    }

    if (!snap.files.empty()) {
        sqlite3_stmt* raw{nullptr};
        const char* const insSql{
            "INSERT INTO scanned_files("
            "source_id, rel_path, size_bytes, mtime_ms, is_dir, device_id, file_id, media_kind) "
            "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8);"};
        if (sqlite3_prepare_v2(db_, insSql, -1, &raw, nullptr) != SQLITE_OK) {
            rollback();
            return CatalogError::IoError;
        }
        const StmtGuard stmt{raw};
        for (const tfm::file::ScannedEntry& e : snap.files) {
            sqlite3_reset(stmt.get());
            sqlite3_clear_bindings(stmt.get());
            const std::string& rel{e.path.str()};
            sqlite3_bind_int64(stmt.get(), 1, sid);
            sqlite3_bind_text(stmt.get(), 2, rel.c_str(), static_cast<int>(rel.size()), SQLITE_TRANSIENT);
            sqlite3_bind_int64(stmt.get(), 3, static_cast<sqlite3_int64>(e.stat.sizeBytes));
            sqlite3_bind_int64(stmt.get(), 4, static_cast<sqlite3_int64>(e.stat.mtimeMs));
            sqlite3_bind_int(stmt.get(), 5, e.stat.isDirectory ? 1 : 0);
            sqlite3_bind_int64(stmt.get(), 6, static_cast<sqlite3_int64>(e.stat.deviceId));
            sqlite3_bind_int64(stmt.get(), 7, static_cast<sqlite3_int64>(e.stat.fileId));
            sqlite3_bind_int(stmt.get(), 8, static_cast<int>(e.kind));
            if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
                rollback();
                return CatalogError::IoError;
            }
        }
    }

    // Upsert full fidelity snapshot blob for movies, shows, songs, and TechInfo.
    {
        sqlite3_stmt* raw{nullptr};
        const char* const snapSql{
            "INSERT OR REPLACE INTO source_snapshots(source_id, kind, saved_epoch_ms, payload_blob) "
            "VALUES (?1, ?2, ?3, ?4);"};
        if (sqlite3_prepare_v2(db_, snapSql, -1, &raw, nullptr) != SQLITE_OK) {
            rollback();
            return CatalogError::IoError;
        }
        const StmtGuard stmt{raw};
        sqlite3_bind_int64(stmt.get(), 1, sid);
        sqlite3_bind_int(stmt.get(), 2, static_cast<int>(snap.kind));
        sqlite3_bind_int64(stmt.get(), 3, static_cast<sqlite3_int64>(snap.savedEpochMs));
        sqlite3_bind_blob(stmt.get(), 4, blob.data(), static_cast<int>(blob.size()), SQLITE_TRANSIENT);
        if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
            rollback();
            return CatalogError::IoError;
        }
    }

    // Replace relational movies, tv_shows (cascading episodes), and songs rows for this source.
    const char* const delSqls[] = {
        "DELETE FROM movies WHERE source_id = ?1;",
        "DELETE FROM tv_shows WHERE source_id = ?1;",
        "DELETE FROM songs WHERE source_id = ?1;"};
    for (const char* const delSql : delSqls) {
        sqlite3_stmt* raw{nullptr};
        if (sqlite3_prepare_v2(db_, delSql, -1, &raw, nullptr) != SQLITE_OK) {
            rollback();
            return CatalogError::IoError;
        }
        const StmtGuard stmt{raw};
        sqlite3_bind_int64(stmt.get(), 1, sid);
        if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
            rollback();
            return CatalogError::IoError;
        }
    }

    if (!snap.movies.empty()) {
        sqlite3_stmt* raw{nullptr};
        const char* const mSql{
            "INSERT INTO movies(source_id, title, original_title, plot, year, runtime, watched) "
            "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7);"};
        if (sqlite3_prepare_v2(db_, mSql, -1, &raw, nullptr) != SQLITE_OK) {
            rollback();
            return CatalogError::IoError;
        }
        const StmtGuard stmt{raw};
        for (const Movie& m : snap.movies) {
            sqlite3_reset(stmt.get());
            sqlite3_clear_bindings(stmt.get());
            sqlite3_bind_int64(stmt.get(), 1, sid);
            sqlite3_bind_text(stmt.get(), 2, m.title.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt.get(), 3, m.originalTitle.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt.get(), 4, m.plot.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(stmt.get(), 5, m.year.has_value() ? static_cast<int>(m.year->value()) : 0);
            sqlite3_bind_int(stmt.get(), 6, m.runtime.has_value() ? static_cast<int>(m.runtime->value()) : 0);
            sqlite3_bind_int(stmt.get(), 7, m.watched ? 1 : 0);
            if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
                rollback();
                return CatalogError::IoError;
            }
        }
    }

    if (!snap.shows.empty()) {
        sqlite3_stmt* rawShow{nullptr};
        sqlite3_stmt* rawEp{nullptr};
        const char* const showSql{
            "INSERT INTO tv_shows(source_id, title, plot, status) VALUES (?1, ?2, ?3, ?4);"};
        const char* const epSql{
            "INSERT INTO episodes(show_id, season_num, episode_num, title, aired, plot) "
            "VALUES (?1, ?2, ?3, ?4, ?5, ?6);"};
        if (sqlite3_prepare_v2(db_, showSql, -1, &rawShow, nullptr) != SQLITE_OK ||
            sqlite3_prepare_v2(db_, epSql, -1, &rawEp, nullptr) != SQLITE_OK) {
            if (rawShow != nullptr) {
                sqlite3_finalize(rawShow);
            }
            if (rawEp != nullptr) {
                sqlite3_finalize(rawEp);
            }
            rollback();
            return CatalogError::IoError;
        }
        const StmtGuard showStmt{rawShow};
        const StmtGuard epStmt{rawEp};
        for (const TvShow& s : snap.shows) {
            sqlite3_reset(showStmt.get());
            sqlite3_clear_bindings(showStmt.get());
            sqlite3_bind_int64(showStmt.get(), 1, sid);
            sqlite3_bind_text(showStmt.get(), 2, s.title.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(showStmt.get(), 3, s.plot.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(showStmt.get(), 4, s.status.c_str(), -1, SQLITE_TRANSIENT);
            if (sqlite3_step(showStmt.get()) != SQLITE_DONE) {
                rollback();
                return CatalogError::IoError;
            }
            const sqlite3_int64 showRowId{sqlite3_last_insert_rowid(db_)};
            for (const Season& sea : s.seasons) {
                for (const Episode& ep : sea.episodes) {
                    sqlite3_reset(epStmt.get());
                    sqlite3_clear_bindings(epStmt.get());
                    sqlite3_bind_int64(epStmt.get(), 1, showRowId);
                    sqlite3_bind_int(epStmt.get(), 2, static_cast<int>(ep.seasonNumber));
                    sqlite3_bind_int(epStmt.get(), 3, static_cast<int>(ep.episodeNumber));
                    sqlite3_bind_text(epStmt.get(), 4, ep.title.c_str(), -1, SQLITE_TRANSIENT);
                    sqlite3_bind_text(epStmt.get(), 5, ep.aired.c_str(), -1, SQLITE_TRANSIENT);
                    sqlite3_bind_text(epStmt.get(), 6, ep.plot.c_str(), -1, SQLITE_TRANSIENT);
                    if (sqlite3_step(epStmt.get()) != SQLITE_DONE) {
                        rollback();
                        return CatalogError::IoError;
                    }
                }
            }
        }
    }

    if (!snap.songs.empty()) {
        sqlite3_stmt* raw{nullptr};
        const char* const sSql{
            "INSERT INTO songs(source_id, artist_id, album_id, title, artist_name, album_title, "
            "track_num, disc_num, year, duration_sec) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10);"};
        if (sqlite3_prepare_v2(db_, sSql, -1, &raw, nullptr) != SQLITE_OK) {
            rollback();
            return CatalogError::IoError;
        }
        const StmtGuard stmt{raw};
        for (const Song& sg : snap.songs) {
            sqlite3_reset(stmt.get());
            sqlite3_clear_bindings(stmt.get());
            sqlite3_bind_int64(stmt.get(), 1, sid);
            sqlite3_bind_int64(stmt.get(), 2, static_cast<sqlite3_int64>(sg.artistId.value()));
            sqlite3_bind_int64(stmt.get(), 3, static_cast<sqlite3_int64>(sg.albumId.value()));
            sqlite3_bind_text(stmt.get(), 4, sg.title.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt.get(), 5, sg.artistName.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt.get(), 6, sg.albumTitle.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(stmt.get(), 7, sg.trackNumber.has_value() ? static_cast<int>(sg.trackNumber->value()) : 0);
            sqlite3_bind_int(stmt.get(), 8, sg.discNumber.has_value() ? static_cast<int>(sg.discNumber->value()) : 0);
            sqlite3_bind_int(stmt.get(), 9, sg.year.has_value() ? static_cast<int>(sg.year->value()) : 0);
            sqlite3_bind_int64(stmt.get(), 10, static_cast<sqlite3_int64>(sg.durationSec));
            if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
                rollback();
                return CatalogError::IoError;
            }
        }
    }

    (void)sqlite3_exec(db_, "INSERT INTO movies_fts(movies_fts) VALUES('rebuild');", nullptr, nullptr, nullptr);
    (void)sqlite3_exec(db_, "INSERT INTO songs_fts(songs_fts) VALUES('rebuild');", nullptr, nullptr, nullptr);

    if (sqlite3_exec(db_, "COMMIT;", nullptr, nullptr, nullptr) != SQLITE_OK) {
        rollback();
        return CatalogError::IoError;
    }
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::loadSourceScan(MediaId sourceId,
                                                SourceCatalogSnapshot& outSnap) const {
    outSnap = SourceCatalogSnapshot{};
    if (db_ == nullptr || !sourceId.isValid()) {
        return CatalogError::IoError;
    }

    sqlite3_stmt* raw{nullptr};
    if (sqlite3_prepare_v2(db_, "SELECT payload_blob FROM source_snapshots WHERE source_id = ?1;",
                           -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(sourceId.value()));

    const int rc{sqlite3_step(stmt.get())};
    if (rc == SQLITE_DONE) {
        return CatalogError::NotFound;
    }
    if (rc != SQLITE_ROW) {
        return CatalogError::IoError;
    }

    const int blobBytes{sqlite3_column_bytes(stmt.get(), 0)};
    const void* const rawBlob{sqlite3_column_blob(stmt.get(), 0)};
    if (blobBytes <= 0 || rawBlob == nullptr) {
        return CatalogError::IoError;
    }
    const std::size_t count{static_cast<std::size_t>(blobBytes)};
    std::vector<std::uint8_t> bytes(count);
    std::memcpy(bytes.data(), rawBlob, count);
    return CatalogSnapshotCodec::decode(bytes, outSnap) ? CatalogError::Ok : CatalogError::IoError;
}

CatalogError SqliteCatalogStore::removeSourceData(MediaId sourceId) {
    if (db_ == nullptr || !sourceId.isValid()) {
        return CatalogError::IoError;
    }
    const sqlite3_int64 sid{static_cast<sqlite3_int64>(sourceId.value())};
    const char* const stmts[] = {
        "DELETE FROM movies WHERE source_id = ?1;",
        "DELETE FROM tv_shows WHERE source_id = ?1;",
        "DELETE FROM songs WHERE source_id = ?1;",
        "DELETE FROM data_sources WHERE id = ?1;"};
    for (const char* const sql : stmts) {
        sqlite3_stmt* raw{nullptr};
        if (sqlite3_prepare_v2(db_, sql, -1, &raw, nullptr) != SQLITE_OK) {
            return CatalogError::IoError;
        }
        const StmtGuard stmt{raw};
        sqlite3_bind_int64(stmt.get(), 1, sid);
        if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
            return CatalogError::IoError;
        }
    }
    (void)sqlite3_exec(db_, "INSERT INTO movies_fts(movies_fts) VALUES('rebuild');", nullptr, nullptr, nullptr);
    (void)sqlite3_exec(db_, "INSERT INTO songs_fts(songs_fts) VALUES('rebuild');", nullptr, nullptr, nullptr);
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::upsertMovieSet(MovieSet& set) {
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    if (set.name.empty()) {
        return CatalogError::ConstraintViolation;
    }
    sqlite3_stmt* raw{nullptr};
    const char* const sql{
        set.id.isValid()
            ? "INSERT OR REPLACE INTO movie_sets(id, name, overview) VALUES (?1, ?2, ?3);"
            : "INSERT INTO movie_sets(name, overview) VALUES (?1, ?2);"};
    if (sqlite3_prepare_v2(db_, sql, -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    int idx{1};
    if (set.id.isValid()) {
        sqlite3_bind_int64(stmt.get(), idx++, static_cast<sqlite3_int64>(set.id.value()));
    }
    sqlite3_bind_text(stmt.get(), idx++, set.name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), idx, set.overview.c_str(), -1, SQLITE_TRANSIENT);

    const int rc{sqlite3_step(stmt.get())};
    if (rc == SQLITE_CONSTRAINT) {
        return CatalogError::ConstraintViolation;
    }
    if (rc != SQLITE_DONE) {
        return CatalogError::IoError;
    }
    if (!set.id.isValid()) {
        set.id = MediaId{static_cast<std::uint64_t>(sqlite3_last_insert_rowid(db_))};
    }
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::findMovieSet(MediaId id, MovieSet& outSet) const {
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    if (sqlite3_prepare_v2(db_, "SELECT id, name, overview FROM movie_sets WHERE id = ?1;",
                           -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(id.value()));
    if (sqlite3_step(stmt.get()) != SQLITE_ROW) {
        return CatalogError::NotFound;
    }
    outSet = MovieSet{};
    outSet.id = MediaId{static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 0))};
    outSet.name = colText(stmt.get(), 1);
    outSet.overview = colText(stmt.get(), 2);
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::listMovieSets(std::vector<MovieSet>& outSets) const {
    outSets.clear();
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    if (sqlite3_prepare_v2(db_,
                           "SELECT id, name, overview FROM movie_sets ORDER BY name COLLATE NOCASE;",
                           -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
        MovieSet s{};
        s.id = MediaId{static_cast<std::uint64_t>(sqlite3_column_int64(stmt.get(), 0))};
        s.name = colText(stmt.get(), 1);
        s.overview = colText(stmt.get(), 2);
        outSets.push_back(std::move(s));
    }
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::removeMovieSet(MediaId id) {
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* clearRaw{nullptr};
    if (sqlite3_prepare_v2(db_, "UPDATE movies SET set_id = NULL WHERE set_id = ?1;",
                           -1, &clearRaw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard clearStmt{clearRaw};
    sqlite3_bind_int64(clearStmt.get(), 1, static_cast<sqlite3_int64>(id.value()));
    if (sqlite3_step(clearStmt.get()) != SQLITE_DONE) {
        return CatalogError::IoError;
    }

    sqlite3_stmt* delRaw{nullptr};
    if (sqlite3_prepare_v2(db_, "DELETE FROM movie_sets WHERE id = ?1;",
                           -1, &delRaw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard delStmt{delRaw};
    sqlite3_bind_int64(delStmt.get(), 1, static_cast<sqlite3_int64>(id.value()));
    if (sqlite3_step(delStmt.get()) != SQLITE_DONE) {
        return CatalogError::IoError;
    }
    return (sqlite3_changes(db_) > 0) ? CatalogError::Ok : CatalogError::NotFound;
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

#endif

} // namespace tfm::media
