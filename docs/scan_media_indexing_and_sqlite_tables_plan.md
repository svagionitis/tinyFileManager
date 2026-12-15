# Detailed Implementation Plan: Updating Movies, TV Shows, & Songs During Scan (UI + SQLite)

> Related plans: [catalog_persistence_plan.md](catalog_persistence_plan.md) | Schema spec: [catalog_schema.md](protocols/catalog_schema.md)

## 1. Root Cause Analysis

During **Scan All Sources**, `Movies`, `TV Shows`, and `Songs` are not updated in two places:

1. **UI / Controller (`FileManagerController::scanAllSources()`):**
   - `DataSourcesDialog` defaults new folders to kind `Files` (`DataSourceKind::GenericFiles`).
   - `scanAllSources()` only runs `MediaLibraryIndexer` for sources explicitly tagged `Movies`, `TvShows`, or `Music` — **`GenericFiles` sources skip media indexing completely**, leaving the `Movies`, `TV Shows`, and `Music` tabs empty even when the folder contains videos, episodes, and audio files.
   - `MusicRow` conversion during scan drops `genres`, `tags`, and `rating`, and incremental merge only exists for `Movies` (not `TvShows` or `Songs`).
2. **SQLite Database (`SqliteCatalogStore::replaceSourceScan()`):**
   - `replaceSourceScan()` currently writes `scanned_files` and `source_snapshots` (BLOB), **but never inserts into the relational `movies`, `tv_shows`, `episodes`, `songs`, `movies_fts`, or `songs_fts` tables**.
   - As a result, inspecting `catalog.sqlite` or running `searchMovies()` / `searchSongs()` shows 0 rows in the media tables after a scan.

---

## 2. System Architecture

### ASCII Diagram: Unified Scan -> Auto-Index -> Relational SQLite Pipeline

```
+-------------------------------------------------------------------------------+
|               SCAN -> MEDIA INDEXING -> RELATIONAL SQLITE + UI                |
|                                                                               |
|  FileManagerController::scanAllSources()                                      |
|       │                                                                       |
|       ▼  1. FileScanner::scanWithSettings() -> vector<ScannedEntry>           |
|       │                                                                       |
|       ▼  2. MediaLibraryIndexer                                               |
|          • Movies  -> indexMovies()                                           |
|          • TvShows -> indexTvShows()                                          |
|          • Music   -> indexMusic()                                            |
|          • GenericFiles -> indexAuto() (splits Episode videos -> TvShows,     |
|                            other videos -> Movies, audio -> Music)            |
|       │                                                                       |
|       ▼  3. Incremental Merge (Preserve Watched, Tags, Genres, Ratings)       |
|          • CatalogSnapshotCodec::mergeMovies() / mergeShows() / mergeSongs()  |
|       │                                                                       |
|       ▼  4. Atomic SQLite WAL Transaction (replaceSourceScan)                 |
|          • scanned_files    (all ScannedEntry rows)                           |
|          • movies + movies_fts                                                |
|          • tv_shows + episodes                                                |
|          • songs + songs_fts                                                  |
|          • source_snapshots (full TechInfo / RatingEntry fidelity)            |
|       │                                                                       |
|       ▼  5. rebuildMergedFiles() -> Updates Files, Movies, TV, Music, Map     |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Auto-Indexing & Transactional SQLite Update Flow

```mermaid
flowchart TD
    SCAN["FileScanner::scanWithSettings()"] --> KIND{"DataSourceKind"}
    KIND -->|Movies| IM["indexMovies()"]
    KIND -->|TvShows| IT["indexTvShows()"]
    KIND -->|Music| IU["indexMusic()"]
    KIND -->|GenericFiles| AUTO["MediaLibraryIndexer::indexAuto()"]
    AUTO -->|SxxExx videos| IT
    AUTO -->|Other videos| IM
    AUTO -->|Audio files| IU
    IM & IT & IU --> MERGE["mergeMovies() / mergeShows() / mergeSongs()"]
    MERGE --> TX["SqliteCatalogStore::replaceSourceScan() (BEGIN IMMEDIATE ... COMMIT)"]
    TX --> T1["scanned_files + source_snapshots"]
    TX --> T2["movies + movies_fts"]
    TX --> T3["tv_shows + episodes"]
    TX --> T4["songs + songs_fts"]
    T1 & T2 & T3 & T4 --> UI["rebuildMergedFiles() -> Refresh All Tabs & Storage Map"]
```

---

## 3. Data Model & API Design

### 3.1 `libs/MediaCore/MediaLibraryIndexer.{h,cpp}`
Add `AutoIndexResult` and `indexAuto()`:
```cpp
struct AutoIndexResult final {
    std::vector<Movie> movies{};
    std::vector<TvShow> shows{};
    std::vector<Song> songs{};
};

[[nodiscard]] static AutoIndexResult indexAuto(
    const tfm::file::IFileSystem& fs,
    MediaId sourceId,
    std::string_view rootDir,
    const std::vector<tfm::file::ScannedEntry>& entries,
    const MediaScanSettings& settings = MediaScanSettings{});
