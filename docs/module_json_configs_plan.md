# Modular JSON Configuration Files (`files.json`, `movies.json`, `tvShows.json`, `music.json`)

## 1. tinyMediaManager Reference Analysis

In **tinyMediaManager** (`org.tinymediamanager.core`), configuration is split by domain module:

| tinyMediaManager File | Java Class | Responsibilities |
| :--- | :--- | :--- |
| `data/tmm.json` | `Settings` (extends `AbstractSettings`) | Global app settings (UI, language, external tools, general database path). |
| `data/movies.json` | `MovieSettings` (extends `AbstractSettings`) | Movie data sources (`movieDataSource`), preferred/artwork/trailer/subtitle scrapers, NFO format & filenames (`nfoFilenames`), renamer templates (`renamerPathname`, `renamerFilename`), bad/clean words, stacking/disc detection. |
| `data/tvShows.json` | `TvShowSettings` (extends `AbstractSettings`) | TV show data sources (`tvShowDataSource`), preferred/artwork/subtitle scrapers, NFO format & filenames, renamer templates (`renamerPathname`, `renamerSeasonFoldername`, `renamerFilename`), specials & episode rules. |

Key invariants preserved here:
1. Each module owns its own UTF-8 JSON file on disk — no duplicated `dataSources[]` in global `config.json`.
2. Unknown JSON fields are ignored during deserialization for forward compatibility.
3. Missing or corrupt JSON files never crash startup: corrupt files are rotated to `data/backup/` and reset to clean defaults with a warning flag.
4. Writes are atomic via `IFileSystem::writeAtomic()` with rolling backups (`BackupRotator`).

No legacy `.cfg` (`scan_settings.cfg`, `media_scan_settings.cfg`) or `sources.db` migration/compatibility layer is included.

---

## 2. Target Architecture for `tinyFileManager`

All five JSON configuration files live under `PlatformPaths::configDir()`, while Tier 1 (`MediaCore`) remains pure C++17 / zero-Qt.

### On-Disk Layout (`PlatformPaths::configDir()`)

```text
<configDir>/
  config.json                 # Global AppConfig (version, catalogDbPath, UI & external tool paths)
  files.json                  # FilesConfig (GenericFiles sources, ScanSettings, renamer, autoIndexMedia)
  movies.json                 # MoviesConfig (Movies sources, scrapers, NFO, renamer, artwork/subs/trailers, grouping)
  tvShows.json                # TvShowsConfig (TvShows sources, scrapers, NFO, show/season/episode renamer, grouping)
  music.json                  # MusicConfig (Music sources, scrapers, layout mode, renamer, cover/sidecar rules)
  data/
    catalog.sqlite            # SQLite3 WAL scan catalog & FTS5 tables
    backup/
      config.json.bak.1..5
      files.json.bak.1..5
      movies.json.bak.1..5
      tvShows.json.bak.1..5
      music.json.bak.1..5
```

### ASCII Architecture Diagram

```text
+-------------------------------------------------------------------------------+
|                     MODULAR JSON CONFIGURATION ARCHITECTURE                   |
|                                                                               |
|  [Tier 3: tfm-gui / tfm-cli / tfm-tui]                                        |
|        |                                                                      |
|        v                                                                      |
|  [Tier 2: FileManagerController (FileManagerQt)]                              |
|        |  owns ModuleConfigBundle & DataSourceRegistry                        |
|        v                                                                      |
|  [Tier 1: MediaCore (Zero Qt)]                                                |
|   +------------------------------------------------------------------------+  |
|   | ModuleConfigStore (loadAll / saveAll / saveModule / corrupt recovery)  |  |
|   +----+------------+-------------+--------------+-------------+-----------+  |
|        |            |             |              |             |              |
|        v            v             v              v             v              |
|    AppConfig   FilesConfig   MoviesConfig   TvShowsConfig  MusicConfig        |
|   config.json   files.json    movies.json    tvShows.json   music.json        |
|        |            |             |              |             |              |
|        +------------+-------------+--------------+-------------+              |
|                                   |                                           |
|                                   v                                           |
|                     ConfigJson (bounded reader/writer,                        |
|                      depth<=16, size<=1MiB, zero std::regex)                  |
|                                   |                                           |
|                                   v                                           |
|                     IFileSystem::writeAtomic() + BackupRotator                |
+-------------------------------------------------------------------------------+
```

### Mermaid Architecture Diagram

