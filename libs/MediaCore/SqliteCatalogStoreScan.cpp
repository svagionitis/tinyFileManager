/// @file SqliteCatalogStoreScan.cpp
/// @brief SQLite source scan snapshot replace, load, and remove.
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
            "INSERT INTO movies(source_id, title, original_title, plot, year, runtime_sec, watched) "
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


#endif // defined(TFM_HAS_SQLITE3)

} // namespace tfm::media
