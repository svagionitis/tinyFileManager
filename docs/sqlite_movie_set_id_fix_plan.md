# Implementation Plan: Bind/Read `movies.set_id` in `SqliteCatalogStore` (Bug #2)

> Related docs: [codebase_architecture_review.md](codebase_architecture_review.md) | [movie_sets_module_plan.md](movie_sets_module_plan.md) | [protocols/catalog_schema.md](protocols/catalog_schema.md)

## 1. Problem Statement

SQLite schema migration **v5** ([SqliteCatalogStore.cpp](../libs/MediaCore/SqliteCatalogStore.cpp#L193-L210)) adds a nullable `set_id INTEGER` column to `movies`, and `removeMovieSet()` executes `UPDATE movies SET set_id = NULL WHERE set_id = ?1;`.

However:
- `SqliteCatalogStore::upsertMovie()` ([SqliteCatalogStore.cpp](../libs/MediaCore/SqliteCatalogStore.cpp#L272-L307)) neither includes `set_id` in its `INSERT` / `INSERT OR REPLACE` column list nor binds `movie.setId`.
- `SqliteCatalogStore::findMovie()` ([SqliteCatalogStore.cpp](../libs/MediaCore/SqliteCatalogStore.cpp#L309-L339)) neither selects `set_id` nor populates `outMovie.setId`.
- As a result, `Movie::setId` associations are silently dropped on every SQLite round-trip (`searchMovies()` delegates to `findMovie()`, so fixing `findMovie()` fixes both).

---

## 2. Target Changes

### 2.1 `SqliteCatalogStore::upsertMovie()`

Add `set_id` to both SQL statements:

- With valid `movie.id`:
  ```sql
  INSERT OR REPLACE INTO movies(id, source_id, title, original_title, plot, year, runtime, watched, set_id)
  VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9);
  ```
- Without valid `movie.id`:
  ```sql
  INSERT INTO movies(source_id, title, original_title, plot, year, runtime, watched, set_id)
  VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8);
  ```
- Bind `set_id`:
  ```cpp
  if (movie.setId.isValid()) {
      sqlite3_bind_int64(stmt.get(), idx, static_cast<sqlite3_int64>(movie.setId.value()));
  } else {
      sqlite3_bind_null(stmt.get(), idx);
  }
  ```

### 2.2 `SqliteCatalogStore::findMovie()`

- Select column 8:
  ```sql
  SELECT id, source_id, title, original_title, plot, year, runtime, watched, set_id
  FROM movies WHERE id = ?1;
  ```
- Read safely (preserving invalid `MediaId{}` when `SQL NULL` or `<= 0`):
  ```cpp
  if (sqlite3_column_type(stmt.get(), 8) != SQLITE_NULL) {
      const sqlite3_int64 rawSetId{sqlite3_column_int64(stmt.get(), 8)};
      if (rawSetId > 0) {
          outMovie.setId = MediaId{static_cast<std::uint64_t>(rawSetId)};
      }
  }
  ```

### 2.3 Fresh-Schema Consistency

No schema version bump is required because v5 already creates `movies.set_id` via the idempotent `PRAGMA table_info(movies)` + `ALTER TABLE` check.

---

## 3. Verification Gates & Edge-Case Tests

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Update `upsertMovie()` and `findMovie()` in `libs/MediaCore/SqliteCatalogStore.cpp` | `MediaCore` compiles cleanly with 0 warnings |
| **2** | Extend `runCatalogMovieSetSuite()` in `tests/MediaCoreTests/TestMovieSets.cpp` | Assert `stillThere.setId == matrix.id` **before** `removeMovieSet()`, and `!stillThere.setId.isValid()` **after** `removeMovieSet()`, on both `MemoryCatalogStore` and `SqliteCatalogStore` |
| **3** | Mark Bug #2 *Fixed* in [codebase_architecture_review.md](codebase_architecture_review.md) | `TestMediaCore` passes 100% + static checks pass |

### Edge Cases Covered
1. Inserting a movie with **invalid** `Movie::setId` stores SQL `NULL` and reads back `!outMovie.setId.isValid()`.
2. Inserting a movie with a **valid** `Movie::setId` round-trips exact `MediaId` via both `findMovie()` and `searchMovies()`.
3. Updating a movie to clear `setId` writes `NULL` cleanly.
4. `removeMovieSet(id)` clears `movies.set_id` to `NULL` while preserving the movie row itself.
