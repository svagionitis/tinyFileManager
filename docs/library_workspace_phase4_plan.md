# Phase 4 Implementation Plan: Migrate `FileManagerController` (`libs/FileManagerQt`) to `LibraryWorkspace`

Parent plan: [library_workspace_plan.md](library_workspace_plan.md)  
Prerequisite phases: [library_workspace_phase1_audit.md](library_workspace_phase1_audit.md), [library_workspace_phase2_plan.md](library_workspace_phase2_plan.md), [library_workspace_phase3_plan.md](library_workspace_phase3_plan.md)

## Objective

Refactor [FileManagerController.h](../libs/FileManagerQt/FileManagerController.h) and [FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp) to delegate multi-source config persistence, SQLite/snapshot caching, background source scanning, media indexing, exact duplicate scanning, and `DiskUsageTree` aggregation to Tier 1 [LibraryWorkspace.h](../libs/MediaCore/LibraryWorkspace.h), eliminating ~300+ lines of duplicated orchestration while preserving 100% of existing Qt signals, `Q_INVOKABLE` APIs, `QAbstractItemModel` bindings, and `TestFileManagerQt` behavior.

---

## 1. Architecture & Thread-Bridging Design

### ASCII Delegation & Signal Bridge

```
+-------------------------------------------------------------------------------+
|               FileManagerController <-> LibraryWorkspace BRIDGE               |
|                                                                               |
|  [apps/gui-qt: MainWindow, DataSourcesDialog, StorageMapWidget]               |
|         │  (unchanged Q_INVOKABLE calls & Qt signal connections)              |
|         ▼                                                                     |
|  [libs/FileManagerQt: FileManagerController (Tier 2 Qt6 Adapter)]             |
|     ├─ Owns: QAbstractItemModel adapters (file/movie/tv/music/source/dup/task)|
|     ├─ Owns: Qt-only workers (sync, live ASR, media dups, bulk edit)          |
|     ├─ Owns: tfm::media::LibraryWorkspace workspace_{fs_, configDir}          |
|     │                                                                         |
|     ├─ setEventNotifier ──► QMetaObject::invokeMethod(..., QueuedConnection)  |
|     │                           └──► onWorkspaceEvents() on GUI thread:       |
|     │                                 1. drainCompleted()                     |
|     │                                 2. sync QAbstractItemModels             |
|     │                                 3. emit scanCompleted / diskUsageUpdated|
|     │                                    / duplicatesUpdated / statusChanged  |
|     └─ setTaskObserver  ──► QMetaObject::invokeMethod(..., QueuedConnection)  |
|                                 └──► refreshTaskModel() -> emit tasksChanged  |
+-------------------------------------------------------------------------------+
```

### Mermaid Qt Event-Loop Bridge

```mermaid
sequenceDiagram
    participant GUI as Qt GUI Thread (FileManagerController)
    participant LW as Tier 1 LibraryWorkspace
    participant W as Worker Thread (TaskScheduler)

    GUI->>LW: scanAllSources() / scanExactDups()
    LW->>W: submit background job
    W->>LW: push CompletedScan -> notifyEventReady()
    LW-->>GUI: QMetaObject::invokeMethod(onWorkspaceEvents, QueuedConnection)
    GUI->>LW: drainCompleted()
    GUI->>GUI: update fileModel_, movieModel_, tvShowModel_, musicModel_, dataSourceModel_
    GUI-->>GUI: emit scanCompleted / diskUsageUpdated / duplicatesUpdated / statusChanged
    Note over GUI,LW: Destructor clears notifier & observer before destroying models
```

---

## 2. Exact Member & Method Migration Map

### Members Removed From `FileManagerController` (Delegated to `workspace_`)
- `sourceRegistry_` (`DataSourceRegistry`)
- `perSourceFiles_`, `perSourceMovies_`, `perSourceShows_`, `perSourceMusic_`
- `moduleConfigs_` (`ModuleConfigBundle`)
- `sqliteStore_` (`SqliteCatalogStore`)
- `configDir_`, `dataDir_`, `configPath_`, `catalogDbPath_` (read from `workspace_.configPath()` / `workspace_.catalogDbPath()`)
- Private helpers: `loadPersistedCatalog()`, `saveSources()`, `saveSourceSnapshot(std::uint64_t)`

### Members Preserved in `FileManagerController`
- All `QAbstractItemModel` adapters (`fileModel_`, `movieModel_`, `tvShowModel_`, `mediaFilesModel_`, `musicModel_`, `dataSourceModel_`, `taskListModel_`, `duplicateModel_`, `subtitleModel_`, `artworkModel_`, `trailerModel_`, `conflictModel_`, `syncPlanModel_`).
- All Qt signals (`scanCompleted`, `statusChanged`, `tasksChanged`, `scanSettingsChanged`, `duplicatesUpdated`, `diskUsageUpdated`, `selectedDetailsChanged`, `bulkEditCompleted`, `syncCompleted`, `syncPlanUpdated`, `liveCueReady`).
- `scheduler_` and `taskTracker_` for non-workspace Qt jobs (folder/MQTT sync, live Whisper ASR, media perceptual duplicates, bulk edits); `refreshTaskModel()` merges `workspace_.tasksSnapshot()` and local `taskTracker_.snapshot()`.
- Optional ad-hoc single-folder `DiskUsageTree` fallback for `scanDirectory(rootDir)` (line `1125` of [FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp)) so single-folder storage tests remain untouched.

### Method-by-Method Delegation Table