```
Partitioning rules (deterministic, zero `std::regex`):
- Video files where `FileClassifier::parseEpisodeTag(fileName)` succeeds -> TV Show bucket (plus sidecars in the same directory).
- Remaining video files -> Movie bucket (plus sidecars in the same directory).
- `MediaFileKind::Audio` files -> Music bucket (`indexMusic()`).

### 3.2 `libs/MediaCore/CatalogSnapshotCodec.{h,cpp}`
Add `mergeShows(prior, scanned)` and `mergeSongs(prior, scanned)` alongside `mergeMovies()` so rescans preserve:
- `TvShow`: `genres`, `tags`, `ratings`, and per-episode `watched`/`rating` keyed by `(seasonNumber, episodeNumber)`.
- `Song`: `playCount`, `genres`, `tags`, and `rating` keyed by `file.relativePath` (or `artist|album|title`).

### 3.3 `libs/MediaCore/SqliteCatalogStore.cpp`
Inside `SqliteCatalogStore::replaceSourceScan(snap)` (within the existing `BEGIN IMMEDIATE ... COMMIT` WAL transaction):
1. `DELETE FROM movies WHERE source_id = ?1;`
2. `DELETE FROM tv_shows WHERE source_id = ?1;` (cascades to `episodes` via `ON DELETE CASCADE`)
3. `DELETE FROM songs WHERE source_id = ?1;`
4. Insert every `Movie` in `snap.movies` into `movies(source_id, title, original_title, plot, year, runtime, watched)`.
5. Insert every `TvShow` in `snap.shows` into `tv_shows(source_id, title, plot, status)` and every `Episode` in its `seasons` into `episodes(show_id, season_num, episode_num, title, aired, plot)`.
6. Insert every `Song` in `snap.songs` into `songs(source_id, artist_id, album_id, title, artist_name, album_title, track_num, disc_num, year, duration_sec)`.
7. Rebuild FTS5 indexes (`movies_fts`, `songs_fts`) once at the end of the transaction.
8. In `removeSourceData(sourceId)`, also delete from `movies`, `tv_shows` (cascades `episodes`), and `songs` for `source_id` before deleting from `data_sources`.

### 3.4 `libs/FileManagerQt/FileManagerController.cpp`
- In `scanAllSources()`:
  - Handle `DataSourceKind::GenericFiles` via `MediaLibraryIndexer::indexAuto(...)`.
  - Copy `genres`, `tags`, and `rating` into `MusicRow`.
  - Run `mergeMovies()`, `mergeShows()`, and `mergeSongs()` before storing in `perSourceMovies_`, `perSourceShows_`, and `perSourceMusic_`.
  - Store all three maps for `GenericFiles` sources as well as dedicated sources, then `rebuildMergedFiles()` + `saveSourceSnapshot(srcId)` + `saveSources()`.

---

## 4. Step-by-Step Implementation Plan

### Step 1: `MediaLibraryIndexer::indexAuto()` & `mergeShows()` / `mergeSongs()`
- **Files:**
  - `libs/MediaCore/MediaLibraryIndexer.{h,cpp}`
  - `libs/MediaCore/CatalogSnapshotCodec.{h,cpp}`
  - `tests/MediaCoreTests/TestMediaLibraryIndexer.cpp`, `TestCatalogSnapshot.cpp`
- **Verify:**
  - Mixed folder with `Dune (2021).mkv`, `Andor S01E01.mkv`, and `Hans Zimmer/Dune/01 - Dream.mp3` indexes 1 Movie, 1 TvShow (1 Episode), and 1 Song.
  - `mergeShows()` preserves episode watched state and show tags; `mergeSongs()` preserves song rating and tags.

### Step 2: Populate Relational SQLite Tables in `SqliteCatalogStore::replaceSourceScan()`
- **Files:**
  - `libs/MediaCore/SqliteCatalogStore.cpp`
  - `docs/protocols/catalog_schema.md`
  - `tests/MediaCoreTests/TestAppConfigAndSqliteScan.cpp`
- **Verify:**
  - After `replaceSourceScan()`, `searchMovies()`, `searchSongs()`, and direct SQL `SELECT COUNT(*)` on `movies`, `tv_shows`, `episodes`, and `songs` return exact scanned counts; `removeSourceData()` deletes all of them cleanly.

### Step 3: Wire `indexAuto()` & Full Media Updates in `FileManagerController`
- **Files:**
  - `libs/FileManagerQt/FileManagerController.cpp`
  - `tests/FileManagerQtTests/TestFileManagerQt.cpp`
- **Verify:**
  - Adding a `GenericFiles` source with a movie, TV episode, and audio track and running `scanAllSources()` updates `Files`, `Movies`, `TV Shows`, `Music`, `Storage Map`, AND populates relational `movies`, `tv_shows`, `episodes`, `songs` tables in `catalog.sqlite`.

### Step 4: Full Verification & Compliance Gate
- **Checks:**
  - Full `RelWithDebInfo` build (including `tfm-gui.exe`, 0 warnings under `/W4`).
  - Full CTest suite (100% pass).
  - All 4 static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`).

---

## 5. Risk & Edge-Case Matrix

| Edge Case | Mitigation | Test Coverage |
| :--- | :--- | :--- |
| `GenericFiles` source contains only documents (no video/audio) | `indexAuto()` returns empty `movies`/`shows`/`songs` cleanly | `TestMediaLibraryIndexer` |
| Folder has both `Show S01E01.mkv` and `Movie (2021).mkv` | `parseEpisodeTag()` separates episodes from movies deterministically | `TestMediaLibraryIndexer` |
| Dedicated `Movies` source contains a video named `S01E01` | Dedicated kind uses `indexMovies()` directly (preserves existing behavior) | Existing `TestMediaLibraryIndexer` |
| SQLite `replaceSourceScan()` fails mid-insert | Wrapped in `BEGIN IMMEDIATE ... COMMIT` with `ROLLBACK` on any error | `TestAppConfigAndSqliteScan` |
| Removing a source leaves orphan rows in `movies`/`tv_shows`/`songs` | `removeSourceData()` deletes by `source_id` + cascades `episodes` | `TestAppConfigAndSqliteScan` |
| Rescanning overwrites user-edited TV episode watched flags or Song ratings | `mergeShows()` / `mergeSongs()` preserve user edits on matching items | `TestCatalogSnapshot` |
