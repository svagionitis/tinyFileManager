/// @file SqliteCatalogStoreMedia.cpp
/// @brief SQLite movie, movie set, TV, episode, and file CRUD.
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

CatalogError SqliteCatalogStore::upsertMovie(Movie& movie) {
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    const char* const sql{
        movie.id.isValid()
            ? "INSERT OR REPLACE INTO movies(id, source_id, title, original_title, plot, year, runtime_sec, watched, set_id) "
              "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9);"
            : "INSERT INTO movies(source_id, title, original_title, plot, year, runtime_sec, watched, set_id) "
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
        "SELECT id, source_id, title, original_title, plot, year, runtime_sec, watched, set_id "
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
    const sqlite3_int64 rt{sqlite3_column_int64(stmt.get(), 6)};
    if (rt > 0 && static_cast<std::uint64_t>(rt) <= RuntimeSeconds::kMaxSeconds) {
        outMovie.runtime = RuntimeSeconds::create(static_cast<std::uint32_t>(rt));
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
    if (sqlite3_exec(db_, "BEGIN IMMEDIATE;", nullptr, nullptr, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    if (sqlite3_prepare_v2(db_, "DELETE FROM movies WHERE id = ?1;", -1, &raw, nullptr) != SQLITE_OK) {
        (void)sqlite3_exec(db_, "ROLLBACK;", nullptr, nullptr, nullptr);
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(id.value()));
    if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
        (void)sqlite3_exec(db_, "ROLLBACK;", nullptr, nullptr, nullptr);
        return CatalogError::IoError;
    }
    const bool deleted{sqlite3_changes(db_) > 0};
    if (deleted) {
        (void)clearProvenance(ProvenanceTarget::Movie, id);
    }
    if (sqlite3_exec(db_, "COMMIT;", nullptr, nullptr, nullptr) != SQLITE_OK) {
        (void)sqlite3_exec(db_, "ROLLBACK;", nullptr, nullptr, nullptr);
        return CatalogError::IoError;
    }
    return deleted ? CatalogError::Ok : CatalogError::NotFound;
}

namespace {

[[nodiscard]] bool isValidProvField(std::string_view text) noexcept {
    constexpr std::size_t kMaxLen{64U};
    return !text.empty() && (text.size() <= kMaxLen) && (text.find('\0') == std::string_view::npos);
}

[[nodiscard]] bool validateProvMapSql(const FieldProvenanceMap& prov) noexcept {
    if (prov.size() > kMaxProvenanceEntries) {
        return false;
    }
    for (const auto& kv : prov) {
        if (!isValidProvField(kv.first) || !isValidProvField(kv.second.providerId)) {
            return false;
        }
    }
    return true;
}

} // namespace

CatalogError SqliteCatalogStore::loadProvenance(ProvenanceTarget target,
                                                MediaId entityId,
                                                FieldProvenanceMap& outProv) const {
    outProv.clear();
    if (!entityId.isValid()) {
        return CatalogError::ConstraintViolation;
    }
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    const char* const sql{
        "SELECT field_key, provider_id, updated_at_ms, is_manual_edit "
        "FROM field_provenance WHERE media_kind = ?1 AND entity_id = ?2;"};
    if (sqlite3_prepare_v2(db_, sql, -1, &raw, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    sqlite3_bind_int(stmt.get(), 1, static_cast<int>(target));
    sqlite3_bind_int64(stmt.get(), 2, static_cast<sqlite3_int64>(entityId.value()));
    while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
        std::string key{colText(stmt.get(), 0)};
        FieldOrigin origin{};
        origin.providerId = colText(stmt.get(), 1);
        origin.updatedAtMs = static_cast<std::int64_t>(sqlite3_column_int64(stmt.get(), 2));
        origin.isManualEdit = (sqlite3_column_int(stmt.get(), 3) != 0);
        if (outProv.size() < kMaxProvenanceEntries) {
            outProv[std::move(key)] = std::move(origin);
        }
    }
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::saveProvenance(ProvenanceTarget target,
                                                MediaId entityId,
                                                const FieldProvenanceMap& prov) {
    if (!entityId.isValid() || !validateProvMapSql(prov)) {
        return CatalogError::ConstraintViolation;
    }
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    if (sqlite3_exec(db_, "BEGIN IMMEDIATE;", nullptr, nullptr, nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* delRaw{nullptr};
    if (sqlite3_prepare_v2(db_,
                           "DELETE FROM field_provenance WHERE media_kind = ?1 AND entity_id = ?2;",
                           -1,
                           &delRaw,
                           nullptr) != SQLITE_OK) {
        (void)sqlite3_exec(db_, "ROLLBACK;", nullptr, nullptr, nullptr);
        return CatalogError::IoError;
    }
    const StmtGuard delStmt{delRaw};
    sqlite3_bind_int(delStmt.get(), 1, static_cast<int>(target));
    sqlite3_bind_int64(delStmt.get(), 2, static_cast<sqlite3_int64>(entityId.value()));
    if (sqlite3_step(delStmt.get()) != SQLITE_DONE) {
        (void)sqlite3_exec(db_, "ROLLBACK;", nullptr, nullptr, nullptr);
        return CatalogError::IoError;
    }

    if (!prov.empty()) {
        sqlite3_stmt* insRaw{nullptr};
        const char* const insSql{
            "INSERT INTO field_provenance "
            "(media_kind, entity_id, field_key, provider_id, updated_at_ms, is_manual_edit) "
            "VALUES (?1, ?2, ?3, ?4, ?5, ?6);"};
        if (sqlite3_prepare_v2(db_, insSql, -1, &insRaw, nullptr) != SQLITE_OK) {
            (void)sqlite3_exec(db_, "ROLLBACK;", nullptr, nullptr, nullptr);
            return CatalogError::IoError;
        }
        const StmtGuard insStmt{insRaw};
        for (const auto& kv : prov) {
            sqlite3_reset(insStmt.get());
            sqlite3_clear_bindings(insStmt.get());
            sqlite3_bind_int(insStmt.get(), 1, static_cast<int>(target));
            sqlite3_bind_int64(insStmt.get(), 2, static_cast<sqlite3_int64>(entityId.value()));
            sqlite3_bind_text(insStmt.get(), 3, kv.first.c_str(), static_cast<int>(kv.first.size()),
                              SQLITE_TRANSIENT);
            sqlite3_bind_text(insStmt.get(), 4, kv.second.providerId.c_str(),
                              static_cast<int>(kv.second.providerId.size()), SQLITE_TRANSIENT);
            sqlite3_bind_int64(insStmt.get(), 5, static_cast<sqlite3_int64>(kv.second.updatedAtMs));
            sqlite3_bind_int(insStmt.get(), 6, kv.second.isManualEdit ? 1 : 0);
            if (sqlite3_step(insStmt.get()) != SQLITE_DONE) {
                (void)sqlite3_exec(db_, "ROLLBACK;", nullptr, nullptr, nullptr);
                return CatalogError::IoError;
            }
        }
    }

    if (sqlite3_exec(db_, "COMMIT;", nullptr, nullptr, nullptr) != SQLITE_OK) {
        (void)sqlite3_exec(db_, "ROLLBACK;", nullptr, nullptr, nullptr);
        return CatalogError::IoError;
    }
    return CatalogError::Ok;
}

CatalogError SqliteCatalogStore::clearProvenance(ProvenanceTarget target, MediaId entityId) {
    if (!entityId.isValid()) {
        return CatalogError::ConstraintViolation;
    }
    if (db_ == nullptr) {
        return CatalogError::IoError;
    }
    sqlite3_stmt* raw{nullptr};
    if (sqlite3_prepare_v2(db_,
                           "DELETE FROM field_provenance WHERE media_kind = ?1 AND entity_id = ?2;",
                           -1,
                           &raw,
                           nullptr) != SQLITE_OK) {
        return CatalogError::IoError;
    }
    const StmtGuard stmt{raw};
    sqlite3_bind_int(stmt.get(), 1, static_cast<int>(target));
    sqlite3_bind_int64(stmt.get(), 2, static_cast<sqlite3_int64>(entityId.value()));
    if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
        return CatalogError::IoError;
    }
    return CatalogError::Ok;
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


#endif // defined(TFM_HAS_SQLITE3)

} // namespace tfm::media
