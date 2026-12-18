# Implementation Plan: Promote `TuiWorkspace` to Shared Tier 1 `LibraryWorkspace` in `MediaCore`

## Current State & Problem

Following [tui_multi_source_and_tabs_plan.md](tui_multi_source_and_tabs_plan.md), `tfm-tui` initially added interactive multi-source management backed by `apps/tui/TuiWorkspace.h` and `apps/tui/TuiWorkspace.cpp` (now promoted to [LibraryWorkspace.h](../libs/MediaCore/LibraryWorkspace.h) and [LibraryWorkspace.cpp](../libs/MediaCore/LibraryWorkspace.cpp)).

However, the core multi-source orchestration pipeline was duplicated in two places:
1. `apps/tui/TuiWorkspace.cpp` (now replaced by [LibraryWorkspace.cpp](../libs/MediaCore/LibraryWorkspace.cpp)) — used by `tfm-tui` (`TuiCore`).
2. [libs/FileManagerQt/FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp) — used by `tfm-gui` (`FileManagerQt`).

Both independently implement:
- `ModuleConfigStore::loadAll` / `saveAll` and `DataSourceRegistry` sync
- `SqliteCatalogStore` + `CatalogSnapshotCodec` (`.tfmsnap`) load/save/merge
- Per-source `Files` / `Movies` / `TvShows` / `Music` maps, merged views, and `DiskUsageTree::build`
- Background `TaskScheduler` + `TaskTracker` workers running `FileScanner::scanWithSettings`, `MediaLibraryIndexer`, and `ExactDuplicateFinder`

## Goal

Promote `TuiWorkspace` into a shared, zero-Qt **Tier 1** `tfm::media::LibraryWorkspace` inside `libs/MediaCore`, remove `apps/tui/TuiWorkspace.{h,cpp}`, and have `tfm-tui`, `tfm-gui` (`FileManagerController`), and optionally `tfm-cli` (`CliApp`) all delegate to one single source of truth.

---

## Why `LibraryWorkspace` Belongs in `MediaCore` (and Not `FileCore`)

1. **Dependency Direction (No Circular Dependencies):**
   - `FileCore` is the bottom foundation library: [libs/FileCore/CMakeLists.txt](../libs/FileCore/CMakeLists.txt) links **only** `Threads::Threads` (zero SQLite, zero media entities, zero catalog/config types).
   - `MediaCore` builds directly on top of `FileCore` and SQLite3: [libs/MediaCore/CMakeLists.txt](../libs/MediaCore/CMakeLists.txt) links `PUBLIC FileCore` and `PRIVATE tfm_sqlite3`.
   - `LibraryWorkspace` depends directly on `MediaCore` types (`DataSourceRegistry`, `ModuleConfigStore`, `SqliteCatalogStore`, `CatalogSnapshotCodec`, `MediaLibraryIndexer`, `Movie`, `TvShow`, `Song`, `MediaScanSettings`) **and** `FileCore` primitives (`IFileSystem`, `FileScanner`, `DiskUsageTree`, `ExactDuplicateFinder`, `TaskScheduler`, `TaskTracker`).
   - Placing `LibraryWorkspace` in `FileCore` would introduce a `FileCore <-> MediaCore` circular dependency, which static linking forbids without collapsing `MediaCore` into `FileCore`.
2. **Domain & Responsibility Boundary:**
   - **`FileCore`** owns domain-agnostic filesystem and concurrency primitives (scanning, hashing, streaming copy, exact duplicates, treemaps, task pool, logging). It knows nothing about movies, TV shows, music, JSON module configs, or SQLite catalogs.
   - **`MediaCore`** owns the library catalog domain (`DataSourceKind`, `DataSourceRegistry`, `ModuleConfigBundle`, `SqliteCatalogStore`, `MediaLibraryIndexer`). `LibraryWorkspace` is the coordinator of those exact `MediaCore` components.
3. **Minimal Downstream Footprint:**
   - Other Tier 1 libraries (`SyncCore`, `ScraperCore`) and low-level tests depend on `FileCore` without needing SQLite, media probing, or catalog persistence. Keeping `LibraryWorkspace` in `MediaCore` preserves `FileCore`'s minimal dependency footprint, fast incremental builds, and clean layer isolation.

### ASCII Dependency Hierarchy

```
FileCore (OS/FS, Scanner, Hasher, DiskUsageTree, ExactDup, TaskScheduler)
    ▲
    │ PUBLIC
MediaCore (+ SQLite3, DataSourceRegistry, ModuleConfigStore, MediaLibraryIndexer,
           CatalogSnapshotCodec, Movie/TvShow/Song, LibraryWorkspace)
    ▲
    │
Apps / Adapters (tfm-tui, tfm-cli, FileManagerQt -> tfm-gui)
```

