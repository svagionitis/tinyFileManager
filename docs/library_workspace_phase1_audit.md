# Phase 1 Implementation Plan: Baseline & Blast-Radius Audit (`LibraryWorkspace`)

Parent plan: [library_workspace_plan.md](library_workspace_plan.md)

## Objective

Establish a verified green baseline and map every caller, persisted artifact, mutation contract, and test boundary affected by promoting `apps/tui/TuiWorkspace.h` / `apps/tui/TuiWorkspace.cpp` into [LibraryWorkspace.h](../libs/MediaCore/LibraryWorkspace.h) / [LibraryWorkspace.cpp](../libs/MediaCore/LibraryWorkspace.cpp) (`libs/MediaCore`) and migrating `tfm-tui` (Phase 3) and `FileManagerController` (Phase 4).

---

## 1. Blast-Radius Inventory

### ASCII Dependency & Blast-Radius Map

```
+-------------------------------------------------------------------------------+
|                      PHASE 1 BLAST-RADIUS INVENTORY                           |
|                                                                               |
|  [Phase 2 Target: libs/MediaCore]                                             |
|     + LibraryWorkspace.h / LibraryWorkspace.cpp (new)                         |
|     ~ CMakeLists.txt (register 2 files)                                       |
|     + tests/MediaCoreTests/TestLibraryWorkspace.cpp (new)                     |
|                                                                               |
|  [Phase 3 Target: apps/tui (TuiCore) & tests/CliTuiTests]                     |
|     - TuiWorkspace.h / TuiWorkspace.cpp (remove after repoint)                |
|     ~ CMakeLists.txt, TuiApp.{h,cpp}, main.cpp                                |
|     ~ tests/CliTuiTests/TestTuiApp.cpp (namespace swap only; 0 assertions cut)|
|                                                                               |
|  [Phase 4 Target: libs/FileManagerQt & tests/FileManagerQtTests]              |
|     ~ FileManagerController.{h,cpp} (delegate registry, scan, merge, tree)    |
|     = apps/gui-qt/DataSourcesDialog.cpp, StorageMapWidget.cpp (0 API breaks)  |
|     = tests/FileManagerQtTests/TestFileManagerQt.cpp (characterization lock)  |
+-------------------------------------------------------------------------------+
```

### Mermaid Blast-Radius Flow

```mermaid
flowchart LR
    P1["Phase 1: Audit &amp; Green Baseline"] --> P2["Phase 2: Add LibraryWorkspace in MediaCore"]
    P2 --> P3["Phase 3: Repoint TuiApp &amp; Delete TuiWorkspace"]
    P3 --> P4["Phase 4: Delegate FileManagerController"]

    P2 -.-> MC["libs/MediaCore/CMakeLists.txt"]
    P3 -.-> TUI["apps/tui/{TuiApp,main,CMakeLists}"]
    P4 -.-> QT["libs/FileManagerQt/FileManagerController"]
    P4 -.-> GUI["apps/gui-qt/{DataSourcesDialog,StorageMapWidget} (unchanged API)"]
```

### Exact File & Symbol Impact Table

| Component | Files | Affected Symbols / Call Sites | Breaking Public API Change? |
| :--- | :--- | :--- | :---: |
| **MediaCore** | [CMakeLists.txt](../libs/MediaCore/CMakeLists.txt) | Additive `LibraryWorkspace.{h,cpp}` | No |
| **TuiCore** | [CMakeLists.txt](../apps/tui/CMakeLists.txt), [TuiApp.h](../apps/tui/TuiApp.h), [TuiApp.cpp](../apps/tui/TuiApp.cpp), [main.cpp](../apps/tui/main.cpp) | `TuiWorkspace` -> `tfm::media::LibraryWorkspace`; move `formatSourceLines()` into `TuiApp.cpp`; remove `TuiWorkspace.{h,cpp}` | No (`TuiApp(ITerminal&, TuiState)` preserved) |
| **CliTuiTests** | [TestTuiApp.cpp](../tests/CliTuiTests/TestTuiApp.cpp) | 6 `tfm::tui::TuiWorkspace` instantiations -> `tfm::media::LibraryWorkspace` | No (all 10 tests preserved) |
| **FileManagerQt** | [FileManagerController.h](../libs/FileManagerQt/FileManagerController.h), [FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp) | `loadPersistedCatalog`, `setDataDir`, `addDataSource`, `removeDataSource`, `scanAllSources`, `startExactDupScan`, `rebuildMergedFiles`, `saveSources`, `saveSourceSnapshot`, `diskUsageTree_` | No (Qt signals & `Q_INVOKABLE` preserved) |
| **GUI Widgets** | [DataSourcesDialog.cpp](../apps/gui-qt/DataSourcesDialog.cpp), [StorageMapWidget.cpp](../apps/gui-qt/StorageMapWidget.cpp) | Indirect callers of `FileManagerController` only | No |
| **FileManagerQtTests** | [TestFileManagerQt.cpp](../tests/FileManagerQtTests/TestFileManagerQt.cpp) | Exercises `setDataDir`, `addDataSource`, `removeDataSource`, `scanAllSources`, `diskUsageTree`, persistence round-trips | No (acts as regression lock) |

