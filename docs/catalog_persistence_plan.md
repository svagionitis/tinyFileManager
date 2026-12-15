# Detailed Implementation Plan: JSON Config (`config.json`) & SQLite3 Scan Catalog

> Parent roadmap: [future_features.md](future_features.md) | Storage Map fix: [storage_map_scan_sources_bugfix_plan.md](storage_map_scan_sources_bugfix_plan.md)

## 1. Objective & Architectural Constraints

1. **Unified JSON Configuration (`config.json`):** Persist configured **Data Sources** (`id`, `name`, `rootPath`, `kind`, `enabled`, `lastItemCount`) and catalog paths in a human-readable, atomic JSON configuration file (`%APPDATA%/tfm/config.json` on Windows; `~/.config/tfm/config.json` on Linux).
2. **SQLite3 Scan Results Persistence (`data/catalog.sqlite`):** Store all scanned `Files` (`ScannedEntry`), `Movies` (including `TechInfo`, genres, tags, watched, ratings), `TV Shows` (`Season`/`Episode`), and `Songs` inside a transactional **SQLite3 WAL database** (schema v4), so restarting `tfm-gui` restores the full library and **Storage Map** immediately without rescanning.

### Non-Negotiable Invariants
- **Strict Tier 1 Zero-Qt (`libs/MediaCore`):** `AppConfig` and `SqliteCatalogStore` are pure C++17 with zero Qt headers and zero `std::regex`.
- **SQL Injection Immunity:** All SQLite queries use parameterized prepared statements (`sqlite3_bind_*`) exclusively — never string-interpolated SQL.
- **ACID & Crash Safety:** SQLite runs in WAL mode (`PRAGMA journal_mode=WAL; PRAGMA foreign_keys=ON;`), wrapping per-source scan updates in `BEGIN IMMEDIATE ... COMMIT` transactions; `config.json` uses `IFileSystem::writeAtomic()` + `BackupRotator` rolling `.bak.1..5` backups.
- **Automatic SQLite3 Availability:** `third_party/sqlite3/CMakeLists.txt` supports vendored amalgamation, system/vcpkg `SQLite3`, and automatic CMake `FetchContent` fallback (`TFM_FETCH_SQLITE3=ON`) so `TFM_HAS_SQLITE3=1` works out of the box on Windows and Linux.
- **Untrusted Input Bounds:** `AppConfig::load()` parses via `JsonLite` (bounded recursion depth, max 1 MiB file cap, rejects invalid/traversal fields cleanly).
- **Schema Spec Sync:** Document `config.json` and SQLite schema v4 in `docs/protocols/catalog_schema.md` in the same change.

---

## 2. System Architecture

### On-Disk Directory Layout

```
%APPDATA%/tfm/                      (Linux: ~/.config/tfm/)
├── config.json                     (Unified JSON config: dataSources + catalogDbPath)
├── scan_settings.cfg               (existing ScanSettings)
├── media_scan_settings.cfg         (existing MediaScanSettings)
└── data/
    ├── catalog.sqlite              (SQLite3 WAL DB: scanned_files, movies, tv_shows, songs)
    ├── catalog.sqlite-wal          (SQLite3 Write-Ahead Log while active)
    └── backup/
        ├── config.json.bak.1..5    (rolling config.json backups)
        └── catalog.sqlite.bak.1..5 (optional rolling DB backups)
```

### Example `config.json`

```json
{
  "version": 1,
  "catalogDbPath": "data/catalog.sqlite",
  "dataSources": [
    {
      "id": 1,
      "name": "Movies NAS",
      "rootPath": "D:/Media/Movies",
      "kind": "movies",
      "enabled": true,
      "lastItemCount": 412
    },
    {
      "id": 2,
      "name": "Documents",
      "rootPath": "D:/Docs",
      "kind": "files",
      "enabled": true,
      "lastItemCount": 1280
    }
  ]
}
```

### ASCII Diagram: JSON Config + SQLite3 Persistence Pipeline

