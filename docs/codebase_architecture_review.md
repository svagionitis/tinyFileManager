# Senior Engineering & Architecture Review — tinyFileManager

> Scope: Full repository review across `libs/*`, `apps/*`, and `tests/*` (`535` C++ header/source files).
> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [http_rest_api_plan.md](http_rest_api_plan.md) | [movie_sets_module_plan.md](movie_sets_module_plan.md)

---

## 1. Executive Summary

`tinyFileManager` has unusually strong systems-engineering hygiene: **zero Qt leaks** in Tier 1 Core libraries, **zero `std::regex`** in production code, clean seam interfaces (`IFileSystem`, `IHttpClient`, `ITransport`, `ICatalogStore`), and broad feature parity with tinyMediaManager v5.

The main risks now are **not** missing feature rows — they are:
1. **Four concrete logical/wiring bugs** introduced during rapid feature expansion (most notably `tfm-cli serve` stopping immediately and `movies.set_id` not being bound in `SqliteCatalogStore::upsertMovie()`).
2. **Incomplete execution wiring** behind the HTTP REST API queue (`IApiJobSink` accepts jobs into a finite vector that never drains or executes them).
3. **File-size growth & duplication** (`FileManagerController.cpp` at `3,071` lines, `CliApp.cpp` at `2,073` lines, `CliParser.cpp` at `1,663` lines hitting MSVC `C1061`, two JSON parsers, three copy-pasted `IApiJobSink` classes, and `15+` duplicated `lowerAscii` helpers).

---

## 2. Architecture Health Snapshot

### ASCII Diagram: Current Strengths vs. Pressure Points

```
+-------------------------------------------------------------------------------+
|                     ARCHITECTURE HEALTH SNAPSHOT                              |
|                                                                               |
|  [Verified Strengths]                                                         |
|   - Zero #include <Q...> outside libs/FileManagerQt & apps/gui-qt             |
|   - Zero std::regex calls in production source                                |
|   - Clean Tier 1 / Tier 2 / Tier 3 seams & offline Mock* test harnesses       |
|   - Feature parity complete across tMM gap analysis Sections 2.1-2.8          |
|                                                                               |
|  [Active Pressure Points]                                                     |
|   - God classes: FileManagerController (3,071 LOC), CliApp (2,073 LOC)        |
|   - CliParser.cpp (1,663 LOC) repeatedly hits MSVC C1061 nesting limit        |
|   - Duplicated lowerAscii helpers (15+ files) & 3x copy-pasted IApiJobSink    |
|   - Two separate JSON parsers (ConfigJson vs JsonLite)                        |
|   - Real bugs: runServe() exits immediately; movies.set_id never persisted    |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Recommended Simplification Targets

```mermaid
flowchart TD
    subgraph Duplicated["Current Duplication"]
        J1["ConfigJson (MediaCore)"]
        J2["JsonLite (ScraperCore)"]
        S1["QtApiJobSink (FileManagerController)"]
        S2["CliJobSink (CliApp)"]
        S3["TuiJobSink (TuiActions)"]
        L1["15+ local lowerAscii() helpers"]
    end

    subgraph Unified["Consolidated Target"]
        JU["Single JsonLite in FileCore"]
        SU["BoundedApiJobQueue in MediaCore"]
        LU["AsciiUtils::toLowerAsciiCopy() in FileCore"]
    end

    J1 & J2 --> JU
    S1 & S2 & S3 --> SU
    L1 --> LU
