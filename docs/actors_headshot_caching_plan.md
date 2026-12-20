# Local `.actors/` Headshot Caching Implementation Plan

> Detailed engineering plan for **Section 2.4 (Local `.actors/` Headshot Caching)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md).

## 1. Objective

Add Kodi / Jellyfin / tinyMediaManager-compatible **local `.actors/` cast headshot downloading and caching** across all three architectural tiers and all three clients (`tfm-gui`, `tfm-cli`, `tfm-tui`):

1. **Canonical `.actors/` Naming & Disc-Aware Placement:** Sanitize actor names (`"Denis Villeneuve"` -> `.actors/Denis_Villeneuve.jpg`), strip illegal path characters and Windows reserved device names, sniff true image extension (`jpg`/`png`/`webp`) from magic bytes, and place `.actors/` in the movie root folder (including optical-disc `VIDEO_TS`/`BDMV` layouts via `NfoNamingPolicy::movieRootDirOf()`).
2. **Bounded, Idempotent Atomic Downloads:** Reuse `IHttpClient`, `ArtworkDownloader::isSafeHttpUrl()`, `ArtworkDownloader::sniffImageExt()`, `RateLimiter`, `CancelToken`, and `IFileSystem::writeAtomic()` with `<= 4 MiB` per-image cap, duplicate-actor deduplication, and skip-existing default.
3. **Optional NFO Path Rewriting:** Keep remote URLs in `Person::thumbUrl` by default (Kodi/Jellyfin auto-resolve `.actors/<Name>.jpg`), with opt-in `rewriteThumbPath = true` for strictly offline NFOs.
4. **Configuration & Client Parity:** Persist `cacheActorThumbs` in `movies.json` and `tvShows.json`, wire into `FileManagerController`, `ScanSettingsDialog`, `MainWindow` row context menus, `tfm-cli artwork actors`, and `tfm-tui`.

---

## 2. Architecture & Data Flow

### ASCII Diagram

```
+-------------------------------------------------------------------------------+
|                      LOCAL .actors/ HEADSHOT CACHING                          |
|                                                                               |
|  [Movie / TvShow Cast (Person::name + Person::thumbUrl)]                      |
|          │                                                                    |
|          ▼                                                                    |
|  [Tier 1: libs/ScraperCore/ActorThumbCache.{h,cpp}] (Pure C++17, Zero Qt)     |
|    • sanitizeActorStem(name) -> "First_Last" (safe, <= 120 chars, no reserved)|
|    • isSafeSubdir(".actors") noexcept (0-heap traversal/NUL guard)            |
|    • resolveActorPath(movieRootDir, name, ext)                                |
|    • cacheCast() -> dedup -> skip existing -> GET -> magic sniff -> atomic    |
|          │                                                                    |
|          ├──────────────────────────┬───────────────────────────┐             |
|          ▼                          ▼                           ▼             |
|  [IHttpClient + RateLimiter]  [IFileSystem::writeAtomic]  [Tier 2/3 Clients]  |
|   • isSafeHttpUrl()            • <movieDir>/.actors/       • FileManagerCtrl  |
|   • <= 4 MiB cap                 First_Last.{jpg,png,webp} • ScanSettingsDlg  |
|   • sniffImageExt()                                        • MainWindow menu  |
|                                                            • tfm-cli / tui    |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    CAST["Movie / TvShow Cast (Person list)"] --> DEDUP["Deduplicate Actor Names + Cap maxActors"]
    DEDUP --> URL{"isSafeHttpUrl(thumbUrl)?"}
    URL -->|No| SKIP1["++skippedInvalid"]
    URL -->|Yes| EXIST{"Exists in .actors/ && !overwrite?"}
    EXIST -->|Yes| SKIP2["++skippedExisting (0 network I/O)"]
    EXIST -->|No| GET["IHttpClient::get (<= 4 MiB + RateLimiter)"]
    GET --> MAGIC{"sniffImageExt() -> jpg|png|webp?"}
    MAGIC -->|No| FAIL["++failed"]
    MAGIC -->|Yes| WRITE["fs.createDirs(.actors) + fs.writeAtomic()"]
    WRITE --> DONE["++downloaded (optional rewriteThumbPath)"]
```