```
+-------------------------------------------------------------------------------+
|               JSON CONFIG + SQLITE3 SCAN CATALOG ARCHITECTURE                 |
|                                                                               |
|  [App Startup — FileManagerController]                                        |
|    1. AppConfig::load(fs, "config.json")  (migrates legacy sources.db if any) |
|    2. SqliteCatalogStore::open("data/catalog.sqlite")  (WAL + schema v4)      |
|    3. For each DataSource in config.json:                                     |
|         store.loadSourceScan(srcId, snap)                                     |
|         -> populate perSourceFiles_ / Movies_ / Shows_ / Music_               |
|    4. rebuildMergedFiles() -> instant Files, Movies, TV, Music & Storage Map  |
|         │                                                                     |
|         ▼                                                                     |
|  [User Actions]                                                               |
|    • Add / Remove Source -> BackupRotator + AppConfig::save("config.json")    |
|                             + store.upsertSource() / store.removeSourceData() |
|    • Scan All Sources    -> mergeMovies() (keep watched/tags/ratings)         |
|                             + store.replaceSourceScan() [single SQLite TX]    |
|                             + AppConfig::save("config.json") [lastItemCount]  |
|    • Bulk Edit           -> store.replaceSourceScan() [persists edits in DB]  |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Startup, Scan & Persistence Flow

```mermaid
flowchart TD
    START["tfm-gui Startup"] --> CFG["AppConfig::load(config.json)"]
    CFG --> DB["SqliteCatalogStore::open(data/catalog.sqlite)"]
    DB --> READ["loadSourceScan(srcId) per Configured Source"]
    READ --> UI["rebuildMergedFiles() -> Files + Media + Storage Map"]
    UI --> ACT{"User Action"}
    ACT -->|Add / Remove Source| SAVECFG["BackupRotator + AppConfig::save(config.json)"]
    SAVECFG --> DBSRC["upsertSource() / removeSourceData() (CASCADE)"]
    ACT -->|Scan All Sources| SCAN["Parallel Scan + MediaLibraryIndexer"]
    SCAN --> MERGE["mergeMovies() (Preserve Watched/Tags/Ratings)"]
    MERGE --> DBTX["replaceSourceScan() (BEGIN IMMEDIATE ... COMMIT)"]
    DBTX --> SAVECFG2["Update lastItemCount in config.json"]
    ACT -->|Bulk Edit| DBTX2["replaceSourceScan() in SQLite"]
```

---

## 3. Data Model & API Design

### 3.1 `third_party/sqlite3/CMakeLists.txt`
- Preserve existing vendored `sqlite3.c`/`sqlite3.h` and `find_package(SQLite3)` checks.
- Add `option(TFM_FETCH_SQLITE3 "Download SQLite3 amalgamation if missing" ON)`: when neither vendored nor system SQLite3 is found and `TFM_FETCH_SQLITE3=ON`, fetch the official SQLite3 amalgamation archive via `FetchContent` and build `tfm_sqlite3` with `SQLITE_ENABLE_FTS5=1`, `SQLITE_THREADSAFE=1`, `SQLITE_OMIT_LOAD_EXTENSION=1`, `SQLITE_DQS=0`.

### 3.2 `libs/MediaCore/AppConfig.{h,cpp}`
```cpp
struct AppConfig final {
    std::uint32_t version{1U};
    std::string catalogDbPath{"data/catalog.sqlite"};
    std::vector<ManagedDataSource> dataSources{};

    [[nodiscard]] static tfm::file::FileError load(const tfm::file::IFileSystem& fs,
                                                   std::string_view filePath,
                                                   AppConfig& outConfig);

