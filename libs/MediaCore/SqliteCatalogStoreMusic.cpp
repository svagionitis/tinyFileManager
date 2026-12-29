/// @file SqliteCatalogStoreMusic.cpp
/// @brief SQLite artist, album, song, and fingerprint CRUD.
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
    const bool deleted{sqlite3_changes(db_) > 0};
    if (deleted) {
        (void)clearProvenance(ProvenanceTarget::Song, id);
    }
    return deleted ? CatalogError::Ok : CatalogError::NotFound;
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


#endif // defined(TFM_HAS_SQLITE3)

} // namespace tfm::media
