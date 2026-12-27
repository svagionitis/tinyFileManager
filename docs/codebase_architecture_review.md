# Senior Engineering & Architecture Review — tinyFileManager

> Scope: Full repository review across `libs/*`, `apps/*`, and `tests/*` (`535` C++ header/source files audited).
> Status: **All P0/P1 bugs (#1–#7) and core simplification plans are Done.**
> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [http_rest_api_plan.md](http_rest_api_plan.md) | [movie_sets_module_plan.md](movie_sets_module_plan.md)

---

## 1. Executive Summary

`tinyFileManager` maintains strong systems-engineering hygiene: **zero Qt leaks** in Tier 1 Core libraries, **zero `std::regex`** in production code, clean seam interfaces (`IFileSystem`, `IHttpClient`, `ITransport`, `ICatalogStore`), and broad feature parity with tinyMediaManager v5.

All previously flagged P0/P1 bugs and major structural consolidations from this review are now resolved:
- **Bugs #1–#7 fixed** (`runServe()` signal wait loop, `movies.set_id` persistence, `BoundedApiJobQueue` worker execution, `400` vs `413` `Content-Length`, IPv6/dual-stack `getaddrinfo()`, `TestFileManagerQt` fixes, and Windows CTest `Qt6::bin` `PATH` injection).
- **Major simplifications completed** (`AsciiUtils::toLowerAsciiCopy()`, `CliParser.cpp` table-driven `194 -> 38` `} else if (`, `MainWindow.cpp` inline dialogs extracted, `FileManagerController.cpp` split into 8 TUs, `JsonLite` promoted to `FileCore`, `ConfigJsonReader` retired, and shared `trimAscii`/`joinRelPath`/`JsonValue::read*`/`writeAtomicJson()` consolidated).

Only optional **P2 polish items** and incremental splits of remaining large files remain.

---

## 2. Architecture Health Snapshot

### ASCII Diagram: Resolved Pressure Points

```
+-------------------------------------------------------------------------------+
|                     ARCHITECTURE HEALTH SNAPSHOT                              |
|                                                                               |
|  [Verified Strengths]                                                         |
|   - Zero #include <Q...> outside libs/FileManagerQt & apps/gui-qt             |
|   - Zero std::regex calls in production source                                |
|   - Clean Tier 1 / Tier 2 / Tier 3 seams & offline Mock* test harnesses       |
|   - Feature parity complete across tMM gap analysis Sections 2.1-2.8          |
|   - All P0/P1 review bugs (#1-#7) fixed & verified green                      |
|                                                                               |
|  [Completed Consolidations]                                                   |
|   - Single JsonLite in FileCore (ConfigJsonReader retired)                    |
|   - Single BoundedApiJobQueue in MediaCore (3 stub sinks deleted)             |
|   - AsciiUtils::{toLowerAsciiCopy,trimAsciiView,trimAscii} & joinRelPath      |
|   - CliParser.cpp table-driven (194 -> 38 else-if; 0 in option loop)          |
|   - MainWindow dialogs extracted & FileManagerController split into 8 TUs     |
|   - HttpApiServer IPv6/dual-stack getaddrinfo() with RAII cleanup             |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Unified Shared Infrastructure

```mermaid
flowchart TD
    subgraph Unified["Consolidated Target (Implemented)"]
        JU["Single JsonLite in FileCore<br/>(ConfigJsonReader retired)"]
        SU["BoundedApiJobQueue in MediaCore<br/>(3 stub sinks deleted)"]
        LU["AsciiUtils &amp; joinRelPath in FileCore"]
        CP["Table-driven CliParser.cpp<br/>(38 else-if total)"]
        QT["Split FileManagerController (8 TUs)<br/>&amp; 4 extracted MainWindow dialogs"]
        V6["Dual-stack HttpApiServer<br/>(getaddrinfo + RAII)"]
    end

    FC["libs/FileCore"] --> JU & LU
    MC["libs/MediaCore"] --> SU & V6
    SC["libs/ScraperCore"] --> JU & LU
    CLI["apps/cli"] --> CP & SU
    GUI["apps/gui-qt"] --> QT
```

---

## 3. Bugs & Findings Status

### P0 / High Severity

| # | Location | Status | Resolution |
| :-: | :--- | :---: | :--- |
| **1** | [CliApp.cpp](../apps/cli/CliApp.cpp) (`runServe()`) | **Done** | Async-signal-safe `volatile std::sig_atomic_t` + RAII `ServeSigGuard` (`SIGINT`/`SIGTERM`) + `50 ms` wait loop + optional `CancelToken` seam ([plan](cli_serve_signal_loop_plan.md)). |
| **2** | [SqliteCatalogStore.cpp](../libs/MediaCore/SqliteCatalogStore.cpp) (`upsertMovie()`) | **Done** | Bound nullable `movies.set_id` in `upsertMovie()` and read column 8 safely in `findMovie()` / `searchMovies()` ([plan](sqlite_movie_set_id_fix_plan.md)). |
| **3** | [BoundedApiJobQueue.h](../libs/MediaCore/BoundedApiJobQueue.h) | **Done** | Deleted `QtApiJobSink`, `CliJobSink`, and `TuiJobSink`; replaced with single worker-backed `BoundedApiJobQueue` with FIFO drain, `429` recovery, and history ring cap `128` ([plan](bounded_api_job_queue_plan.md)). |

### P1 / Medium Severity

| # | Location | Status | Resolution |
| :-: | :--- | :---: | :--- |
| **4** | [HttpApiRouter.cpp](../libs/MediaCore/HttpApiRouter.cpp) (`parseContentLength()`) | **Done** | 3-state `ContentLenStatus::{Ok, Malformed, TooLarge}` validating ASCII digits before accumulation; returns `400` vs `413` distinctly ([plan](http_content_length_fix_plan.md)). |
| **5** | [HttpApiServer.cpp](../libs/MediaCore/HttpApiServer.cpp) (`start()`) | **Done** | Replaced `AF_INET`-only `inet_pton()` with cross-platform `getaddrinfo(AF_UNSPEC)` + RAII `AddrInfoDeleter` + `dualStack` `IPV6_V6ONLY` handling + bracket stripping ([plan](http_api_ipv6_plan.md)). |
| **6** | [TestFileManagerQt.cpp](../tests/FileManagerQtTests/TestFileManagerQt.cpp) | **Done** | Switched `FacetFilterBar::isExtendedVisible()` to `isVisibleTo(this)` and updated `ScanAllSourcesPopulatesAndRemoveClearsStorageMap` to match coalesced `applyDrainResult()` events ([plan](qt_ctest_and_test_fixes_plan.md)). |
| **7** | `tests/FileManagerQtTests/CMakeLists.txt` | **Done** | Added `if(WIN32)` `ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"` so `ctest` resolves matching Qt6 DLLs ([plan](qt_ctest_and_test_fixes_plan.md)). |

### P2 / Remaining Optional Polish Items

- ~~**HTTP API job history & auth**~~ **Done** ([plan](http_api_job_history_auth_plan.md)): Added `GET /api/v1/jobs/{id}`, sanitized `X-Request-Id` echo, and fail-closed all-headers `api-key`/`X-Api-Key` verification.
- ~~**TUI keybindings**~~ **Done** ([plan](tui_keybindings_plan.md)): Bound `M` (`ListMovieSets` / `MovieSets` modal) and `S` (`ToggleApiServer`) in `TuiState.cpp` / `TuiApp.cpp` without colliding with `'m'` or `'s'`.
- ~~**GUI server controls**~~ **Done** ([plan](gui_server_controls_plan.md)): Added `"REST API"` tab to `ScanSettingsDialog` wiring `FileManagerController::{start,stop}ApiServer()` with password-masked fail-closed API key and status label.
- ~~**TVDb episode pagination notice**~~ **Done** ([plan](tvdb_pagination_notice_plan.md)): Added `EpisodeGroup::truncated`, propagated from `TvdbScraper::fetchEpisodeGroups()` when hitting `kMaxTvdbPages = 20U`, and displayed `" [partial]"` in `EpisodeOrderDialog`.
- ~~**Pre-existing duplicate `--api-key` flag in `CliParser.cpp`**~~ **Done** ([plan](final_p2_cleanup_plan.md)): Removed from `kStringFlags[]` and routed in `parseSubsFlag()` (`subs` -> `req.subsApiKey`, all others -> `req.apiKey`).
- ~~**Remaining subset `trimAscii` / `joinPath` copies**~~ **Done** ([plan](final_p2_cleanup_plan.md)): Consolidated `ExternalGStreamerProbe.cpp`, `MediaScanSettings.cpp`, `LibraryWorkspace.cpp`, `CliApp.cpp`, and `RenamerEngine.cpp` onto `tfm::file::trimAscii*` / `joinRelPath()`, and simplified `joinRootRel()` to delegate while keeping its empty-`rel` guard.

---

## 4. Simplification Items Status

1. **Deduplicate `lowerAscii` helpers** — **Done** ([ascii_utils_dedup_plan.md](ascii_utils_dedup_plan.md)).
2. **Consolidate `IApiJobSink` into `BoundedApiJobQueue`** — **Done** ([bounded_api_job_queue_plan.md](bounded_api_job_queue_plan.md)).
3. **Table-drive `CliParser.cpp` (`194 -> 38` `} else if (`, `0` in option loop)** — **Done** ([cli_parser_table_drive_plan.md](cli_parser_table_drive_plan.md)).
4. **Extract 4 inline dialogs from `MainWindow.cpp` & split `FileManagerController.cpp` into 8 TUs** — **Done** ([qt_ui_controller_split_plan.md](qt_ui_controller_split_plan.md)).
5. **Promote `JsonLite` to `FileCore` & retire duplicate `ConfigJsonReader`** — **Done** ([json_lite_promotion_plan.md](json_lite_promotion_plan.md)).
6. **Consolidate common helpers (`JsonValue::read*`, `trimAsciiView`/`trimAscii`, `joinRelPath`, `writeAtomicJson` reuse)** — **Done** ([common_helpers_dedup_plan.md](common_helpers_dedup_plan.md)).
7. **Add IPv6/dual-stack `getaddrinfo()` in `HttpApiServer`** — **Done** ([http_api_ipv6_plan.md](http_api_ipv6_plan.md)).

### Remaining Large-File Split Candidates (Optional)

- ~~`tests/FileManagerQtTests/TestFileManagerQt.cpp`~~ **Done** — split into `TestQtHelpers.h`, `TestFileManagerQt.cpp`, `TestModels.cpp`, `TestController.cpp`, and `TestMainWindow.cpp` ([qt_tests_split_plan.md](qt_tests_split_plan.md)).
- ~~`apps/cli/CliApp.cpp`~~ **Done** — split into 6 command-group TUs ([cli_app_split_plan.md](cli_app_split_plan.md)).
- ~~`libs/MediaCore/BuiltinMediaProbe.cpp`, `libs/MediaCore/SqliteCatalogStore.cpp`, `libs/MediaCore/NfoCodec.cpp`~~ **Done** — split into 11 cohesive TUs + 3 private `*Helpers.h` headers ([mediacore_large_files_split_plan.md](mediacore_large_files_split_plan.md)).
- ~~`JsonLite` & `XmlLite` conformance / edge-case tests~~ **Done** — 14/14 `JsonLiteTests.*` and 18/18 `XmlLiteTest.*` ([json_xml_lite_conformance_tests_plan.md](json_xml_lite_conformance_tests_plan.md)).

---

## 5. Latest Verification Snapshot

| Suite | Result |
| :--- | :--- |
| `TestFileCore` | **109/109 passed** (incl. 8/8 `JsonLiteTests.*` & helper edge tests) |
| `TestMediaCore` | **142/142 passed** (incl. dual-stack `HttpApiServer`, `GET /api/v1/jobs/{id}`, `X-Request-Id`, duplicate-header auth) |
| `TestScraperCore` | **58/58 passed** (incl. TVDb pagination `truncated` flag) |
| `TestCliTui` | **53/53 passed** (incl. table-driven `CliParser`, `serve` loop, and TUI `M`/`S` hotkeys) |
| `TestFileManagerQt` (`ctest`) | **1/1 passed** (`3.09 sec`, incl. `ScanSettingsDialog` REST API tab) |
| `verify_relative_paths.py --strict` | **0 errors, 0 warnings** |