    [[nodiscard]] static tfm::file::FileError save(tfm::file::IFileSystem& fs,
                                                   std::string_view filePath,
                                                   const AppConfig& config);
};
```
- Uses `JsonLite` (zero regex, bounded depth) for parsing and `CatalogExporter::escapeJson()` for RFC 8259 output.
- Rejects malformed JSON or files `> 1 MiB` cleanly with `FileError::IoError`.

### 3.3 SQLite3 Schema v4 (`libs/MediaCore/ICatalogStore.h`, `SqliteCatalogStore.{h,cpp}`, `MemoryCatalogStore.{h,cpp}`)

Add migration **v3 -> v4** in `SqliteCatalogStore::applyMigrations()`:
```sql
CREATE TABLE IF NOT EXISTS scanned_files (
    source_id  INTEGER NOT NULL,
    rel_path   TEXT    NOT NULL,
    size_bytes INTEGER NOT NULL DEFAULT 0,
    mtime_ms   INTEGER NOT NULL DEFAULT 0,
    is_dir     INTEGER NOT NULL DEFAULT 0,
    device_id  INTEGER NOT NULL DEFAULT 0,
    file_id    INTEGER NOT NULL DEFAULT 0,
    media_kind INTEGER NOT NULL DEFAULT 0,
    PRIMARY KEY (source_id, rel_path),
    FOREIGN KEY (source_id) REFERENCES data_sources(id) ON DELETE CASCADE
);

CREATE TABLE IF NOT EXISTS source_snapshots (
    source_id      INTEGER PRIMARY KEY,
    kind           INTEGER NOT NULL DEFAULT 0,
    saved_epoch_ms INTEGER NOT NULL DEFAULT 0,
    payload_blob   BLOB    NOT NULL,
    FOREIGN KEY (source_id) REFERENCES data_sources(id) ON DELETE CASCADE
);
```
Why store **both** relational `scanned_files` rows AND normalized `movies`/`tv_shows`/`songs` (or structured snapshot rows) in `catalog.sqlite`?
- `scanned_files` makes every scanned file immediately SQL-queryable (`SELECT * FROM scanned_files WHERE source_id = ?`, size aggregations, extension queries, external SQLite browser inspection!).
- `movies`, `tv_shows`, `episodes`, `songs` (plus `source_snapshots` for rich nested `TechInfo` / `Season` / `RatingEntry` fidelity) preserve 100% of scanned metadata and bulk edits inside a single ACID SQLite transaction per source.
- `ON DELETE CASCADE` on `data_sources(id)` guarantees removing a source atomically purges all of its scan records in SQLite with zero orphan rows.

New `ICatalogStore` methods (implemented in both `SqliteCatalogStore` and `MemoryCatalogStore`):
- `[[nodiscard]] virtual CatalogError replaceSourceScan(const SourceCatalogSnapshot& snap);`
- `[[nodiscard]] virtual CatalogError loadSourceScan(MediaId sourceId, SourceCatalogSnapshot& outSnap) const;`
- `[[nodiscard]] virtual CatalogError removeSourceData(MediaId sourceId);`

### 3.4 `FileManagerController.{h,cpp}` & `DataSourcesDialog.cpp`
- Replace `sources.db` + loose `.tfmsnap` files in `FileManagerController` with:
  - `config.json` (`AppConfig::load`/`save` + `BackupRotator::rotate`)
  - `SqliteCatalogStore` opened on `<configDir>/<catalogDbPath>` (e.g. `%APPDATA%/tfm/data/catalog.sqlite`) when using `LocalFileSystem`, with `setConfigDir()` override for isolated tests and `MemoryCatalogStore` fallback for pure in-memory `MockFileSystem` tests.
- Display both `Config: <config.json>` and `Catalog DB: <catalog.sqlite>` in `DataSourcesDialog`.

---

## 4. Step-by-Step Implementation Plan

### Step 1: Enable SQLite3 Amalgamation in CMake & Verify `TFM_HAS_SQLITE3=1`
- **Files:** `third_party/sqlite3/CMakeLists.txt`
- **Verify:** Reconfigure CMake, confirm `TFM_HAS_SQLITE3=ON`, build `MediaCore` and `TestMediaCore`, and confirm existing `TestCatalogStore` SQLite tests run and pass.

### Step 2: Implement `AppConfig` (`config.json`) & SQLite3 Schema v4 (`SqliteCatalogStore`)
- **Files:**
  - `libs/MediaCore/AppConfig.{h,cpp}` (registered in `libs/MediaCore/CMakeLists.txt`)
  - `libs/MediaCore/ICatalogStore.h`, `MemoryCatalogStore.{h,cpp}`, `SqliteCatalogStore.{h,cpp}`
  - `docs/protocols/catalog_schema.md` (document `config.json` + SQLite schema v4)
  - `tests/MediaCoreTests/TestAppConfigAndSqliteScan.cpp` (registered in `tests/MediaCoreTests/CMakeLists.txt`)
- **Verify:**
  - `AppConfig` round-trip JSON test, malformed/oversized JSON rejection, unknown-field forward compatibility, rolling backup rotation.
  - `SqliteCatalogStore` real on-disk `.sqlite` test: `replaceSourceScan()` -> close DB -> reopen DB -> `loadSourceScan()` restores `scanned_files`, `movies` (with `TechInfo`, watched, tags, ratings), `tv_shows`, and `songs`; `removeSourceData()` cascades and removes all rows cleanly; SQL injection characters (`'; DROP TABLE scanned_files; --`) in paths/titles handled safely via bound parameters.