| `FileManagerController` Method | New Implementation |
| :--- | :--- |
| Constructor | Initialize `workspace_{fs_, PlatformPaths::configDir()}`, attach `setEventNotifier` and `setTaskObserver` via `Qt::QueuedConnection`, call `applyDrainResult(workspace_.loadCatalog())`. |
| Destructor | Call `workspace_.setEventNotifier(nullptr)`, `workspace_.setTaskObserver(nullptr)`, `taskTracker_.setObserver(nullptr)`, `workspace_.cancelAllTasks()`, `taskTracker_.cancelAll()`, `scheduler_.shutdown()`. |
| `setDataDir(dirPath)` | Call `applyDrainResult(workspace_.setDataDir(dirStd))` and refresh models + `diskUsageUpdated()`. |
| `addDataSource(rootDir, kind)` | Call `workspace_.addSource(rootUtf8, kind)`; if true, update `dataSourceModel_.setSources(workspace_.sources())`. |
| `removeDataSource(row)` | Call `workspace_.removeSource(static_cast<std::size_t>(row))`; if true, call `syncModelsFromWorkspace()`. |
| `scanAllSources()` | Call `workspace_.setScanSettings(scanSettings_)`; submit via `workspace_.scanAllSources()`; emit `statusChanged(...)`. |
| `startExactDupScan(strategy)` | Call `workspace_.scanExactDups(strategy)`; emit `statusChanged(...)`. |
| `updateScanSettings(settings)` | Update `scanSettings_`, call `workspace_.setScanSettings(settings)`, emit `scanSettingsChanged()`. |
| `updateMediaScanSettings(settings)` | Update `mediaScanSettings_`, call `workspace_.setMediaScanSettings(settings)`. |
| `cancelTask(id)` / `cancelAllTasks()` | Forward to both `workspace_` and local `taskTracker_`. |
| `diskUsageTree()` / `diskUsageRoot()` / drill methods | Delegate to `workspace_` (unless ad-hoc single-folder tree is active) and emit `diskUsageUpdated()`. |
| 7 in-place edit sites (lines `561`, `639`, `726`, `824`, `1355`, `1387`, `1419`) | Replace manual `perSource*` regrouping + `saveSourceSnapshot(kv.first)` with `workspace_.replaceMovies(...)` / `replaceShows(...)` / `replaceSongs(...)` + `syncModelsFromWorkspace()`. |

---

## 3. Step-by-Step Execution Plan (Requires Qt 6.4+ Host)

### Step 4.1 — Characterization Lock Before Editing
- Run `ctest --test-dir build -R TestFileManagerQt --output-on-failure` on a Qt 6.4+ host and confirm 100% pass.
- Verify [TestFileManagerQt.cpp](../tests/FileManagerQtTests/TestFileManagerQt.cpp) covers:
  1. `setDataDir` reload of SQLite + `.tfmsnap` catalogs
  2. Multi-source `addDataSource` / `removeDataSource` / `scanAllSources` updating `diskUsageTree()`
  3. Corrupt config recovery status message (`recoveredConfigs`)
  4. In-place metadata edits persisting across reload
- Add any missing characterization test before modifying production code.
- **Verify:** All `TestFileManagerQt` tests pass before refactoring.

### Step 4.2 — Wire `LibraryWorkspace` Into `FileManagerController`
- Add `tfm::media::LibraryWorkspace workspace_` and private helpers `onWorkspaceEvents()`, `applyDrainResult(const tfm::media::WorkspaceDrainResult&)`, and `syncModelsFromWorkspace()` to [FileManagerController.h](../libs/FileManagerQt/FileManagerController.h) and [FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp).
- Replace delegated methods and the 7 in-place mutation sites per Section 2.
- Remove now-unused private members and helpers (`sourceRegistry_`, `perSource*`, `sqliteStore_`, `loadPersistedCatalog`, `saveSources`, `saveSourceSnapshot`).
- **Verify:** `FileManagerQt`, `tfm-gui`, and `TestFileManagerQt` compile with zero warnings under `-Wall -Wextra -pedantic -Werror`.

### Step 4.3 — Edge-Case & Regression Verification
- Add targeted Qt-adapter edge-case tests in [TestFileManagerQt.cpp](../tests/FileManagerQtTests/TestFileManagerQt.cpp):
  - Destroy `FileManagerController` while `scanAllSources()` is in flight (must not deliver queued lambdas to a destroyed `QObject`).
  - Corrupt `files.json` under `setDataDir()` emits `statusChanged` listing recovered filenames from `recoveredConfigs`.
  - Removing the last source clears `fileModel_`, `movieModel_`, `tvShowModel_`, `musicModel_`, and `diskUsageTree()` cleanly.
- Run full CTest suite (both Qt-enabled and zero-Qt builds), ASan + UBSan, and all static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`).
- **Verify:** 100% pass rate across all suites with zero regressions and net reduction of ~300+ duplicated lines.

---

## 4. Exit Criteria (Completed)

- [x] `TestFileManagerQt` passes 100% (`13/13` tests) with zero weakened assertions.
- [x] Zero duplicated `DataSourceRegistry`, `SqliteCatalogStore`, `CatalogSnapshotCodec`, or `perSource*` persistence logic remains in [FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp).
- [x] All `apps/gui-qt` widgets and `tfm-gui` compile and run unchanged against `FileManagerController`.
- [x] Full CTest suite (`255/255`), sanitizers, and static compliance scripts pass with zero warnings and zero errors.