```mermaid
flowchart TD
    UI["tfm-gui / tfm-cli / tfm-tui"] --> CTRL["FileManagerController"]
    CTRL --> STORE["ModuleConfigStore (MediaCore)"]
    STORE --> APP["AppConfig (config.json)"]
    STORE --> FILES["FilesConfig (files.json)"]
    STORE --> MOV["MoviesConfig (movies.json)"]
    STORE --> TV["TvShowsConfig (tvShows.json)"]
    STORE --> MUS["MusicConfig (music.json)"]
    APP & FILES & MOV & TV & MUS --> JSON["ConfigJson (Bounded Reader/Writer)"]
    JSON --> FS["IFileSystem::writeAtomic + BackupRotator"]
```

---

## 3. JSON Schemas & Domain Fields

Every JSON config enforces:
- `version` (`std::uint32_t`, currently `1U`)
- `kMaxConfigBytes = 1 MiB`, `kMaxJsonDepth = 16U`, `kMaxArrayItems = 4096U`
- Unknown keys skipped safely via `ConfigJson::skipValue()`
- Zero `std::regex`; strict ASCII case-insensitive enum parsing (`AsciiUtils`)

### 3.1 `config.json` (`AppConfig`)
- `version`: `1`
- `catalogDbPath`: `"data/catalog.sqlite"`
- `language`: `"en"`
- `uiTheme`: `"system"`
- `ffmpegPath`: `""`
- `gstreamerPath`: `""`
- `whisperPath`: `""`

### 3.2 `files.json` (`FilesConfig`)
- `version`: `1`
- `dataSources[]`: `ManagedDataSource` entries for `DataSourceKind::GenericFiles`
- `autoIndexMedia`: `true` (controls whether `GenericFiles` scans run `MediaLibraryIndexer::indexAuto()`)
- `renamerTemplate`: `"${name}"`
- `scan`: all `tfm::file::ScanSettings` fields:
  - `concurrencyMode` (`"auto"` | `"fixed"`), `fixedParallelOps`, `ssdParallelOps`, `hddParallelOps`, `networkParallelOps`, `unknownParallelOps`, `deviceOverrides` (object `deviceId -> uint32`)
  - `compareVariant` (`"time_size"` | `"size"` | `"content"`), `exactCompareStrategy` (`"byte"` | `"hash"`), `mtimeToleranceMs`
  - `symlinkPolicy` (`"skip"` | `"follow"`), `maxDepth`, `includeHidden`
  - `ignoreGlobs[]`, `ignoreMarkerFiles[]`, `excludeFolderNames[]`

### 3.3 `movies.json` (`MoviesConfig`)
- `version`: `1`
- `dataSources[]`: `ManagedDataSource` entries for `DataSourceKind::Movies`
- `scrape`: unified `ScrapeSettings` object (replaces flat `preferredScraper` / `fallbackScrapers` / `artworkScrapers` / `subtitleScrapers` / `subtitleLanguages` / `autoDownloadSubtitles`; defaults: `"tmdb"`, `["omdb", "imdb", "wikidata"]`, `["tmdb", "fanart"]`, `["opensubtitles"]`, `subtitleLanguages: ["en"]`, `autoDownloadSubtitles: false`). Target schema and plan: [module_configs_scrape_settings_plan.md](module_configs_scrape_settings_plan.md).
- `nfo`: `format` (`"kodi"`), `filename` (`"<stem>.nfo"`), `parseOnScan` (`true`)
- `renamer`: `folderPattern` (`"${title} (${year})"`), `filePattern` (`"${title} (${year})"`)
- `artwork`: `posterTemplate` (`"poster.jpg"`), `fanartTemplate` (`"fanart.jpg"`), `trailerTemplate` (`"${stem}-trailer.strm"`)
- `scanner`: `minVideoSizeBytes` (`0`), `enableStacking` (`true`), `detectDiscFolders` (`true`), `ignoreSamples` (`true`), `probeMediaOnScan` (`false`), `extrasFolderNames[]`, `trailerFolderNames[]`, `subtitleFolderNames[]`, `artworkFolderNames[]`, `cleanTitleTokens[]`

### 3.4 `tvShows.json` (`TvShowsConfig`)
- `version`: `1`
- `dataSources[]`: `ManagedDataSource` entries for `DataSourceKind::TvShows`
- `scrape`: unified `ScrapeSettings` object (replaces flat scraper/subtitle keys; defaults: `"tvdb"`, `["tmdb", "nextepisode"]`, `["tvdb", "fanart", "tmdb"]`, `["opensubtitles"]`, `subtitleLanguages: ["en"]`, `autoDownloadSubtitles: false`). Target schema and plan: [module_configs_scrape_settings_plan.md](module_configs_scrape_settings_plan.md).
- `nfo`: `format` (`"kodi"`), `showFilename` (`"tvshow.nfo"`), `episodeFilename` (`"<stem>.nfo"`), `parseOnScan` (`true`)
- `renamer`: `showFolderPattern` (`"${showTitle} (${year})"`), `seasonFolderPattern` (`"Season ${season02}"`), `episodeFilePattern` (`"${showTitle} - S${season02}E${episode02} - ${episodeTitle}"`), `specialsFolderName` (`"Specials"`)
- `artwork`: `posterTemplate` (`"poster.jpg"`), `fanartTemplate` (`"fanart.jpg"`)
- `scanner`: `minVideoSizeBytes` (`0`), `ignoreSamples` (`true`), `probeMediaOnScan` (`false`), `subtitleFolderNames[]`, `artworkFolderNames[]`, `cleanTitleTokens[]`