### Step 3: Wire `AppConfig` (`config.json`) & `SqliteCatalogStore` into `FileManagerController` & `DataSourcesDialog`
- **Files:**
  - `libs/FileManagerQt/FileManagerController.{h,cpp}`
  - `apps/gui-qt/DataSourcesDialog.cpp`
- **Verify:**
  - Update `TestFileManagerQt` restart simulation to test **real on-disk `config.json` + `catalog.sqlite`** (using `LocalFileSystem` on a temp dir) AND `MockFileSystem` in-memory tests: verify Session 2 restores Data Sources from `config.json` and Files/Movies/Bulk Edits/Storage Map from `catalog.sqlite` with zero rescan.

### Step 4: Full Verification & Compliance Gate
- **Checks:**
  - Clear `FileManagerQt.dir`, `GuiQtCore.dir`, and `TestFileManagerQt.dir` before rebuilding.
  - Full `RelWithDebInfo` build (0 warnings under `/W4`).
  - Full CTest suite (100% pass, including `TestCatalogStore`, `TestAppConfigAndSqliteScan`, `TestFileManagerQt`).
  - All 4 static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`).

---

## 5. Risk & Edge-Case Matrix

| Edge Case | Mitigation | Test Coverage |
| :--- | :--- | :--- |
| SQLite3 not installed on Windows/Linux host | `FetchContent` fallback downloads official public-domain SQLite3 amalgamation | CMake configure + `TestCatalogStore` |
| SQL injection in filenames/titles (`'; DROP TABLE ...`) | Parameterized `sqlite3_bind_*` prepared statements exclusively | `TestAppConfigAndSqliteScan` SQLi test |
| Crash mid-scan leaves half-written source data | `replaceSourceScan()` wrapped in `BEGIN IMMEDIATE ... COMMIT` WAL transaction | `TestAppConfigAndSqliteScan` transaction test |
| Malformed / hand-edited `config.json` | `JsonLite` rejects cleanly without crashing; `.bak.1..5` backups preserved | `TestAppConfigAndSqliteScan` malformed JSON test |
| Legacy `sources.db` present from prior build | One-time auto-import into `config.json` if `config.json` is absent | `TestAppConfigAndSqliteScan` migration test |
| Removing a Data Source | Removes from `config.json` + `removeSourceData()` cascades in SQLite | `TestFileManagerQt` restart persistence test |
| Existing `MockFileSystem` tests without real disk paths | `FileManagerController` uses `:memory:` SQLite when `catalogDbPath` is virtual | All existing `TestFileManagerQt` tests |