### Mermaid Dependency Hierarchy

```mermaid
flowchart BT
    FC["libs/FileCore (Threads only: FS, Scanner, Hasher, DiskUsageTree, TaskScheduler)"]
    MC["libs/MediaCore (+ SQLite3, DataSourceRegistry, MediaLibraryIndexer, LibraryWorkspace)"]
    APPS["Apps &amp; Adapters (tfm-tui, tfm-cli, FileManagerQt -> tfm-gui)"]
    FC -->|"PUBLIC"| MC
    MC --> APPS
```

---

## Architecture Overview

### ASCII Architecture

```
+-------------------------------------------------------------------------------+
|              CONSOLIDATED TIER 1 LibraryWorkspace ARCHITECTURE                |
|                                                                               |
|  [Tier 3: tfm-tui]         [Tier 3: tfm-cli]       [Tier 3: tfm-gui (Qt6)]    |
|   TuiApp / TuiState         CliApp                  MainWindow                |
|   (polls drainCompleted)    (blocking / waitIdle)          │                  |
|         │                         │                 [Tier 2: FileManagerQt]   |
|         │                         │                  FileManagerController    |
|         │                         │                  (eventNotifier -> Qt)    |
|         └────────────┬────────────┴────────────────────────┘                  |
|                      ▼                                                        |
|  [Tier 1: libs/MediaCore :: LibraryWorkspace (Strictly Zero Qt)]              |
|     ├─ DataSourceRegistry + ModuleConfigStore (config.json & module JSONs)    |
|     ├─ SqliteCatalogStore + CatalogSnapshotCodec (catalog.sqlite / .tfmsnap)  |
|     ├─ Per-source maps + merged views (Files, Movies, TvShows, Songs)         |
|     ├─ DiskUsageTree (multi-root hierarchy + drill-down/up)                   |
|     ├─ TaskScheduler + TaskTracker (worker pool + cooperative cancellation)   |
|     └─ Mutex-guarded completion queue (drainCompleted() + setEventNotifier()) |
+-------------------------------------------------------------------------------+
```

### Mermaid Architecture

```mermaid
flowchart TD
    TUI["apps/tui (TuiApp / TuiCore)"] -->|"poll drainCompleted()"| WS["libs/MediaCore :: LibraryWorkspace"]
    CLI["apps/cli (CliApp / CliCore)"] -->|"waitIdle() + drainCompleted()"| WS
    GUI["apps/gui-qt (MainWindow)"] --> QT["libs/FileManagerQt (FileManagerController)"]
    QT -->|"setEventNotifier() -> Qt::QueuedConnection"| WS

    WS --> CFG["DataSourceRegistry + ModuleConfigStore"]
    WS --> DB["SqliteCatalogStore + CatalogSnapshotCodec"]
    WS --> IDX["FileScanner + MediaLibraryIndexer + ExactDuplicateFinder"]
    WS --> TREE["DiskUsageTree"]
    WS --> POOL["TaskScheduler + TaskTracker"]
```

---

## Key Deltas From Existing `TuiWorkspace` -> `tfm::media::LibraryWorkspace`

`TuiWorkspace` already provides ~85% of the required behavior. Promoting it to `libs/MediaCore` requires only targeted generalizations:

| Capability | Existing `TuiWorkspace` | Promoted `tfm::media::LibraryWorkspace` |
| :--- | :--- | :--- |
| **Namespace & location** | `tfm::tui` in `apps/tui` | `tfm::media` in `libs/MediaCore` ([CMakeLists.txt](../libs/MediaCore/CMakeLists.txt)) |
| **Completion delivery** | Polling only (`drainCompleted()`) | Polling (`drainCompleted()`) **plus** optional `setEventNotifier(std::function<void()>)` invoked outside the lock for push-based Qt hosts |
| **Task progress wakeup** | Polled on 50 ms TUI tick | `setTaskObserver(TaskTracker::ObserverFn)` bridged to `TaskTracker::setObserver` for live Qt progress bar updates |
| **Data dir switching** | Fixed at construction | Add `setDataDir(std::string dirPath)` + `configPath()` + `catalogDbPath()` (matches `FileManagerController::setDataDir`) |
| **Config recovery info** | Collapsed into status string | Return `std::vector<std::string> recoveredConfigs` in `WorkspaceDrainResult` so GUI/TUI format messages appropriately |
| **Media scan settings** | Read from `ModuleConfigBundle` | Add `updateMediaScanSettings(const MediaScanSettings&)` and `moduleConfigs()` accessor for GUI Settings dialog |
| **UI formatting** | `formatSourceLines()` on workspace | Moved out of Tier 1 into `apps/tui/TuiApp.cpp` (pure presentation belongs in Tier 3) |