### 3.5 `music.json` (`MusicConfig`)
- `version`: `1`
- `dataSources[]`: `ManagedDataSource` entries for `DataSourceKind::Music`
- `scrape`: unified `ScrapeSettings` object (replaces flat scraper keys; defaults: `"musicbrainz"`, `["theaudiodb", "discogs", "lastfm"]`, `["theaudiodb", "fanart"]`). Target schema and plan: [module_configs_scrape_settings_plan.md](module_configs_scrape_settings_plan.md).
- `nfo`: `parseOnScan` (`true`)
- `renamer`: `artistFolderPattern` (`"${artist}"`), `albumFolderPattern` (`"${album} (${year})"`), `trackFilePattern` (`"${track02} - ${title}"`)
- `artwork`: `coverTemplate` (`"cover.jpg"`)
- `scanner`: `musicLayout` (`"auto"` | `"artist_album_track"` | `"album_track"` | `"flat"`), `minAudioSizeBytes` (`0`), `attachMusicSidecars` (`true`), `probeMediaOnScan` (`false`), `artworkFolderNames[]`, `cleanTitleTokens[]`

---

## 4. Corrupt JSON Resilience

`ModuleConfigStore::loadAll()` loads each of the 5 JSON files independently and populates a `ModuleLoadReport` (`std::vector<std::string> recoveredFiles`):

1. **Missing file:** Initialize that module with compile-time defaults (no error).
2. **Corrupt / truncated / oversized (`> 1 MiB`) / deep (`> 16`) JSON:**
   - Rotate the offending file into `<backupDir>/<name>.json.bak.1` via `BackupRotator::rotate()` so the user does not lose manual edits.
   - Reset that module cleanly to defaults.
   - Append the filename to `report.recoveredFiles` so the UI/CLI emits a clear status warning (e.g. `"Recovered corrupt config(s): movies.json"`).
   - Continue loading the remaining JSON files unaffected.
3. **Out-of-range numeric values:** Clamp via `ScanSettings::clampParallelOps()`, `clampMtimeTolerance()`, and `clampMaxDepth()`.
4. **Atomic writes:** Every save rotates the prior valid file via `BackupRotator` and writes via `IFileSystem::writeAtomic()` so power loss or disk-full errors never leave a half-written JSON file.

---

## 5. Step-by-Step Implementation Plan

### Step 1: Extract Bounded JSON Reader/Writer (`libs/MediaCore/ConfigJson.{h,cpp}`)
- Move and generalize the bounded RFC 8259 JSON parser/writer from `libs/MediaCore/AppConfig.cpp` into co-located `libs/MediaCore/ConfigJson.h` and `libs/MediaCore/ConfigJson.cpp`.
- Support strings (UTF-8 escape/unescape), `bool`, `uint32_t`, `uint64_t`, `int64_t`, string arrays, string->uint32 maps, `ManagedDataSource` arrays, and `skipValue()` with `kMaxJsonDepth = 16U` and `kMaxArrayItems = 4096U`.
- Simplify `libs/MediaCore/AppConfig.{h,cpp}` to store global app settings (`version`, `catalogDbPath`, `language`, `uiTheme`, `ffmpegPath`, `gstreamerPath`, `whisperPath`) using `ConfigJson`.
- **Verify:** `MediaCore` compiles with zero warnings and zero Qt dependencies.

### Step 2: Implement Per-Module Configs & `ModuleConfigStore` (`libs/MediaCore/ModuleConfigs.{h,cpp}`)
- Create co-located `libs/MediaCore/ModuleConfigs.h` and `libs/MediaCore/ModuleConfigs.cpp`:
  - `FilesConfig`, `MoviesConfig`, `TvShowsConfig`, `MusicConfig` (each with `toJson`, `fromJson`, `load`, `save`, value clamping, and `toScanSettings()` / `toMediaScanSettings()` adapters).
  - `ModuleConfigBundle`, `ModuleLoadReport`, and `ModuleConfigStore` (`loadAll`, `saveAll`, `saveModule`, `rebuildRegistry`, `syncFromRegistry`, corrupt-JSON backup & recovery).