---

## 3. Detailed Component Design

### 3.1 Tier 1 — `ActorThumbCache` (`libs/ScraperCore/ActorThumbCache.{h,cpp}`)

Zero Qt, strict `<cstdint>` / `<cstddef>` IWYU, zero `std::regex`, function names `< 30` chars:

1. **Options & Report Value Objects:**
   - `struct ActorCacheOptions final`:
     - `std::size_t maxActors{50U};`
     - `std::size_t maxImageBytes{4U * 1024U * 1024U};`
     - `bool overwriteExisting{false};`
     - `bool rewriteThumbPath{false};`
     - `std::string actorsSubdir{".actors"};`
   - `struct ActorCacheReport final`:
     - `std::size_t evaluated{0U};`
     - `std::size_t downloaded{0U};`
     - `std::size_t skippedExisting{0U};`
     - `std::size_t skippedInvalid{0U};`
     - `std::size_t failed{0U};`
     - `bool canceled{false};`

2. **Sanitization & Validation Helpers:**
   - `[[nodiscard]] static bool isSafeSubdir(std::string_view subdir) noexcept;` (zero-heap `noexcept`: rejects empty, `/`, `\`, `..`, `.`, NUL, control chars).
   - `[[nodiscard]] static std::string sanitizeActorStem(std::string_view actorName);`
     - Replaces whitespace with `_`, strips `/ \ : * ? " < > |` and ASCII control chars `< 0x20`, collapses consecutive `_`, trims leading/trailing `.` and `_`, caps length at `120` bytes, appends `_actor` for Windows reserved device names (`CON`, `PRN`, `AUX`, `NUL`, `COM1..9`, `LPT1..9`).
   - `[[nodiscard]] static std::string resolveActorPath(std::string_view entityDir, std::string_view actorName, std::string_view ext, std::string_view actorsSubdir = ".actors");`

3. **Core Caching APIs:**
   - `[[nodiscard]] static ActorCacheReport cacheCast(IHttpClient& http, tfm::file::IFileSystem& fs, std::string_view entityDir, std::vector<tfm::media::Person>& cast, const ActorCacheOptions& opts, const tfm::file::CancelToken& cancel, RateLimiter* limiter = nullptr);`
   - `[[nodiscard]] static ActorCacheReport cacheMovieActors(IHttpClient& http, tfm::file::IFileSystem& fs, std::string_view libraryRoot, tfm::media::Movie& movie, const ActorCacheOptions& opts, const tfm::file::CancelToken& cancel, RateLimiter* limiter = nullptr);`
     - Resolves movie folder via `NfoNamingPolicy::movieRootDirOf()` so DVD `VIDEO_TS` and Blu-ray `BDMV` movies place `.actors/` in the movie root folder rather than inside `VIDEO_TS/`.
   - `[[nodiscard]] static ActorCacheReport cacheTvShowActors(IHttpClient& http, tfm::file::IFileSystem& fs, std::string_view showDir, tfm::media::TvShow& show, const ActorCacheOptions& opts, const tfm::file::CancelToken& cancel, RateLimiter* limiter = nullptr);`

### 3.2 Tier 1 — `ModuleConfigs` (`libs/MediaCore/ModuleConfigs.{h,cpp}`)

- Add `bool cacheActorThumbs{false};` to `MoviesConfig` (`movies.json`) and `TvShowsConfig` (`tvShows.json`), serialized and parsed in `toJson()` / `fromJson()`.

### 3.3 Tier 2 — `FileManagerController` (`libs/FileManagerQt/FileManagerController.{h,cpp}`)

- Add:
  - `[[nodiscard]] Q_INVOKABLE int cacheMovieActors(int movieRow, bool overwrite = false);`
  - `[[nodiscard]] Q_INVOKABLE int cacheShowActors(int showRow, bool overwrite = false);`
- In `applyScrapedMovie()` / `applyScrapedShow()`, when `moviesConfig().cacheActorThumbs` / `tvShowsConfig().cacheActorThumbs` is `true` and `httpClient_ != nullptr`, automatically cache `.actors/` headshots for the updated cast.

### 3.4 Tier 3 — `tfm-gui`, `tfm-cli`, and `tfm-tui`

- **`apps/gui-qt/ScanSettingsDialog.{h,cpp}`:**
  - Add `Cache actor headshots (.actors/)` checkbox persisted to `movies.json` and `tvShows.json`.
- **`apps/gui-qt/MainWindow.{h,cpp}`:**
  - Add `"Cache Actor Headshots"` action to Movies (page 1) and TV Shows (page 2) right-click row context menus (`cacheSelectedActors()`).
- **`apps/cli` (`CliTypes.h`, `CliParser.cpp`, `CliApp.cpp`):**
  - Add `ArtworkAction::Actors` (`tfm-cli artwork actors <dir> [--overwrite] [--json]`) scanning movies in `<dir>` and caching `.actors/` headshots via `ActorThumbCache`.
- **`apps/tui` (`TuiActions.{h,cpp}`):**
  - Add `TuiActions::cacheSelectedActors()` caching `.actors/` headshots for the selected Movie or TV Show.

---

## 4. Verification & Edge-Case Test Plan

### 4.1 Step-by-Step Execution & Verification Gates

1. **Step 1 — Tier 1 `ActorThumbCache` & `ModuleConfigs`:**
   - Implement `ActorThumbCache.{h,cpp}` and add `cacheActorThumbs` to `MoviesConfig`/`TvShowsConfig`.
   - *Verify:* Zero-Qt `TestScraperCore` and `TestMediaCore` build with zero warnings; `TestActorThumbCache.cpp` passes.
2. **Step 2 — Tier 2 `FileManagerController` & Tier 3 `tfm-gui` / `tfm-cli` / `tfm-tui`:**
   - Wire `cacheMovieActors()`, `cacheShowActors()`, `ScanSettingsDialog`, `MainWindow` context menus, `tfm-cli artwork actors`, and `TuiActions::cacheSelectedActors()`.
   - *Verify:* `TestFileManagerQt`, `TestCliTui`, `tfm-cli`, `tfm-tui`, `tfm-gui` build cleanly with zero warnings.
3. **Step 3 — Full Regression & Compliance Gate:**
   - Run full CTest suite + all 4 static compliance checks (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`).
   - Mark Section 2.4 in [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) and Section 18 in [future_features.md](future_features.md) as *Implemented* / *Done*.

### 4.2 Edge-Case & MC/DC Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestActorThumbCache.cpp` (`ScraperCoreTests`) | 1. **Sanitization & Zero-Heap `isSafeSubdir` (`ZeroHeapGuard`):** spaces -> `_`, illegal chars `/:*?"<>|`, traversal `../evil`, Windows reserved names (`CON`, `NUL`, `COM1`), empty/whitespace-only names, > 120 char truncation.<br>2. **Magic-Byte Format Sniffing & Size Cap:** JPEG, PNG, WebP saved with true sniffed extension; HTML/garbage payload rejected (`++failed`); oversized payload `> maxImageBytes` rejected.<br>3. **Idempotency & MC/DC (`exists` x `overwriteExisting`):** skips existing `.actors/<Name>.jpg` with 0 HTTP requests when `overwriteExisting=false`; re-downloads when `overwriteExisting=true`.<br>4. **Deduplication, `maxActors` Cap, `rewriteThumbPath`, & `CancelToken`:** duplicate cast entries downloaded once; cap stops cleanly; `rewriteThumbPath=true` updates `Person::thumbUrl`; canceled token aborts cleanly.<br>5. **Disc-Aware Placement:** `cacheMovieActors()` on `Alien (1979)/VIDEO_TS/VTS_01_1.VOB` writes `.actors/Sigourney_Weaver.jpg` under `Alien (1979)/.actors/`, not inside `VIDEO_TS/`. |
| `TestFileManagerQt.cpp` & `TestCliApp.cpp` | 1. `FileManagerController::cacheMovieActors()` writes `.actors/` headshots and `MainWindow::buildRowContextMenu(1)` includes `"Cache Actor Headshots"`.<br>2. `tfm-cli artwork actors <dir> --json` downloads `.actors/` headshots offline via injected `IHttpClient`. |
