# Implementation Plan: Interactive Multi-Source Management & Tab Population in `tfm-tui`

> **Status:** Implemented. In a subsequent consolidation, `TuiWorkspace` was promoted to Tier 1 `tfm::media::LibraryWorkspace` in `libs/MediaCore` (see [library_workspace_plan.md](library_workspace_plan.md) and [library_workspace_phase3_plan.md](library_workspace_phase3_plan.md)).

## Goal

Bring `tfm-tui` to functional parity with `tfm-gui` for managing one or more scan data sources interactively and populating all media, storage, and diagnostic tabs (**Files**, **Movies**, **TV Shows**, **Music**, **Tasks**, **Dups**, **Map**) using the existing zero-Qt Tier 1 Core libraries (`FileCore` and `MediaCore`) and the same persisted config/catalog format as the GUI.

---

## Architecture Overview

`apps/tui` (`TuiCore`) already links `FileCore`, `MediaCore`, `ScraperCore`, and `SyncCore` with `enforce_zero_qt`. Instead of duplicating Qt's `FileManagerController`, we introduce a pure C++17 `TuiWorkspace` collaborator inside `apps/tui` that mirrors the GUI's `FileManagerController` pipeline over injectable `IFileSystem&` and replaces `QMetaObject::invokeMethod` with a `std::mutex`-guarded completion queue drained on each 50 ms `TuiApp::run()` tick.

### ASCII Architecture

```
+-------------------------------------------------------------------------------+
|                         tfm-tui MULTI-SOURCE PIPELINE                         |
|                                                                               |
|  [User Input / CLI Args]                                                      |
|         │                                                                     |
|         ▼                                                                     |
|  [TuiController] (pure state machine: keybindings, modals, pending actions)   |
|         │                                                                     |
|         ▼                                                                     |
|  [TuiApp] (50ms event loop: render -> pollKey -> dispatch -> drainCompleted)  |
|         │                                                                     |
|         ▼                                                                     |
|  [TuiWorkspace] (zero-Qt collaborator over injectable IFileSystem&)           |
|     ├─ DataSourceRegistry + ModuleConfigStore (shared config.json / modules)  |
|     ├─ SqliteCatalogStore + CatalogSnapshotCodec (shared catalog.sqlite)      |
|     ├─ TaskScheduler + TaskTracker (background scan / probe / dup workers)    |
|     └─ Mutex-guarded CompletedWork queue (Files, Movies, TV, Music, Map, Dups)|
+-------------------------------------------------------------------------------+
```

### Mermaid Architecture

```mermaid
flowchart TD
    INPUT["CLI Args / Keyboard Input"] --> CTRL["TuiController (TuiState.cpp)"]
    CTRL -->|"TuiPendingAction"| APP["TuiApp Event Loop (TuiApp.cpp)"]
    APP -->|"add/remove/toggle/scan/dups"| WS["TuiWorkspace (apps/tui)"]
    WS --> REG["DataSourceRegistry &amp; ModuleConfigStore"]
    WS --> DB["SqliteCatalogStore / CatalogSnapshotCodec"]
    WS --> SCHED["TaskScheduler &amp; TaskTracker"]
    SCHED -->|"Worker Thread"| SCAN["FileScanner + MediaLibraryIndexer + ExactDuplicateFinder"]
    SCAN -->|"Mutex Queue"| WS
    WS -->|"drainCompleted() on UI tick"| APP
    APP -->|"Populate all tabs"| RENDER["TuiRenderer -> VirtualScreen"]
```

---

## Shared Persistence & Startup Behavior (GUI Parity)