- Register `ConfigJson.cpp` and `ModuleConfigs.cpp` in `libs/MediaCore/CMakeLists.txt`.
- **Verify:** Zero Qt dependencies, strict `<cstdint>`/`std::` IWYU, all function names `< 30` chars.

### Step 3: Wire `ModuleConfigStore` into `FileManagerController` (`libs/FileManagerQt`)
- Replace legacy `scan_settings.cfg`, `media_scan_settings.cfg`, and `sources.db` loading/saving in `libs/FileManagerQt/FileManagerController.{h,cpp}` with `ModuleConfigBundle` + `ModuleConfigStore`.
- Add `filesConfig()`, `moviesConfig()`, `tvShowsConfig()`, `musicConfig()` and matching `update*Config()` methods on `FileManagerController`.
- On `loadPersistedCatalog()`: load all 5 JSON files via `ModuleConfigStore::loadAll()`, rebuild `sourceRegistry_`, sync `scanSettings_` / `mediaScanSettings_`, emit a status warning if `report.recoveredFiles` is non-empty, and open `data/catalog.sqlite`.
- On `addDataSource()`, `removeDataSource()`, `updateScanSettings()`, `updateMediaScanSettings()`, and `scanAllSources()`: sync `sourceRegistry_` into the owning module JSON and persist atomically; pass each module's own `MediaScanSettings` when indexing `Movies`, `TvShows`, and `Music`, and honor `files.autoIndexMedia` for `GenericFiles`.
- **Verify:** `FileManagerQt`, `tfm-gui`, and `TestFileManagerQt` compile cleanly.

### Step 4: Update Protocol Spec (`docs/protocols/catalog_schema.md`)
- Update [catalog_schema.md](protocols/catalog_schema.md) to document `config.json`, `files.json`, `movies.json`, `tvShows.json`, `music.json`, and corrupt-JSON recovery alongside `data/catalog.sqlite`.
- **Verify:** `verify_relative_paths.py --strict` passes with 0 errors.

### Step 5: Edge-Case, Fault-Injection & Regression Unit Tests
- Add `tests/MediaCoreTests/TestModuleConfigs.cpp`:
  - Full JSON round-trip for `config.json`, `files.json`, `movies.json`, `tvShows.json`, `music.json` (nested objects, escaping, UTF-8 paths, `deviceOverrides`).
  - Unknown-field tolerance and numeric clamping (`parallelOps`, `mtimeToleranceMs`, `maxDepth`).
  - Corrupt JSON resilience: malformed/truncated JSON, depth > 16, > 1 MiB cap -> verifies offending file rotates to `data/backup/*.json.bak.1`, resets to defaults, reports in `recoveredFiles`, and leaves healthy sibling configs intact.
  - Write fault injection: `writeAtomic()` failure propagates error without corrupting existing config.
- Update `tests/MediaCoreTests/TestAppConfigAndSqliteScan.cpp` and `tests/FileManagerQtTests/TestFileManagerQt.cpp` to verify per-module `files.json`, `movies.json`, `tvShows.json`, `music.json` creation, restart restoration, corrupt-file recovery, and `files.autoIndexMedia = false`.
- **Verify:** Full CTest suite (100% pass, 0 warnings) + all 4 static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`).

---

## 6. Affected Files Summary

| File | Action | Purpose |
| :--- | :--- | :--- |
| `libs/MediaCore/ConfigJson.h/.cpp` | Create | Bounded zero-Qt JSON reader/writer shared by all configs |
| `libs/MediaCore/AppConfig.h/.cpp` | Modify | Global app config (`config.json`) using `ConfigJson` |
| `libs/MediaCore/ModuleConfigs.h/.cpp` | Create | `FilesConfig`, `MoviesConfig`, `TvShowsConfig`, `MusicConfig`, `ModuleConfigStore` |
| `libs/MediaCore/CMakeLists.txt` | Modify | Add `ConfigJson.cpp`, `ModuleConfigs.cpp` |
| `libs/FileManagerQt/FileManagerController.h/.cpp` | Modify | Replace `.cfg`/`sources.db` with `ModuleConfigStore` |
| `docs/protocols/catalog_schema.md` | Modify | Document modular JSON schemas and corrupt recovery |
| `tests/MediaCoreTests/TestModuleConfigs.cpp` | Create | Round-trip, bounds, corrupt recovery, and fault-injection tests |
| `tests/MediaCoreTests/TestAppConfigAndSqliteScan.cpp` | Modify | Align `AppConfig` test with slim global `config.json` |
| `tests/MediaCoreTests/CMakeLists.txt` | Modify | Register `TestModuleConfigs.cpp` |
| `tests/FileManagerQtTests/TestFileManagerQt.cpp` | Modify | Verify per-module JSON files, restart restore, and `autoIndexMedia` |