---

## Phased Implementation Plan

### Phase 1 — Baseline & Blast-Radius Audit *(Completed)*
- Detailed checklist and full call-site inventory: [library_workspace_phase1_audit.md](library_workspace_phase1_audit.md).
- Confirm green baseline on both zero-Qt (`248/248` CTest) and Qt (`TestFileManagerQt`) suites.
- Audit all references to `TuiWorkspace` (`apps/tui/`, `tests/CliTuiTests/TestTuiApp.cpp`) and all source/scan/snapshot/mutation call sites in [FileManagerController.h](../libs/FileManagerQt/FileManagerController.h) and [FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp).
- **Verify:** Full CTest suite passes with zero warnings before editing.

### Phase 2 — Introduce `LibraryWorkspace` in `libs/MediaCore` *(Completed)*
- Detailed design, lock-order diagram, and verification matrix: [library_workspace_phase2_plan.md](library_workspace_phase2_plan.md).
- Create co-located [LibraryWorkspace.h](../libs/MediaCore/LibraryWorkspace.h) and [LibraryWorkspace.cpp](../libs/MediaCore/LibraryWorkspace.cpp), and add them to [libs/MediaCore/CMakeLists.txt](../libs/MediaCore/CMakeLists.txt).
- Port the tested logic from `apps/tui/TuiWorkspace.cpp` into `tfm::media::LibraryWorkspace` ([LibraryWorkspace.cpp](../libs/MediaCore/LibraryWorkspace.cpp)):
  1. `loadCatalog()`, `setDataDir(std::string)`, `addSource(...)`, `removeSource(...)`, `toggleSource(...)`, `scanAllSources()`, `scanExactDups(...)`, `cancelAllTasks()`, `waitIdle()`, `drainCompleted()`, `drillDownStorage(...)`, `drillUpStorage(...)`.
  2. Add `replaceMovies(const std::vector<Movie>&)`, `replaceShows(const std::vector<TvShow>&)`, and `replaceSongs(const std::vector<Song>&)` to regroup mutated entities by `sourceId`, rebuild merged views, and persist affected snapshots (covering the 7 in-place mutation call sites identified in Phase 1).
  3. Add `setEventNotifier(std::function<void()> cb)` invoked **outside** `queueMutex_` after pushing any completed scan or duplicate report.
  4. Add `setTaskObserver(tfm::file::TaskTracker::ObserverFn cb)` and `cancelTask(std::uint64_t id)` for per-task GUI controls.
  5. Add `updateMediaScanSettings(const MediaScanSettings&)` and `recoveredConfigs` in `WorkspaceDrainResult`.
  6. Keep destructor shutdown strictly ordered: clear notifier/observer -> `taskTracker_.cancelAll()` -> `scheduler_.shutdown()` -> `sqliteStore_.close()`.
- Add comprehensive Tier 1 unit, MC/DC boundary, fault-injection, and concurrency tests in [TestLibraryWorkspace.cpp](../tests/MediaCoreTests/TestLibraryWorkspace.cpp) (registered in [tests/MediaCoreTests/CMakeLists.txt](../tests/MediaCoreTests/CMakeLists.txt)):
  - Source add/toggle/remove, empty/whitespace/NUL/duplicate rejection, out-of-range indices.
  - Multi-source scan (`GenericFiles`, `Movies`, `TvShows`, `Music`), prior `TechInfo` reuse, `CatalogSnapshotCodec::merge*` preservation of user edits.
  - `setEventNotifier` fires on worker completion without deadlocking if callback calls `drainCompleted()` or queries state.
  - `setDataDir` switches persistence roots cleanly and reloads catalogs.
  - Storage drill-down/up boundary cases (empty tree, root, leaf, out-of-range).
  - I/O fault injection (corrupt config recovery reported in `recoveredConfigs`, unreadable scan root).
  - Destroy-while-scanning and cancel-mid-scan stress tests.
- **Verify:** `TestLibraryWorkspace` passes under CTest, ASan, and UBSan (and TSan where supported).

