# Phase 2 Implementation Plan: Introduce `LibraryWorkspace` in `libs/MediaCore`

Parent plan: [library_workspace_plan.md](library_workspace_plan.md)  
Prerequisite audit: [library_workspace_phase1_audit.md](library_workspace_phase1_audit.md)

## Objective

Introduce a zero-Qt, thread-safe **Tier 1** multi-source coordinator `tfm::media::LibraryWorkspace` in [LibraryWorkspace.h](../libs/MediaCore/LibraryWorkspace.h) and [LibraryWorkspace.cpp](../libs/MediaCore/LibraryWorkspace.cpp) (registered in [libs/MediaCore/CMakeLists.txt](../libs/MediaCore/CMakeLists.txt)), backed by deterministic edge-case, fault-injection, persistence, and concurrency tests in [TestLibraryWorkspace.cpp](../tests/MediaCoreTests/TestLibraryWorkspace.cpp).

---

## 1. Public API & Data Contract

### `WorkspaceDrainResult`
Returned by `loadCatalog()`, `setDataDir()`, and `drainCompleted()`:
- `bool sourcesChanged{false}` — source registry or per-source item counts changed.
- `bool catalogChanged{false}` — merged `files()`, `movies()`, `shows()`, or `songs()` changed.
- `bool dupsChanged{false}` — `exactDupReport()` updated.
- `bool storageChanged{false}` — `diskUsageTree()` rebuilt.
- `std::string statusText{}` — human-readable status headline for UI status bars.
- `std::vector<std::string> recoveredConfigs{}` — filenames of any corrupt JSON module configs reset to defaults.

### `LibraryWorkspace` Methods (All `< 30` Characters)

| Group | Methods | Invariants |
| :--- | :--- | :--- |
| **Lifecycle** | `LibraryWorkspace(IFileSystem&, std::string configDir = "")`, `~LibraryWorkspace()` | Non-copyable, non-movable; destructor clears observers before cancelling tasks and joining `TaskScheduler`. |
| **Observers** | `setEventNotifier(EventNotifierFn)`, `setTaskObserver(TaskTracker::ObserverFn)` | Invoked **outside** internal mutexes to prevent lock-order inversion. |
| **Persistence** | `setDataDir(std::string)`, `loadCatalog()`, `configPath()`, `catalogDbPath()` | Trims `dirPath`; empty `configDir` disables disk persistence cleanly for offline/in-memory mode. |
| **Source CRUD** | `addSource(std::string_view, DataSourceKind)`, `removeSource(std::size_t)`, `toggleSource(std::size_t)` | Rejects empty, whitespace-only, NUL-containing, duplicate paths, and out-of-range indices; purges SQLite + `.tfmsnap` on removal. |
| **Background Work** | `scanAllSources()`, `scanExactDups(ExactCompareStrategy)`, `cancelTask(std::uint64_t)`, `cancelAllTasks()`, `waitIdle()`, `drainCompleted()` | Workers capture immutable value copies; UI/caller thread merges via `CatalogSnapshotCodec::merge*` and rebuilds `DiskUsageTree`. |
| **In-Place Edits** | `replaceMovies(...)`, `replaceShows(...)`, `replaceSongs(...)` | Regroups edited entities by `sourceId`, updates per-source maps, saves affected snapshots, and rebuilds merged views (covers all 7 Phase 1 `FileManagerController` mutation sites). |
| **Storage Navigation** | `drillDownStorage(std::size_t)`, `drillUpStorage()`, `diskUsageTree()`, `diskUsageRoot()` | Rejects empty tree, out-of-range child rows, leaf files, and parent ascent from root (`kInvalidDiskNode`). |
| **Settings & Reads** | `setScanSettings(...)`, `setMediaScanSettings(...)`, `sources()`, `files()`, `movies()`, `shows()`, `songs()`, `exactDupReport()`, `tasksSnapshot()`, `scanSettings()`, `mediaScanSettings()`, `moduleConfigs()` | All read accessors are `[[nodiscard]]` and `const`. |

---

## 2. Threading, Lock-Ordering & Shutdown Design

### ASCII Concurrency & Lock-Order Diagram