| Aspect | Behavior |
| :--- | :--- |
| **Config & Sources** | Loaded/saved via `ModuleConfigStore::loadAll` / `saveAll` under `PlatformPaths::configDir()` so sources added in `tfm-tui` appear in `tfm-gui` and vice versa. |
| **Catalog Cache** | Loaded/saved via `SqliteCatalogStore` (`<configDir>/data/catalog.sqlite`) with fallback to `CatalogSnapshotCodec` (`<configDir>/data/scans/source_<id>.tfmsnap`). |
| **No CLI args (`tfm-tui`)** | Loads persisted sources and cached catalog immediately into all tabs. |
| **CLI args (`tfm-tui dir1 [dir2 ...]`)** | Loads persisted catalog, registers any new CLI directories as `DataSourceKind::GenericFiles` sources (deduplicated by `DataSourceRegistry`), and triggers an asynchronous scan of enabled sources on startup. |

---

## Interactive Keybindings & Modals

All existing keybindings remain unchanged (backward-compatible). New additive bindings:

| Context | Key | Action |
| :--- | :--- | :--- |
| **Global** | `o` | Open **Data Sources** manager modal (`TuiModalKind::DataSources`). |
| **Global** | `R` (Shift+R) | Rescan all enabled data sources in the background. |
| **Global** | `1`–`8` | Jump directly to tabs 1–8 (`Files`, `Movies`, `TV Shows`, `Music`, `Sync`, `Tasks`, `Dups`, `Map`). |
| **Data Sources Modal** | `Up` / `Down` | Move selection across configured sources. |
| **Data Sources Modal** | `a` | Open **Add Source** modal (`TuiModalKind::AddSource`). |
| **Data Sources Modal** | `Space` | Toggle selected source enabled (`[x]`) / disabled (`[ ]`). |
| **Data Sources Modal** | `d` / `Backspace` | Remove selected source (and purge its cached entries/snapshot). |
| **Data Sources Modal** | `Enter` | Trigger scan of all enabled sources and close modal. |
| **Data Sources Modal** | `Esc` | Close modal. |
| **Add Source Modal** | Printable ASCII / `Backspace` | Edit source directory path (bounded length, rejects NUL bytes). |
| **Add Source Modal** | `Tab` | Cycle `DataSourceKind`: `Files` -> `Movies` -> `TV Shows` -> `Music`. |
| **Add Source Modal** | `Enter` | Validate, add source via `DataSourceRegistry`, persist, and return to Data Sources modal. |
| **Add Source Modal** | `Esc` | Cancel and return to Data Sources modal. |
| **Map (`Storage`) Tab** | `Enter` / `Backspace` | Drill down into selected directory / navigate up to parent node in `DiskUsageTree`. |
| **Dups (`Duplicates`) Tab** | `x` | Start background exact duplicate scan across enabled sources. |
| **Tasks Tab** | `k` | Cancel all active background tasks. |

---

## Step-by-Step Implementation Plan

### Step 1 — Baseline Verification & Blast-Radius Audit
- Confirm clean build and green `ctest --test-dir build --output-on-failure` before editing.
- Audit all callers of `TuiApp`, `TuiState`, `TuiController`, `TuiRenderer` (primarily `apps/tui/` and `tests/CliTuiTests/`).
- **Verify:** Existing `TestTuiApp` and full CTest suite pass with zero warnings.

### Step 2 — Extend `TuiTypes.h` for Sources, Modals, and Pending Actions
- File: [TuiTypes.h](../apps/tui/TuiTypes.h)
- Add `TuiModalKind::DataSources` and `TuiModalKind::AddSource`.
- Add `TuiPendingAction` values: `AddSource`, `RemoveSource`, `ToggleSource`, `ScanAllSources`, `ScanExactDups`, `DrillDownStorage`, `DrillUpStorage`, `CancelTasks`.
- Add lightweight state fields to `TuiState`:
  - `std::vector<std::string> sourceLines{}` (display rows for the Data Sources modal)
  - `std::string inputPath{}` (buffered path in `AddSource` modal)
  - `tfm::media::DataSourceKind inputKind{tfm::media::DataSourceKind::GenericFiles}`
  - `std::size_t actionIndex{0U}` (selected source or storage row for pending action)
- Preserve all existing fields and default initializers so existing callers/tests compile without changes.
- **Verify:** `TuiCore` builds cleanly with zero warnings.

