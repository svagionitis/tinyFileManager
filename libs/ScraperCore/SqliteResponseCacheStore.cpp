/// @file SqliteResponseCacheStore.cpp
/// @brief Implementation of bounded SQLite WAL store for ResponseCache.
#include "SqliteResponseCacheStore.h"

#include <cstddef>
#include <cstdint>

#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

#include <sqlite3.h>

#include "LocalFileSystem.h"

namespace tfm::scraper {

namespace {

struct StmtDeleter final {
    void operator()(sqlite3_stmt* stmt) const noexcept {
        if (stmt != nullptr) {
            (void)::sqlite3_finalize(stmt);
        }
    }
};

using StmtPtr = std::unique_ptr<sqlite3_stmt, StmtDeleter>;

[[nodiscard]] bool isSafeDbPath(std::string_view path) noexcept {
    if (path.empty()) {
        return false;
    }
    if (path.find('\0') != std::string_view::npos) {
        return false;
    }
    std::size_t start{0U};
    while (start <= path.size()) {
        std::size_t end{path.find_first_of("/\\", start)};
        if (end == std::string_view::npos) {
            end = path.size();
        }
        const std::string_view seg{path.substr(start, end - start)};
        if (seg == "..") {
            return false;
        }
        if (end == path.size()) {
            break;
        }
        start = end + 1U;
    }
    return true;
}

[[nodiscard]] bool isValidCacheKey(std::string_view key) noexcept {
    return !key.empty() && (key.size() <= SqliteResponseCacheStore::kMaxKeyBytes) &&
           (key.find('\0') == std::string_view::npos);
}

[[nodiscard]] bool execSql(sqlite3* db, const char* sql) noexcept {
    if ((db == nullptr) || (sql == nullptr)) {
        return false;
    }
    return ::sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK;
}

[[nodiscard]] StmtPtr prepareStmt(sqlite3* db, const char* sql) noexcept {
    sqlite3_stmt* raw{nullptr};
    if (::sqlite3_prepare_v2(db, sql, -1, &raw, nullptr) != SQLITE_OK) {
        if (raw != nullptr) {
            (void)::sqlite3_finalize(raw);
        }
        return StmtPtr{};
    }
    return StmtPtr{raw};
}

} // namespace

void SqliteResponseCacheStore::DbDeleter::operator()(sqlite3* db) const noexcept {
    if (db != nullptr) {
        (void)::sqlite3_close_v2(db);
    }
}

SqliteResponseCacheStore::SqliteResponseCacheStore(Config config) : config_{std::move(config)} {
    if (config_.maxEntries == 0U) {
        config_.maxEntries = 1U;
    }
}

SqliteResponseCacheStore::~SqliteResponseCacheStore() {
    close();
}

bool SqliteResponseCacheStore::open() {
    std::lock_guard<std::mutex> lock{mutex_};
    db_.reset();
    if (!isSafeDbPath(config_.dbPath)) {
        return false;
    }

    sqlite3* raw{nullptr};
    const int rc{::sqlite3_open_v2(config_.dbPath.c_str(),
                                   &raw,
                                   SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE,
                                   nullptr)};
    db_.reset(raw);
    if ((rc != SQLITE_OK) || !db_) {
        db_.reset();
        return false;
    }

    if (config_.enforcePrivateMode) {
        tfm::file::LocalFileSystem fs{};
        (void)fs.setPrivateMode(config_.dbPath);
    }

    if (!initSchemaLocked()) {
        db_.reset();
        return false;
    }
    return true;
}

void SqliteResponseCacheStore::close() noexcept {
    std::lock_guard<std::mutex> lock{mutex_};
    db_.reset();
}

bool SqliteResponseCacheStore::isOpen() const noexcept {
    std::lock_guard<std::mutex> lock{mutex_};
    return static_cast<bool>(db_);
}

bool SqliteResponseCacheStore::initSchemaLocked() {
    if (!execSql(db_.get(), "PRAGMA journal_mode=WAL;") ||
        !execSql(db_.get(), "PRAGMA synchronous=NORMAL;") ||
        !execSql(db_.get(), "PRAGMA busy_timeout=3000;")) {
        return false;
    }

    constexpr const char* kSchemaSql{
        "CREATE TABLE IF NOT EXISTS http_cache_meta ("
        "  key TEXT PRIMARY KEY,"
        "  value TEXT NOT NULL"
        ");"
        "INSERT OR IGNORE INTO http_cache_meta (key, value) VALUES ('schema_version', '1');"
        "CREATE TABLE IF NOT EXISTS http_cache ("
        "  cache_key TEXT PRIMARY KEY NOT NULL,"
        "  body BLOB NOT NULL,"
        "  expires_at_ms INTEGER NOT NULL,"
        "  negative INTEGER NOT NULL CHECK (negative IN (0, 1)),"
        "  last_access_ms INTEGER NOT NULL,"
        "  byte_size INTEGER NOT NULL"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_http_cache_expires ON http_cache (expires_at_ms);"
        "CREATE INDEX IF NOT EXISTS idx_http_cache_lru ON http_cache (last_access_ms);"};
    if (!execSql(db_.get(), kSchemaSql)) {
        return false;
    }

    StmtPtr ver{prepareStmt(db_.get(),
                            "SELECT value FROM http_cache_meta WHERE key = 'schema_version';")};
    if (!ver || (::sqlite3_step(ver.get()) != SQLITE_ROW)) {
        return false;
    }
    const unsigned char* text{::sqlite3_column_text(ver.get(), 0)};
    if (text == nullptr) {
        return false;
    }
    return std::string_view{reinterpret_cast<const char*>(text)} == "1";
}

std::size_t SqliteResponseCacheStore::entryCount() const {
    std::lock_guard<std::mutex> lock{mutex_};
    return entryCountLocked();
}

std::size_t SqliteResponseCacheStore::totalBytes() const {
    std::lock_guard<std::mutex> lock{mutex_};
    return totalBytesLocked();
}

std::size_t SqliteResponseCacheStore::entryCountLocked() const {
    if (!db_) {
        return 0U;
    }
    StmtPtr stmt{prepareStmt(db_.get(), "SELECT COUNT(*) FROM http_cache;")};
    if (!stmt || (::sqlite3_step(stmt.get()) != SQLITE_ROW)) {
        return 0U;
    }
    const sqlite3_int64 count{::sqlite3_column_int64(stmt.get(), 0)};
    return (count > 0) ? static_cast<std::size_t>(count) : 0U;
}

std::size_t SqliteResponseCacheStore::totalBytesLocked() const {
    if (!db_) {
        return 0U;
    }
    StmtPtr stmt{prepareStmt(db_.get(), "SELECT COALESCE(SUM(byte_size), 0) FROM http_cache;")};
    if (!stmt || (::sqlite3_step(stmt.get()) != SQLITE_ROW)) {
        return 0U;
    }
    const sqlite3_int64 total{::sqlite3_column_int64(stmt.get(), 0)};
    return (total > 0) ? static_cast<std::size_t>(total) : 0U;
}

bool SqliteResponseCacheStore::load(std::string_view key,
                                    std::int64_t nowMs,
                                    CacheRecord& out) {
    out = CacheRecord{};
    if (!isValidCacheKey(key)) {
        return false;
    }
    std::lock_guard<std::mutex> lock{mutex_};
    if (!db_) {
        return false;
    }

    StmtPtr stmt{prepareStmt(
        db_.get(),
        "SELECT body, expires_at_ms, negative FROM http_cache WHERE cache_key = ?1;")};
    if (!stmt) {
        return false;
    }
    if (::sqlite3_bind_text(stmt.get(),
                            1,
                            key.data(),
                            static_cast<int>(key.size()),
                            SQLITE_TRANSIENT) != SQLITE_OK) {
        return false;
    }
    if (::sqlite3_step(stmt.get()) != SQLITE_ROW) {
        return false;
    }

    const std::int64_t expiresAt{static_cast<std::int64_t>(::sqlite3_column_int64(stmt.get(), 1))};
    if (nowMs >= expiresAt) {
        stmt.reset();
        StmtPtr del{prepareStmt(db_.get(), "DELETE FROM http_cache WHERE cache_key = ?1;")};
        if (del &&
            (::sqlite3_bind_text(del.get(),
                                 1,
                                 key.data(),
                                 static_cast<int>(key.size()),
                                 SQLITE_TRANSIENT) == SQLITE_OK)) {
            (void)::sqlite3_step(del.get());
        }
        return false;
    }

    const void* blobPtr{::sqlite3_column_blob(stmt.get(), 0)};
    const int blobLen{::sqlite3_column_bytes(stmt.get(), 0)};
    const bool negative{::sqlite3_column_int(stmt.get(), 2) != 0};
    out.expiresAtMs = expiresAt;
    out.negative = negative;
    if ((blobPtr != nullptr) && (blobLen > 0) && !negative) {
        out.body.assign(static_cast<const char*>(blobPtr), static_cast<std::size_t>(blobLen));
    }
    stmt.reset();

    StmtPtr touch{prepareStmt(
        db_.get(), "UPDATE http_cache SET last_access_ms = ?1 WHERE cache_key = ?2;")};
    if (touch &&
        (::sqlite3_bind_int64(touch.get(), 1, static_cast<sqlite3_int64>(nowMs)) == SQLITE_OK) &&
        (::sqlite3_bind_text(touch.get(),
                             2,
                             key.data(),
                             static_cast<int>(key.size()),
                             SQLITE_TRANSIENT) == SQLITE_OK)) {
        (void)::sqlite3_step(touch.get());
    }
    return true;
}

bool SqliteResponseCacheStore::save(std::string_view key,
                                    std::string_view body,
                                    std::int64_t expiresAtMs,
                                    bool negative,
                                    std::int64_t nowMs) {
    if (!isValidCacheKey(key)) {
        return false;
    }
    const std::string_view payload{negative ? std::string_view{} : body};
    if ((payload.size() > config_.maxEntryBytes) || (payload.size() > config_.maxTotalBytes)) {
        return false;
    }

    std::lock_guard<std::mutex> lock{mutex_};
    if (!db_) {
        return false;
    }

    StmtPtr stmt{prepareStmt(
        db_.get(),
        "INSERT OR REPLACE INTO http_cache "
        "(cache_key, body, expires_at_ms, negative, last_access_ms, byte_size) "
        "VALUES (?1, ?2, ?3, ?4, ?5, ?6);")};
    if (!stmt) {
        return false;
    }

    const void* blobData{payload.empty() ? static_cast<const void*>("")
                                         : static_cast<const void*>(payload.data())};
    if ((::sqlite3_bind_text(stmt.get(),
                             1,
                             key.data(),
                             static_cast<int>(key.size()),
                             SQLITE_TRANSIENT) != SQLITE_OK) ||
        (::sqlite3_bind_blob64(stmt.get(),
                               2,
                               blobData,
                               static_cast<sqlite3_uint64>(payload.size()),
                               SQLITE_TRANSIENT) != SQLITE_OK) ||
        (::sqlite3_bind_int64(stmt.get(), 3, static_cast<sqlite3_int64>(expiresAtMs)) !=
         SQLITE_OK) ||
        (::sqlite3_bind_int(stmt.get(), 4, negative ? 1 : 0) != SQLITE_OK) ||
        (::sqlite3_bind_int64(stmt.get(), 5, static_cast<sqlite3_int64>(nowMs)) != SQLITE_OK) ||
        (::sqlite3_bind_int64(stmt.get(), 6, static_cast<sqlite3_int64>(payload.size())) !=
         SQLITE_OK)) {
        return false;
    }

    if (::sqlite3_step(stmt.get()) != SQLITE_DONE) {
        return false;
    }
    stmt.reset();

    evictIfNeededLocked(nowMs);
    return true;
}

void SqliteResponseCacheStore::remove(std::string_view key) {
    if (!isValidCacheKey(key)) {
        return;
    }
    std::lock_guard<std::mutex> lock{mutex_};
    if (!db_) {
        return;
    }
    StmtPtr stmt{prepareStmt(db_.get(), "DELETE FROM http_cache WHERE cache_key = ?1;")};
    if (stmt &&
        (::sqlite3_bind_text(stmt.get(),
                             1,
                             key.data(),
                             static_cast<int>(key.size()),
                             SQLITE_TRANSIENT) == SQLITE_OK)) {
        (void)::sqlite3_step(stmt.get());
    }
}

void SqliteResponseCacheStore::clear() {
    std::lock_guard<std::mutex> lock{mutex_};
    if (!db_) {
        return;
    }
    (void)execSql(db_.get(), "DELETE FROM http_cache;");
}

std::size_t SqliteResponseCacheStore::pruneExpired(std::int64_t nowMs) {
    std::lock_guard<std::mutex> lock{mutex_};
    return pruneExpiredLocked(nowMs);
}

std::size_t SqliteResponseCacheStore::pruneExpiredLocked(std::int64_t nowMs) {
    if (!db_) {
        return 0U;
    }
    StmtPtr stmt{prepareStmt(db_.get(), "DELETE FROM http_cache WHERE expires_at_ms <= ?1;")};
    if (!stmt ||
        (::sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(nowMs)) != SQLITE_OK)) {
        return 0U;
    }
    if (::sqlite3_step(stmt.get()) != SQLITE_DONE) {
        return 0U;
    }
    const int changed{::sqlite3_changes(db_.get())};
    return (changed > 0) ? static_cast<std::size_t>(changed) : 0U;
}

void SqliteResponseCacheStore::evictIfNeededLocked(std::int64_t nowMs) {
    if ((entryCountLocked() <= config_.maxEntries) &&
        (totalBytesLocked() <= config_.maxTotalBytes)) {
        return;
    }
    (void)execSql(db_.get(), "BEGIN IMMEDIATE;");
    (void)pruneExpiredLocked(nowMs);

    while ((entryCountLocked() > config_.maxEntries) ||
           (totalBytesLocked() > config_.maxTotalBytes)) {
        StmtPtr del{prepareStmt(
            db_.get(),
            "DELETE FROM http_cache WHERE cache_key = ("
            "  SELECT cache_key FROM http_cache "
            "  ORDER BY last_access_ms ASC, rowid ASC LIMIT 1"
            ");")};
        if (!del || (::sqlite3_step(del.get()) != SQLITE_DONE) ||
            (::sqlite3_changes(db_.get()) == 0)) {
            break;
        }
    }
    (void)execSql(db_.get(), "COMMIT;");
}

} // namespace tfm::scraper