```
+-------------------------------------------------------------------------------+
|                   LibraryWorkspace THREAD & LOCK BOUNDARIES                   |
|                                                                               |
|  [Caller / UI Thread]                         [TaskScheduler Worker Threads]  |
|   scanAllSources() / scanExactDups() ───────►  scanWithSettings()             |
|                                                MediaLibraryIndexer::index*()  |
|                                                ExactDuplicateFinder::find()   |
|                                                       │                       |
|                                               lock(queueMutex_)               |
|                                                 push CompletedScan / DupScan  |
|                                               unlock(queueMutex_)             |
|                                                       │                       |
|                                               lock(notifierMutex_)            |
|                                                 copy cb = eventNotifier_      |
|                                               unlock(notifierMutex_)          |
|                                                       │                       |
|   drainCompleted() ◄────────────────────────  cb()  (invoked LOCK-FREE)       |
|     lock(queueMutex_) -> swap queues -> unlock                                |
|     merge snapshots -> saveSnapshot -> rebuildMerged -> saveSources           |
+-------------------------------------------------------------------------------+
```

### Mermaid Concurrency & Shutdown Flow

```mermaid
sequenceDiagram
    participant UI as Caller / UI Thread
    participant WS as LibraryWorkspace
    participant W as TaskScheduler Worker

    UI->>WS: scanAllSources()
    WS->>W: submit(value copies + CancelToken)
    W->>W: FileScanner + MediaLibraryIndexer
    W->>WS: lock(queueMutex_) -> push CompletedScan -> unlock
    W->>WS: lock(notifierMutex_) -> copy cb -> unlock
    W-->>UI: cb() outside all locks
    UI->>WS: drainCompleted()
    WS->>WS: swap queues -> merge* -> saveSnapshot -> rebuildMerged
    Note over UI,W: Destructor order: clear callbacks -> cancelAll -> shutdown -> close SQLite
```

---

## 3. Persistence & Snapshot Fallback Flow

1. **Config & Registry:** `ModuleConfigStore::loadAll` / `saveAll` under `<configDir>` with backups under `<configDir>/data/backup`; `ModuleConfigStore::rebuildRegistry` / `syncFromRegistry` keeps `DataSourceRegistry` synchronized with `files.json`, `movies.json`, `tvShows.json`, and `music.json`.
2. **Primary Catalog Store:** Opens `SqliteCatalogStore` at `<configDir>/data/catalog.sqlite` when `<configDir>/data` is writable on real OS storage.
3. **Deterministic Fallback:** When SQLite is unavailable (e.g., virtual `MockFileSystem` paths in unit tests), seamlessly falls back to SHA-256-verified `CatalogSnapshotCodec::save` / `load` at `<configDir>/data/scans/source_<id>.tfmsnap`.

---

## 4. Verification Matrix ([TestLibraryWorkspace.cpp](../tests/MediaCoreTests/TestLibraryWorkspace.cpp))

| Test Case | Invariants & Edge Cases Verified |
| :--- | :--- |
| `SourceCrudAndValidationEdgeCases` | Rejects `""`, `"   \t  "`, NUL-byte paths, duplicate paths; trims whitespace; handles out-of-range toggle/remove and scans with all sources disabled. |
| `EventNotifierAndTaskObserverFireWithoutDeadlock` | Verifies both callbacks fire on scan completion and re-entering `tasksSnapshot()` inside `eventNotifier` does not deadlock. |
| `ReplaceMoviesShowsSongsPersistsUserEditsAcrossReload` | Verifies `replaceMovies`, `replaceShows`, and `replaceSongs` persist `watched`, `playCount`, and `tags` across a full reload. |
| `SetDataDirSwitchesRootsAndRecoversCorruptConfig` | Injects invalid JSON in `files.json`, verifies `recoveredConfigs` is populated, and confirms switching `setDataDir("")` clears state cleanly. |
| `StorageDrillBoundariesAndUnreadableRootFault` | Verifies empty-tree drill/up returns `false`, `PermissionDenied` skips cleanly without crashing, and nonexistent root transitions task to `TaskState::Failed`. |
| `CancelMidScanAndDestroyWhileScanningAreSafe` | Uses `MockFileSystem::setListDirDelayMs(10U)` to test `cancelAllTasks()` mid-scan and destroying `LibraryWorkspace` while workers are in flight. |

---

## 5. Exit Criteria (Completed)

- [x] `libs/MediaCore/LibraryWorkspace.{h,cpp}` compiled with `-Wall -Wextra -pedantic -Werror`, hardening flags, and `enforce_zero_qt(MediaCore)`.
- [x] All 6 tests in [TestLibraryWorkspace.cpp](../tests/MediaCoreTests/TestLibraryWorkspace.cpp) pass under CTest and ASan + LSan + UBSan (`0` leaks, `0` errors).
- [x] Full CTest suite passes (`254/254`, `0` warnings).
- [x] Static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`) pass with `0` errors.