```

---

## 3. Concrete Logical Bugs & Missing Components

### P0 / High Severity

| # | Location | Bug / Gap | Impact | Fix |
| :-: | :--- | :--- | :--- | :--- |
| **1** | [CliApp.cpp](../apps/cli/CliApp.cpp) (`runServe()`) | *(Fixed)* Previously exited immediately after `server.start()`. Now uses async-signal-safe `volatile std::sig_atomic_t` + RAII `ServeSigGuard` (`SIGINT`/`SIGTERM`) + `50 ms` wait loop + optional `CancelToken` seam ([plan](cli_serve_signal_loop_plan.md)). | Resolved: `tfm-cli serve` stays alive serving requests until signaled or canceled. | Done & verified by `TestCliApp.ServeWaitsUntilCanceledAndServesHealth`. |
| **2** | [SqliteCatalogStore.cpp](../libs/MediaCore/SqliteCatalogStore.cpp#L272) (`upsertMovie()`) | *(Fixed)* Bound nullable `movies.set_id` in `upsertMovie()` and read column 8 safely in `findMovie()` (also fixing `searchMovies()`) ([plan](sqlite_movie_set_id_fix_plan.md)). | Resolved: `Movie::setId` now persists across SQLite round-trips and clears on `removeMovieSet()`. | Done & verified by `TestMovieSets.cpp`. |
| **3** | [HttpApiRouter.cpp](../libs/MediaCore/HttpApiRouter.cpp#L212-L218), [BoundedApiJobQueue.h](../libs/MediaCore/BoundedApiJobQueue.h) | *(Fixed)* Deleted all 3 duplicated stub sinks (`QtApiJobSink`, `CliJobSink`, `TuiJobSink`) and replaced them with single worker-backed `BoundedApiJobQueue` ([plan](bounded_api_job_queue_plan.md)). | Resolved: jobs drain FIFO, `429` recovers after drain, history ring capped at `128`. | Done & verified across `TestMediaCore`, `TestCliTui`, and `TestFileManagerQt`. |

### P1 / Medium Severity

| # | Location | Bug / Gap | Impact | Fix |
| :-: | :--- | :--- | :--- | :--- |
| **4** | [HttpApiRouter.cpp](../libs/MediaCore/HttpApiRouter.cpp#L215-L219) | *(Fixed)* `parseContentLength()` now returns `ContentLenStatus::{Ok, Malformed, TooLarge}` and validates all bytes are ASCII digits before accumulating ([plan](http_content_length_fix_plan.md)). | Resolved: malformed `Content-Length` returns `400`; overflow returns `413`. | Done & verified by `DistinguishesMalformed400FromOversized413ContentLength`. |
| **5** | [HttpApiServer.cpp](../libs/MediaCore/HttpApiServer.cpp#L116-L137) | Hardcodes `AF_INET` (`inet_pton(AF_INET, ...)`). | Cannot bind IPv6 loopback (`::1`) on dual-stack hosts. | Support `getaddrinfo()` / `AF_UNSPEC` with IPv4 fallback. |
| **6** | [TestFileManagerQt.cpp](../tests/FileManagerQtTests/TestFileManagerQt.cpp#L706), `#L1529` | *(Fixed)* Switched `FacetFilterBar::isExtendedVisible()` to `isVisibleTo(this)` and updated `ScanAllSourcesPopulatesAndRemoveClearsStorageMap` to match `applyDrainResult()` event coalescing while checking exact `750U`/`3U` totals ([plan](qt_ctest_and_test_fixes_plan.md)). | Resolved: `TestFileManagerQt` is now **35/35 green**. | Done & verified under `ctest`. |
| **7** | `tests/FileManagerQtTests/CMakeLists.txt` | *(Fixed)* Added `if(WIN32)` `ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"` ([plan](qt_ctest_and_test_fixes_plan.md)). | Resolved: `ctest` finds matching Qt6 DLLs cleanly (no `0xc0000139`). | Done & verified under `ctest`. |

### P2 / Missing Polish Components

- **HTTP API job history & auth:** No `GET /api/v1/jobs/{id}` endpoint, no `X-Request-Id` correlation header, and `HttpApiRouter::verifyApiKey()` stops on the first `api-key`/`X-Api-Key` header (duplicate conflicting headers should fail closed with `401`).
- **TUI keybindings:** `TuiActions::listMovieSets()`, `startApiServer()`, and `stopApiServer()` are implemented and unit-tested, but have no interactive hotkey binding in `TuiApp.cpp` yet.
- **GUI server controls:** `FileManagerController::{start,stop}ApiServer()` exist, but `MainWindow` / `ScanSettingsDialog` have no UI toggle for them yet.
- **TVDb episode pagination test:** `TvdbScraper::fetchEpisodeGroups()` caps pagination at `20` pages; consider logging a warning/status flag when truncated so callers know the list is partial.

---

## 4. Largest Files (God-Class Pressure)

Measured line counts in the current working tree:

| Lines | File | Concern |
| ---: | :--- | :--- |
| `3,071` | `libs/FileManagerQt/FileManagerController.cpp` | Single facade owns catalog, scanning, scraping, subtitles, batch jobs, Trakt, Kodi, media servers, post-processing, i18n, and HTTP API. |
| `2,187` | `tests/FileManagerQtTests/TestFileManagerQt.cpp` | Monolithic test file; slow incremental rebuilds when any Qt header changes. |
| `2,073` | `apps/cli/CliApp.cpp` | Every subcommand handler in one translation unit. |
| `1,663` | `apps/cli/CliParser.cpp` | Deep `if/else if` chain repeatedly triggers MSVC `C1061` nesting limit. |
| `1,588` | `apps/gui-qt/MainWindow.cpp` | Inline modal dialog construction (`openEpisodeOrderDialog`, `openMissingEpisodesDialog`, `openKodiDialog`, `openServerDialog`). |
| `1,353` | `libs/MediaCore/BuiltinMediaProbe.cpp` | All container parsers (MP4/MKV/AVI/FLV/WMV/TS/M2TS/ISO) in one file. |
| `1,287` | `libs/MediaCore/SqliteCatalogStore.cpp` | Schema migrations + all entity CRUD + FTS5 + snapshots in one file. |
| `1,249` | `libs/MediaCore/NfoCodec.cpp` | 5 dialect writers + universal parser + multi-episode codec. |
| `1,243` | `libs/MediaCore/ModuleConfigs.cpp` | 4 module config serializers/parsers in one file. |

