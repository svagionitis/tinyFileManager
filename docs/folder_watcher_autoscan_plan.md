# Implementation Plan: OS Folder Watcher & Auto-Scan

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [future_features.md](future_features.md) | [TaskScheduler.h](../libs/FileCore/TaskScheduler.h) | [AppConfig.h](../libs/MediaCore/AppConfig.h)

## 1. Objective & Scope

Add a cross-platform, zero-Qt **OS Folder Watcher & Auto-Scan** subsystem in `libs/FileCore`, wired into `AppConfig`, `FileManagerQt`, `tfm-gui`, and `tfm-cli`:

1. **Abstract `IFileWatcher` Seam (`libs/FileCore/IFileWatcher.h`):** Decouples OS notification drivers from debouncing, rescanning, and unit tests (`MockFileWatcher`).
2. **Cross-Platform `OsFileWatcher` (`libs/FileCore/OsFileWatcher.{h,cpp}`):**
   - **Windows (`_WIN32`):** Overlapped `ReadDirectoryChangesW` + manual-reset wakeup `HANDLE` (`WaitForMultipleObjects`), UTF-16 -> UTF-8 path normalization (`\` -> `/`), and `ERROR_NOTIFY_ENUM_DIR` -> `WatchEventKind::Overflow`.
   - **Linux (`__linux__`):** `inotify_init1(IN_NONBLOCK | IN_CLOEXEC)` + `eventfd` wakeup via `poll()`, bounded recursive watch tree, dynamic child-dir attachment on `IN_CREATE | IN_ISDIR`, and `IN_Q_OVERFLOW` -> `WatchEventKind::Overflow`.
3. **Deterministic `WatchDebouncer` (`libs/FileCore/WatchDebouncer.{h,cpp}`):** Coalesces bursts of filesystem writes (e.g., copying multi-GB `.mkv` files) using configurable `idleWindowMs` + `maxWaitMs` ceiling, and filters out transient/internal suffixes (`.tfm-part`, `.tfm.lock`, `.part`, `.tmp`, `.crdownload`) on a zero-heap `noexcept` path.
4. **RAII `FolderWatchService` (`libs/FileCore/FolderWatchService.{h,cpp}`):** Runs a single background watcher thread with instant `wakeUp()` + `join()` teardown, dispatching `DebouncedBatch` notifications to callers.
5. **Config, CLI & Qt Integration:** Persists `autoWatchEnabled` + `autoWatchDebounceMs` in `AppConfig` (`config.json`), adds `tfm-cli watch <dir...>`, wires automatic per-source rescans in `FileManagerController`, and exposes Auto-Watch controls in `ScanSettingsDialog`.

---

## 2. Architecture & Data Flow

```text
+-------------------------------------------------------------------------------+
|                   OS FOLDER WATCHER & AUTO-SCAN ARCHITECTURE                  |
|                                                                               |
|  [OS Kernel Layer]                                                            |
|    • Windows: ReadDirectoryChangesW (OVERLAPPED) + Wakeup Event HANDLE        |
|    • Linux  : inotify_init1(IN_NONBLOCK) + eventfd + poll()                   |
|         │                                                                     |
|         ▼                                                                     |
|  [Tier 1: libs/FileCore (Pure C++17, Zero Qt)]                                |
|    • IFileWatcher  <── OsFileWatcher (prod) / MockFileWatcher (tests)         |
|    • WatchDebouncer (idleWindowMs, maxWaitMs, zero-heap ignore filter)        |
|    • FolderWatchService (single RAII thread, wakeUp() on stop)                |
|         │  DebouncedBatch { watchId, rootPath, changedRelPaths, overflowed }  |
|         ├───────────────────────────────────────┐                             |
|         ▼                                       ▼                             |
|  [Tier 2: FileManagerController]         [Tier 3: tfm-cli watch <dir...>]     |
|    • Re-scans affected root on           • Emits JSON/text change batches     |
|      TaskScheduler                       • Supports --debounce-ms,            |
|    • Emits autoScanTriggered()             --max-events for headless jobs     |
+-------------------------------------------------------------------------------+
```

```mermaid
flowchart TD
    OS["OS Events (Win32 ReadDirectoryChangesW / Linux inotify)"] --> W["IFileWatcher / OsFileWatcher"]
    W --> SVC["FolderWatchService (RAII Worker Thread)"]
    SVC --> DEB["WatchDebouncer (Ignore Filter + Idle Window + Max Wait)"]
    DEB -->|Batch Ready| QT["FileManagerController -> TaskScheduler Rescan"]
    DEB -->|Batch Ready| CLI["tfm-cli watch -> JSON / Text Stream"]
    CFG["AppConfig (config.json)"] --> QT
    DLG["ScanSettingsDialog"] --> CFG
```

---

## 3. Detailed Implementation Steps

### Step 1 — `IFileWatcher` Seam & `WatchDebouncer` (`libs/FileCore/`)
- **`IFileWatcher.h`:**
  - `WatchEventKind` (`Created`, `Modified`, `Removed`, `Renamed`, `Overflow`).
  - `WatchError` (`Ok`, `InvalidPath`, `AlreadyWatching`, `NotWatching`, `LimitReached`, `OsError`).
  - `WatchEvent`, `WatchConfig`, and pure virtual `IFileWatcher` (`addWatch`, `removeWatch`, `clearWatches`, `pollEvents`, `wakeUp`).
- **`WatchDebouncer.{h,cpp}`:**
  - `DebounceConfig` (`idleWindowMs = 3000`, `maxWaitMs = 30000`, `maxPathsPerBatch = 1024U`, `ignoreSuffixes`).
  - `isIgnoredPath(std::string_view relPath) const noexcept` — zero-heap ASCII suffix/filename matcher (`STR37-C` / `ERR55-CPP`) skipping `.tfm.lock`, `.tfm-part`, `.tfm-part.meta`, `.tmp`, `.part`, `.crdownload`, and `..` paths.
  - `ingest(const WatchEvent& ev, std::int64_t nowMs)` — tracks `firstEventMs`, `lastEventMs`, deduplicated `changedRelPaths` (capped at `maxPathsPerBatch`, setting `overflowed = true` if exceeded or on `WatchEventKind::Overflow`).
  - `flushReady(std::int64_t nowMs)` — flushes any root where `(nowMs - lastEventMs >= idleWindowMs)` OR `(nowMs - firstEventMs >= maxWaitMs)`.
  - `nextTimeoutMs(std::int64_t nowMs, std::uint32_t maxPollMs)` — computes exact remaining wait ms so the worker thread sleeps efficiently without polling burn.

### Step 2 — Cross-Platform `OsFileWatcher` & `FolderWatchService` (`libs/FileCore/`)
- **`OsFileWatcher.{h,cpp}`:**
  - **Win32:** per-watch `HANDLE dirHandle` + `OVERLAPPED` + `std::vector<std::uint8_t> buf(64 * 1024)` + shared manual-reset `HANDLE wakeEvent`. `pollEvents()` waits via `WaitForMultipleObjects`, decodes `FILE_NOTIFY_INFORMATION` linked records, normalizes `/` separators, re-arms `ReadDirectoryChangesW`, and handles `ERROR_NOTIFY_ENUM_DIR` as `Overflow`.
  - **Linux:** `inotify_init1(IN_NONBLOCK | IN_CLOEXEC)` + `eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC)` + `poll()`, recursive `std::filesystem` watch registration capped at `WatchConfig::maxWatches`, dynamic subdirectory watch on `IN_ISDIR | IN_CREATE`, and `IN_Q_OVERFLOW` handling.
  - Strictly RAII: destructor cancels pending overlapped I/O (`CancelIoEx`) / closes all handles/fds safely with zero leaks.
- **`FolderWatchService.{h,cpp}`:**
  - `start(OnBatchFn)` / `stop()` / `addRoot()` / `removeRoot()` / `clearRoots()` / `isRunning()`.
  - Thread-safe root management; `stop()` sets atomic stop flag, invokes `watcher_.wakeUp()`, and joins the worker thread deterministically.
- Register all new files in `libs/FileCore/CMakeLists.txt`.

### Step 3 — `AppConfig`, `tfm-cli`, and `FileManagerQt` / `tfm-gui` Wiring
- **`libs/MediaCore/AppConfig.{h,cpp}`:**
  - Add `bool autoWatchEnabled{false};` and `std::uint32_t autoWatchDebounceMs{3000U};` with JSON round-trip in `config.json`.
- **`apps/cli/Cli{Types.h,Parser.cpp,App.cpp}`:**
  - Add `CliCommandKind::Watch`: `tfm-cli watch <dir...> [--debounce-ms N] [--max-events N] [--timeout-ms N] [--json]`.
  - Validates bounds (`debounce-ms` in `[100..60000]`), uses `OsFileWatcher` + `WatchDebouncer`, and exits cleanly after `--max-events` or `--timeout-ms`.
- **`libs/FileManagerQt/FileManagerController.{h,cpp}` & `apps/gui-qt/ScanSettingsDialog.{h,cpp}`:**
  - Add `autoWatchEnabled()`, `setAutoWatchEnabled(bool)`, `autoWatchDebounceMs()`, `setAutoWatchDebounceMs(std::uint32_t)`, and signal `autoScanTriggered(const QString& rootPath, int changedCount)`.
  - Sync watched roots with enabled `DataSource` entries; on `DebouncedBatch`, enqueue an incremental scan of the affected root on `scheduler_`.
  - Add **Auto-Scan Folder Watcher** toggle and **Debounce (ms)** spinbox in `ScanSettingsDialog`.

### Step 4 — Documentation Sync
- Update [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) (Section 2.7) and [future_features.md](future_features.md) (Section 19) to mark OS Folder Watcher / Auto-Scan as implemented.

---

## 4. Edge-Case, Concurrency & Regression Test Matrix

| Test Suite | Coverage |
| :--- | :--- |
| `tests/FileCoreTests/TestFolderWatcher.cpp` (new) | **`WatchDebouncer` (deterministic clock):** burst coalescing within `idleWindowMs`, flush after quiet period, `maxWaitMs` ceiling flush during continuous writes, `isIgnoredPath()` zero-heap `ZeroHeapGuard` verification (`.tfm.lock`, `.tfm-part`, `.tmp`, `.crdownload`, uppercase variants), `Overflow` & `maxPathsPerBatch` cap propagation, `nextTimeoutMs()` calculation.<br>**`FolderWatchService` (with `MockFileWatcher`):** multi-root event routing, clean `stop()` + `wakeUp()` RAII teardown with zero hangs, remove-root stops future batches.<br>**`OsFileWatcher` (real temp dir):** creates a real file in `temp_directory_path()`, verifies `OsFileWatcher::pollEvents()` receives `Created`/`Modified` with POSIX-normalized relative path, verifies invalid/nonexistent path -> `InvalidPath`, duplicate root -> `AlreadyWatching`, and `maxWatches` cap -> `LimitReached`. |
| [TestAppConfigAndSqliteScan.cpp](../tests/MediaCoreTests/TestAppConfigAndSqliteScan.cpp) | `AppConfig::autoWatchEnabled` and `autoWatchDebounceMs` JSON persistence round-trip. |
| [TestCliParser.cpp](../tests/CliTuiTests/TestCliParser.cpp) & [TestCliApp.cpp](../tests/CliTuiTests/TestCliApp.cpp) | `tfm-cli watch /dir --debounce-ms 500 --max-events 1 --json` parsing, invalid `--debounce-ms 50` -> `UsageError`, missing `<dir>` -> `UsageError`. |
| [TestFileManagerQt.cpp](../tests/FileManagerQtTests/TestFileManagerQt.cpp) | `FileManagerController::setAutoWatchEnabled()` toggle + `ScanSettingsDialog` checkbox/spinbox round-trip and clean destructor teardown. |
| **Full Verification Gate** | Zero-warning RelWithDebInfo build, full CTest suite (100% pass), `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`. |