---

## 2. Critical Contract Findings From Code Audit

Auditing [FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp) revealed **four subtle contracts** that `TuiWorkspace` does not yet expose and that `LibraryWorkspace` **must** support before Phase 4:

1. **In-Place Entity Re-Persistence (7 Call Sites):**
   - Lines `561-564`, `639-642`, `726-729`, `824-827`, `1355-1358`, `1387-1390`, and `1419-1422` of [FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp) mutate movies, shows, or songs (bulk metadata edits, aspect ratio detection, still frame grabbing, scraping, watched-state updates), regroup them by `sourceId`, update `perSourceMovies_` / `perSourceShows_` / `perSourceMusic_`, and call `saveSourceSnapshot(srcId)`.
   - **Required `LibraryWorkspace` API:** Add `replaceMovies(const std::vector<Movie>&)`, `replaceShows(const std::vector<TvShow>&)`, and `replaceSongs(const std::vector<Song>&)` to regroup by `sourceId`, rebuild merged views, and persist affected snapshots without exposing internal maps.
2. **Legacy Single-Directory `DiskUsageTree` Compatibility:**
   - Line `1125` of [FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp) builds a single-root `DiskUsageTree::buildSingle(rootStd, entries)` for ad-hoc single-folder scans.
   - **Required check:** Preserve `setDiskUsageTree(...)` or keep ad-hoc single-folder scan behavior verified by `TestFileManagerQt`.
3. **Config Recovery Reporting:**
   - Lines `276-289` of [FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp) emit the exact comma-separated list of `report.recoveredFiles` when corrupt JSON configs are recovered to defaults.
   - **Required `LibraryWorkspace` API:** Include `std::vector<std::string> recoveredConfigs` in `WorkspaceDrainResult`.
4. **Dual Event-Delivery Model:**
   - `tfm-tui` polls `drainCompleted()` every 50 ms; `FileManagerController` requires push wakeups (`Qt::QueuedConnection`) for both task progress (`taskTracker_.setObserver`) and completed scans/dups.
   - **Required `LibraryWorkspace` API:** Provide `setEventNotifier(std::function<void()>)` and `setTaskObserver(TaskTracker::ObserverFn)`, both invoked **outside** internal mutex locks and cleared first in `~LibraryWorkspace()`.

---

## 3. Step-by-Step Phase 1 Execution Checklist

### Step 1.1 — Record Zero-Qt Baseline
- Run clean build & full CTest with `-DWARNINGS_AS_ERRORS=ON -DENABLE_HARDENING=ON -DTFM_ENABLE_QT=OFF`.
- **Verify:** `248/248` tests pass (`0` warnings, `0` failures), including all `10` `TestTuiApp` tests and all `MediaCore` catalog/snapshot/indexer tests.

### Step 1.2 — Record Qt6 Baseline (In Qt-Enabled Environment)
- Run `ctest --test-dir build -R TestFileManagerQt --output-on-failure` with the Qt 6.4+ runtime library path configured.
- **Verify:** `TestFileManagerQt` passes `100%` (locks `setDataDir`, multi-source `DiskUsageTree`, SQLite + `.tfmsnap` round-trips, and auto-probe caching).

### Step 1.3 — Record Sanitizer & Static Compliance Baseline
- Run ASan + LSan + UBSan on `TestCliTui` and `TestMediaCore`.
- Run static checks:
  - `python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files apps/tui/TuiWorkspace.h apps/tui/TuiWorkspace.cpp --strict`
  - `python3 scripts/verify_function_lengths.py libs/MediaCore apps/tui tests`
  - `python3 scripts/verify_type_conversions.py libs/MediaCore apps/tui tests`
  - `python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict`
- **Verify:** `0` sanitizer errors, `0` leaks, `0` static audit errors.

### Step 1.4 — Freeze Persistence & Schema Compatibility Contract
- Confirm no wire-protocol or persisted-schema format changes occur across Phases 2–4:
  - `config.json`, `files.json`, `movies.json`, `tvShows.json`, `music.json` remain byte-compatible via `ModuleConfigStore`.
  - `catalog.sqlite` (schema v4) and `source_<id>.tfmsnap` (`TFMSNAP1` v2 + SHA-256) remain unchanged; no updates under `docs/protocols/` are required.
- **Verify:** `TestAppConfigAndSqliteScan`, `TestCatalogSnapshot`, and `TestTuiApp.PersistenceRoundTripRestoresSourcesAndCatalog` remain green across every phase.

---

## 4. Exit Criteria for Phase 1

Phase 1 is complete and Phase 2 may begin once:
- [ ] Zero-Qt CTest baseline is 100% green (`248/248`).
- [ ] Qt6 baseline (`TestFileManagerQt`) is verified green on a Qt 6.4+ host before Phase 4 starts.
- [ ] All 4 contract findings above (`replaceMovies`/`replaceShows`/`replaceSongs`, `recoveredConfigs`, `setEventNotifier`/`setTaskObserver`, `setDataDir`) are reflected in [library_workspace_plan.md](library_workspace_plan.md).
- [ ] Zero production files were modified during Phase 1.