---

## 5. High-Value Simplification Opportunities

1. **Deduplicate `lowerAscii` helpers ([plan](ascii_utils_dedup_plan.md)) — *Done*:**
   - Added `tfm::file::toLowerAsciiCopy(std::string_view)` in [AsciiUtils.h](../libs/FileCore/AsciiUtils.h) (existing `noexcept` zero-heap helpers untouched).
   - Removed all 5 identical local helpers (`MediaLibraryIndexer.cpp`, `MissingSetMovieDetector.cpp`, `MovieSetGrouper.cpp`, `ActorThumbCache.cpp`, `TmdbScraper.cpp`) and replaced call sites directly with `tfm::file::toLowerAsciiCopy()`. `RenamerEngine.cpp::toLowerKey()` kept separate because it also normalizes `'\\'` -> `'/'`.
2. **Consolidate `IApiJobSink` (`3` identical classes):**
   - `QtApiJobSink` (`FileManagerController.cpp`), `CliJobSink` (`CliApp.cpp`), and `TuiJobSink` (`TuiActions.cpp`) are near-identical mutex-guarded FIFO vectors.
   - **Action:** Extract one `BoundedApiJobQueue` in `libs/MediaCore/HttpApiRouter.{h,cpp}` with an optional `onEnqueued` callback.
3. **Unify JSON parsers (`ConfigJson` vs `JsonLite`):**
   - `MediaCore` ships `ConfigJson` while `ScraperCore` ships `JsonLite` — two bounded RFC 8259 parsers with separate depth checks and maintenance surfaces.
   - **Action:** Move `JsonLite` down to `FileCore` (zero-Qt, zero-dep) and gradually retire `ConfigJsonReader`.
4. **Replace `CliParser.cpp` `if/else if` chain with tables & domain helpers ([plan](cli_parser_table_drive_plan.md)):**
   - Currently **`194` `} else if (` branches** in `CliParser::parse()`, repeatedly hitting MSVC `C1061`.
   - Pattern: `kCommands[]`, `kBoolFlags[]`, `kStringFlags[]` tables + cohesive `FlagMatch`-returning domain helpers.
5. **Decompose `FileManagerController.cpp` & `MainWindow.cpp` incrementally:**
   - Extract self-contained dialogs out of `MainWindow.cpp` into `apps/gui-qt/*Dialog.{h,cpp}` (matching existing `TraktSyncDialog`, `EntityEditDialog`, `PostProcessDialog`).
   - Split `FileManagerController` internals into focused helper `.cpp` files (e.g., `ControllerBatch.cpp`, `ControllerIntegrations.cpp`, `ControllerApi.cpp`) without breaking the public facade.
6. **Split `TestFileManagerQt.cpp`:**
   - Separate into `TestModels.cpp`, `TestController.cpp`, and `TestMainWindow.cpp` so incremental edits compile in seconds instead of rebuilding 2,187 lines.

---

## 6. Recommended Execution Order

1. **Quick Bug Fixes (Low Risk, High Impact):**
   - Fix `CliApp::runServe()` signal-wait loop (Bug #1).
   - Bind/read `movies.set_id` in `SqliteCatalogStore::{upsert,find}Movie()` (Bug #2).
   - Return `400` vs `413` distinctly in `HttpApiRouter::parseContentLength()` (Bug #4).
   - Fix CTest `Qt6::bin` `PATH` injection (Bug #7) and the 2 failing `TestFileManagerQt` tests (Bug #6).
2. **Real API Queue Execution:**
   - Consolidate `QtApiJobSink` / `CliJobSink` / `TuiJobSink` into `BoundedApiJobQueue` backed by actual job execution (Bug #3).
3. **Deduplication & Simplification:**
   - Add `AsciiUtils::toLowerAsciiCopy()` and remove `15+` local copies.
   - ~~Table-drive `CliParser.cpp` to eliminate MSVC `C1061`.~~ **Done** ([cli_parser_table_drive_plan.md](cli_parser_table_drive_plan.md)).
   - ~~Extract inline dialogs from `MainWindow.cpp` and split `FileManagerController.cpp` translation units~~ **Done** ([qt_ui_controller_split_plan.md](qt_ui_controller_split_plan.md)).
4. **Longer-Term Consolidation:**
   - ~~Promote `JsonLite` to `FileCore` and retire duplicate `ConfigJsonReader`~~ **Done** ([json_lite_promotion_plan.md](json_lite_promotion_plan.md)).
   - ~~Consolidate common helpers (`JsonValue` field readers, `trimAscii`, `joinPath`, `writeAtomicJson` reuse)~~ **Done** ([common_helpers_dedup_plan.md](common_helpers_dedup_plan.md)).
   - ~~Add IPv6/dual-stack `getaddrinfo()` in `HttpApiServer`~~ **Done** ([http_api_ipv6_plan.md](http_api_ipv6_plan.md)).