### Step 3 — Implement `TuiWorkspace` (Zero-Qt Multi-Source Engine)
- New co-located files: `apps/tui/TuiWorkspace.h` and `apps/tui/TuiWorkspace.cpp` (registered in [apps/tui/CMakeLists.txt](../apps/tui/CMakeLists.txt)).
- Constructor: `TuiWorkspace(tfm::file::IFileSystem& fs, std::string configDir = "")`.
- Responsibilities (mirroring [FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp) without Qt):
  1. `loadPersistedCatalog()`: loads `ModuleConfigStore`, rebuilds `DataSourceRegistry`, opens `SqliteCatalogStore` (if `configDir` non-empty), loads per-source snapshots, builds merged views and `DiskUsageTree`.
  2. `addSource(std::string_view rootPath, tfm::media::DataSourceKind kind)`: trims/validates path (non-empty, no NUL bytes), adds via `DataSourceRegistry`, upserts to SQLite, persists via `ModuleConfigStore::saveAll`.
  3. `removeSource(std::size_t index)` / `toggleSource(std::size_t index)`: updates registry, removes per-source maps & SQLite/snapshot data on removal, rebuilds merged views, saves config.
  4. `scanAllSources()`: submits one background task per enabled source to `TaskScheduler` tracked by `TaskTracker`:
     - Runs `FileScanner::scanWithSettings` with progress updates.
     - Runs `MediaLibraryIndexer::indexMovies` / `indexTvShows` / `indexMusic` / `indexAuto` (respecting `DataSourceKind` and `autoIndexMedia`) with prior `TechInfo` cache reuse.
     - Pushes completed per-source result onto a `std::mutex`-protected queue.
  5. `startExactDupScan()`: submits background `ExactDuplicateFinder::find` across enabled sources and pushes `ExactDupReport` onto the completion queue.
  6. `cancelAllTasks()` and destructor cleanup (`taskTracker_.cancelAll(); scheduler_.shutdown();`).
  7. `drainCompleted(...)`: merges completed scan/dup results on the UI thread, merges snapshots via `CatalogSnapshotCodec::merge*`, saves snapshots, rebuilds `DiskUsageTree::build(rootResults)`, and returns dirty flags so `TuiApp` refreshes tabs.
  8. Storage navigation helpers: `drillDownStorage(std::size_t rowIdx)` and `drillUpStorage()` tracking `diskUsageNodeIdx_` and child indices.
- **Verify:** Dedicated unit tests for `TuiWorkspace` over `MockFileSystem` pass under ASan, UBSan, and TSan.

### Step 4 — Extend `TuiController` State Machine & `TuiRenderer`
- Files: [TuiState.cpp](../apps/tui/TuiState.cpp), [TuiRenderer.cpp](../apps/tui/TuiRenderer.cpp).
- `TuiController::handleKey`:
  - Add direct tab shortcuts `1`–`6` (joining existing `7`, `8`).
  - Add `o` -> open `DataSources` modal; `R` -> `ScanAllSources`; `x` (on `Duplicates`) -> `ScanExactDups`; `Enter`/`Backspace` (on `Storage`) -> `DrillDownStorage`/`DrillUpStorage`; `k` (on `Tasks`) -> `CancelTasks`.
  - Add `handleDataSourcesKey` (`Up`, `Down`, `a`, `Space`, `d`/`Backspace`, `Enter`, `Esc`).
  - Add `handleAddSourceKey` (printable ASCII path editing up to 256 chars, `Backspace`, `Tab` to cycle `DataSourceKind`, `Enter` -> emit `AddSource`, `Esc` -> back to `DataSources`).
- `TuiRenderer::render`:
  - Render `DataSources` modal with dynamic height (up to `rows - 4`) and inline key hint bar (`a:Add Space:Toggle d:Del Enter:Scan Esc:Close`).
  - Render `AddSource` modal with `Path: <inputPath>_`, `Kind: [<label>] (Tab to switch)`, and `Enter:Add Esc:Cancel`.
  - Update bottom status bar hint to include `o:Sources R:Scan`.