### Phase 3 — Repoint `tfm-tui` to `LibraryWorkspace` and Remove `TuiWorkspace` *(Completed)*
- Detailed wiring diagram and file-by-file checklist: [library_workspace_phase3_plan.md](library_workspace_phase3_plan.md).
- Update [TuiApp.h](../apps/tui/TuiApp.h), [TuiApp.cpp](../apps/tui/TuiApp.cpp), [main.cpp](../apps/tui/main.cpp), and [TestTuiApp.cpp](../tests/CliTuiTests/TestTuiApp.cpp) to replace `tfm::tui::TuiWorkspace` with `tfm::media::LibraryWorkspace`.
- Move `formatSourceLines(const std::vector<tfm::media::ManagedDataSource>&)` into an anonymous-namespace helper in [TuiApp.cpp](../apps/tui/TuiApp.cpp).
- Delete `apps/tui/TuiWorkspace.h` and `apps/tui/TuiWorkspace.cpp` and remove them from [apps/tui/CMakeLists.txt](../apps/tui/CMakeLists.txt).
- **Verify:** All 10 existing tests in [TestTuiApp.cpp](../tests/CliTuiTests/TestTuiApp.cpp) pass without weakening any assertion, and `tfm-tui` builds with zero warnings and zero Qt dependencies.

### Phase 4 — Migrate `FileManagerController` (`libs/FileManagerQt`) to `LibraryWorkspace` *(Completed)*
*(Can be landed as a follow-up PR on a Qt 6.4+ host to keep blast radius isolated.)*
- Detailed Qt signal bridge, member migration map, and step-by-step plan: [library_workspace_phase4_plan.md](library_workspace_phase4_plan.md).
- Add characterization tests in `tests/FileManagerQtTests/` locking existing `FileManagerController` signals, models, and `setDataDir` behavior.
- In [FileManagerController.h](../libs/FileManagerQt/FileManagerController.h) and [FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp):
  - Own a `tfm::media::LibraryWorkspace workspace_{fs_, configDir_}`.
  - Wire `workspace_.setEventNotifier([this]() { QMetaObject::invokeMethod(this, [this]() { onWorkspaceEvents(); }, Qt::QueuedConnection); })`.
  - Wire `workspace_.setTaskObserver([this]() { QMetaObject::invokeMethod(this, [this]() { refreshTaskModel(); }, Qt::QueuedConnection); })`.
  - Delegate `loadPersistedCatalog()`, `setDataDir()`, `addDataSource()`, `removeDataSource()`, `scanAllSources()`, `startExactDupScan()`, `cancelTask()`, `cancelAllTasks()`, and `DiskUsageTree` reads to `workspace_`, keeping `QAbstractItemModel` syncing and Qt signal emission in `onWorkspaceEvents()`.
  - Remove duplicated `sourceRegistry_`, `perSource*` maps, `sqliteStore_`, `saveSources()`, and `saveSourceSnapshot()` from `FileManagerController`.
- **Verify:** All `TestFileManagerQt` tests pass with zero regressions and net reduction of ~300+ duplicated lines.

### Phase 5 — Optional `tfm-cli` (`apps/cli`) Reuse *(Completed)*
- Detailed `sources` subcommand spec, ASCII/Mermaid flow, and edge-case test plan: [library_workspace_phase5_plan.md](library_workspace_phase5_plan.md).
- Reuse `tfm::media::LibraryWorkspace` in [CliApp.cpp](../apps/cli/CliApp.cpp) for persistent source management (`sources list/add/remove/toggle/scan`) and unified catalog scanning.
- **Verify:** `TestCliApp` and `TestCliParser` pass with zero regressions.

### Phase 6 — Full Compliance & Verification Gate *(Completed)*
- Detailed multi-axis verification matrix, ASCII/Mermaid gate pipeline, and exact commands: [library_workspace_phase6_plan.md](library_workspace_phase6_plan.md).
- Run full CTest suite (`ctest --test-dir build --output-on-failure`) with zero warnings and 100% pass.
- Run ASan + LSan + UBSan (and TSan where kernel ASLR permits).
- Run all static compliance scripts:
  - `python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files <changed> --strict`
  - `python3 scripts/verify_function_lengths.py libs apps tests`
  - `python3 scripts/verify_type_conversions.py libs apps tests`
  - `python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict`

---

## Safety & Compliance Invariants

- Strictly zero Qt in `libs/MediaCore` and `apps/tui` (`enforce_zero_qt`).
- Explicit `<cstdint>` / `<cstddef>` with `std::` qualification (strict IWYU).
- Explicit `static_cast` for all signed/unsigned conversions (`INT31-C` / MISRA 7.0.6).
- All function names `< 30` characters; `{}` on all `if` statements; `[[nodiscard]]` on status/query returns; Doxygen templates on all public APIs.
- No raw `new`/`delete`; notifier/observer callbacks always invoked outside mutex locks to prevent lock-order inversion.