- **Verify:** Deterministic `MockTerminal` state-machine and `VirtualScreen` rendering tests pass.

### Step 5 — Wire `TuiApp` Tabs & `main.cpp`
- Files: [TuiApp.h](../apps/tui/TuiApp.h), [TuiApp.cpp](../apps/tui/TuiApp.cpp), [main.cpp](../apps/tui/main.cpp).
- Keep existing `TuiApp(ITerminal&, TuiState)` constructor intact; add additive `TuiApp(ITerminal&, TuiState, TuiWorkspace* workspace)`.
- Add `TuiApp::loadFiles(...)`, `TuiApp::loadTvShows(...)`, and `TuiApp::loadTasks(...)` alongside existing `loadMovies`, `loadSongs`, `loadDiskUsage`, `loadExactDuplicates`, `loadMediaDuplicates`.
- In `TuiApp::run()` loop:
  - Every tick (including on `KeyKind::None` timeout), call `syncWorkspace()` to drain background completions, refresh `Tasks` tab from `TaskTracker::snapshot()`, and refresh affected tabs (`Files`, `Movies`, `TV Shows`, `Music`, `Storage`, `Duplicates`, `sourceLines`).
- In `TuiApp::executePendingAction()`:
  - Dispatch the new source/scan/dup/storage/task actions to `workspace_` (when non-null), updating `state_.statusText` and `state_.sourceLines`.
- Update [main.cpp](../apps/tui/main.cpp):
  - Instantiate `LocalFileSystem` and `TuiWorkspace{fs, PlatformPaths::configDir()}`.
  - Call `workspace.loadPersistedCatalog()`.
  - For each CLI argument `argv[1..argc-1]`, call `workspace.addSource(arg, DataSourceKind::GenericFiles)` (ignoring already-registered duplicates) and call `workspace.scanAllSources()`.
  - Launch `TuiApp{terminal, initial, &workspace}.run(0U)`.
- **Verify:** Manual smoke test (`tfm-tui /path/to/media` and `tfm-tui` with interactive `o` -> `a` -> `Enter`) populates all tabs.

### Step 6 — Comprehensive Testing & Compliance Verification Gate
- Expand [TestTuiApp.cpp](../tests/CliTuiTests/TestTuiApp.cpp) (without modifying or weakening any existing test) with deterministic tests over `MockFileSystem` + `MockTerminal`:
  1. Interactive multi-source add (`o` -> `a` -> type path -> `Tab` kind -> `Enter`), toggle (`Space`), remove (`d`).
  2. Scan populates `Files`, `Movies`, `TV Shows`, `Music`, `Storage` (`Map`), and `Tasks` tabs accurately for `GenericFiles`, `Movies`, `TvShows`, and `Music` sources.
  3. `Storage` tab drill-down (`Enter`) and parent navigation (`Backspace`).
  4. `Duplicates` tab exact duplicate scan (`x`) across multiple sources.
  5. Persistence round-trip: second `TuiWorkspace` on same mock `configDir` reloads sources and catalog.
  6. Negative/boundary tests: empty path rejected, duplicate path rejected, scan with 0 enabled sources reports status cleanly, task cancellation (`k`).
- Run full verification gate:
  - `ctest --test-dir build --output-on-failure` (100% pass, 0 warnings)
  - `./scripts/ci_sanitize_runner.sh all` (ASan, UBSan, TSan)
  - `python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files <changed> --strict`
  - `python3 scripts/verify_function_lengths.py libs apps/tui tests`
  - `python3 scripts/verify_type_conversions.py libs apps/tui tests`

---

## Key Decisions

1. **Shared persistence with GUI:** Reuse `PlatformPaths::configDir()` (`config.json` + `catalog.sqlite`) so sources configured in GUI and TUI stay in sync automatically.
2. **Path entry UX:** Start with direct path typing + `Tab` to switch source kind in the `Add Source` modal; an interactive directory browser tree can be added as a follow-up if desired.
