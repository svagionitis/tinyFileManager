# Multi-Source Scanning & Clickable Task Progress Bar — Implementation Plan

> Parent roadmap: [implementation_plan.md](implementation_plan.md) | Enhancements: [future_features.md](future_features.md)

## 1. Objective & tinyMediaManager Inspiration

Modeled directly after [tinyMediaManager](https://gitlab.com/tinyMediaManager/tinyMediaManager)'s **Data Source Manager** and **`TmmTaskManager` / `TaskListComponent`** bottom status bar:
1. **Multi-Source Scanning:** Configure and persist multiple root directories per library type (`GenericFiles`, `Movies`, `TvShows`, `Music`), enable/disable sources individually, and scan all (or a filtered subset) concurrently on `FileCore::TaskScheduler`.
2. **Clickable Bottom Progress Bar & Active Jobs Popup (`tfm-gui`):** Embed a live progress bar + `"N jobs remaining"` indicator in `MainWindow`'s bottom `QStatusBar`. Clicking it opens an anchored popup listing every **Running** and **Queued** job with per-job progress, current subtask, individual **Cancel** buttons, and **Cancel All**.
3. **CLI & TUI Parity:** `tfm-cli scan <dir1> <dir2> ...` scans multiple roots in one command; `tfm-tui`'s `Tasks` tab and bottom status bar reflect the same `TaskTracker` snapshots.

**Exit Criteria:**
1. Clean build under MSVC 2022 (`/W4 /WX /we4365`, Qt 6.6.1) and Linux GCC/Clang with zero warnings.
2. Tier 1 Core (`FileCore`, `MediaCore`) and `tfm-cli`/`tfm-tui` remain **strictly zero Qt** (`enforce_zero_qt`).
3. Full CTest suite passes 100%, including new unit/concurrency/offscreen tests:
   - `TestTaskTracker` (multi-job lifecycle, per-job progress, individual cancellation, TSan-clean snapshots).
   - `TestDataSourceRegistry` (multi-source add/remove/enable/duplicate rejection + atomic persistence).
   - `TestFileManagerQt` (multi-source scan aggregation, `TaskListModel` updates, clicking `TaskProgressBarWidget` opens `TaskPopupDialog`, per-job cancel dispatches cleanly offscreen).
4. Static audits (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`) exit `0`.

---

## 2. Architecture

### ASCII Diagram: Multi-Source & Clickable Task Bar Flow

```text
+-------------------------------------------------------------------------------+
|                 MULTI-SOURCE SCANNING & CLICKABLE TASK BAR                    |
|                                                                               |
|   [Tier 3: apps/gui-qt (tfm-gui)]                                             |
|     DataSourcesDialog (Add/Remove/Toggle roots)                               |
|     MainWindow StatusBar:                                                     |
|       [ Scanning /movies/4k (2 remaining) | ██████░░ 75% | ✖ ]  ◄── Click     |
|                                                                      │        |
|                                                                      ▼        |
|       +-----------------------------------------------------------+           |
|       | Active & Queued Jobs (TaskPopupDialog)                    |           |
|       |  1. Scan /movies/4k     [████████░░ 80%]  subtask... [✖]  |           |
|       |  2. Scan /tv/sci-fi     [Queued        ]             [✖]  |           |
|       |  3. Hash /music/flac    [Queued        ]             [✖]  |           |
|       |                                            [ Cancel All ] |           |
|       +-----------------------------------------------------------+           |
|                                      │ (Qt Signals / Models ONLY)             |
|                                      ▼                                        |
|   [Tier 2: libs/FileManagerQt]                                                |
|     FileManagerController ──► DataSourceModel + TaskListModel                 |
|                                      │ (QueuedConnection)                     |
|                                      ▼                                        |
|   [Tier 1: Core Libraries — Strictly Zero Qt]                                 |
|     MediaCore::DataSourceRegistry   +   FileCore::TaskTracker / TaskScheduler |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Multi-Source Scan & Job Progress Lifecycle

```mermaid
sequenceDiagram
    participant User as User (tfm-gui)
    participant Bar as TaskProgressBarWidget
    participant Pop as TaskPopupDialog
    participant Ctrl as FileManagerController
    participant Trk as FileCore::TaskTracker
    participant Pool as FileCore::TaskScheduler

    User->>Ctrl: scanAllSources()
    loop For each enabled DataSource
        Ctrl->>Trk: registerTask("Scan " + rootPath)
        Ctrl->>Pool: submit(scanJob, taskCancelToken)
    end
    Pool->>Trk: updateProgress(taskId, done, total, currentDir)
    Trk-->>Ctrl: onTaskChanged(TaskSnapshot) [QueuedConnection]
    Ctrl-->>Bar: update(activeCount, aggregatePct, headline)
    User->>Bar: click()
    Bar->>Pop: toggle anchored popup above statusBar
    User->>Pop: click Cancel on Job #2
    Pop->>Ctrl: cancelTask(taskId)
    Ctrl->>Trk: cancel(taskId)
    Trk-->>Pool: CancelToken.cancel()
```

---

## 3. Deliverables & Exact File List

| Step | Production Files | Companion Tests |
| :--- | :--- | :--- |
| **1** | `libs/FileCore/TaskTracker.{h,cpp}` (+ `libs/FileCore/CMakeLists.txt`) | `tests/FileCoreTests/TestTaskTracker.cpp` |
| **2** | `libs/MediaCore/DataSourceRegistry.{h,cpp}` (+ `libs/MediaCore/CMakeLists.txt`) | `tests/MediaCoreTests/TestDataSourceRegistry.cpp` |
| **3** | `libs/FileManagerQt/DataSourceModel.{h,cpp}`, `TaskListModel.{h,cpp}`, update `FileManagerController.{h,cpp}` | `tests/FileManagerQtTests/TestFileManagerQt.cpp` |
| **4** | `apps/gui-qt/TaskProgressBarWidget.{h,cpp}`, `TaskPopupDialog.{h,cpp}`, `DataSourcesDialog.{h,cpp}`, update `MainWindow.{h,cpp}` | `tests/FileManagerQtTests/TestFileManagerQt.cpp` |
| **5** | `apps/cli/CliParser.{h,cpp}`, `CliApp.{h,cpp}` (multi-dir `scan`) & `apps/tui/TuiState.{h,cpp}` (`Tasks` tab) | `tests/CliTuiTests/TestCliApp.cpp`, `TestTuiApp.cpp` |

---

## 4. Detailed Step-by-Step Plan (Verifiable Goals)

### Step 1 — Thread-Safe `TaskTracker` (`libs/FileCore`, Zero Qt)
- **`TaskTracker.{h,cpp}`**:
  - Value types: `TaskId` (`std::uint64_t`), `TaskState` (`Queued`, `Running`, `Completed`, `Cancelled`, `Failed`), `TaskInfo` (`id`, `name`, `subtask`, `completed`, `total`, `state`).
  - Thread-safe (`std::mutex`) API:
    - `createTask(name, totalUnits)` -> returns `{TaskId, CancelToken}`.
    - `markRunning(id)`, `updateProgress(id, completed, total, subtask)`, `markFinished(id, state)`.
    - `cancel(id)` (triggers that job's `CancelToken`), `cancelAll()`, `pruneCompleted()`.
    - `snapshot()` -> returns ordered `std::vector<TaskInfo>` + `remainingCount()` + `aggregatePercent()` (`-1` if indeterminate, `0..100` if determinate).
    - `setObserver(std::function<void()>)` notified on every state/progress transition (invoked outside lock to prevent deadlock).
- **Verify:** `TestTaskTracker` verifies concurrent progress updates, single-task cancel vs `cancelAll`, `aggregatePercent()` calculation, and observer notifications without deadlock.

### Step 2 — Multi-Source `DataSourceRegistry` (`libs/MediaCore`, Zero Qt)
- **`DataSourceRegistry.{h,cpp}`**:
  - Stores ordered `std::vector<DataSource>` with unique normalized `rootPath`.
  - Methods: `addSource(rootPath, kind)`, `removeSource(id)`, `setEnabled(id, bool)`, `sources()`, `enabledSources(optional<DataSourceKind>)`.
  - Atomic persistence (`load(fs, path)` / `save(fs, path)`) via `IFileSystem::writeAtomic` using deterministic tab-separated lines (reusing the same safe validation discipline as `SyncStateDb`).
- **Verify:** `TestDataSourceRegistry` verifies add/remove/toggle, duplicate-path rejection, kind filtering, and save/load round-trip over `MockFileSystem`.

### Step 3 — Tier 2 Qt Models & Multi-Source Controller (`libs/FileManagerQt`)
- **`DataSourceModel.{h,cpp}`**: `QAbstractTableModel` (`Enabled`, `Kind`, `Root Path`, `Items`) supporting checkbox toggling (`Qt::ItemIsUserCheckable`).
- **`TaskListModel.{h,cpp}`**: `QAbstractTableModel` (`Task`, `Subtask`, `Progress`, `State`) backed by `FileCore::TaskInfo` snapshots, exposing `remainingCount()`, `aggregatePercent()`, `headlineText()`, and `taskIdAt(row)`.
- **`FileManagerController.{h,cpp}`**:
  - Adds `dataSourceModel()`, `taskListModel()`, `addDataSource(path, kind)`, `removeDataSource(row)`, `setSourceEnabled(row, enabled)`, `scanAllSources()`, `cancelTask(taskId)`, `cancelAllTasks()`.
  - `scanAllSources()` iterates all enabled sources in `DataSourceRegistry`, creates a tracked `TaskTracker` job per source, submits each onto `TaskScheduler`, aggregates entries across all scanned sources into `FileTableModel`, and marshals `TaskTracker` snapshots to `TaskListModel` via `QMetaObject::invokeMethod(..., Qt::QueuedConnection)`.
- **Verify:** `TestFileManagerQt` adds 2 mock roots (`/movies1`, `/movies2`), calls `scanAllSources()`, asserts merged `FileTableModel` rows from both roots, and verifies `TaskListModel` lifecycle + `cancelTask` propagation.

### Step 4 — Clickable Bottom Progress Bar, Job Popup & Data Sources Dialog (`apps/gui-qt`)
- **`TaskProgressBarWidget.{h,cpp}`**:
  - Updated by [ui_step6_idle_progress_plan.md](ui_step6_idle_progress_plan.md) to hide the `QProgressBar` when `remainingCount <= 0` (`Jobs: Idle`).
  - Compact clickable `QWidget` placed as a permanent widget in `MainWindow::statusBar()`.
  - Displays: active job headline, `"N remaining"` count badge, determinate/indeterminate `QProgressBar`, and a quick stop icon.
  - Emits `clicked()` on mouse press (`mousePressEvent`) to toggle `TaskPopupDialog`.
- **`TaskPopupDialog.{h,cpp}`**:
  - Frameless/popup `QDialog` (`Qt::Popup`) positioned right above `TaskProgressBarWidget` (tinyMediaManager style).
  - Lists every active/queued job from `TaskListModel` with job name, subtask, progress bar, per-row **Cancel** button, plus **"Cancel All"** and **"Clear Completed"** footer buttons.
- **`DataSourcesDialog.{h,cpp}`**:
  - Displays `DataSourceModel` with **Add Folder...**, **Remove**, **Kind** selector (`Files`/`Movies`/`TV Shows`/`Music`), and **Scan All** trigger.
- **`MainWindow.{h,cpp}`**:
  - Adds top toolbar (`Data Sources...`, `Scan All Sources`) and embeds `TaskProgressBarWidget` in `statusBar()->addPermanentWidget(...)`.
- **Verify:** `TestFileManagerQt` instantiates `MainWindow` offscreen, triggers `TaskProgressBarWidget::click()` (or signal), verifies `TaskPopupDialog` shows active/remaining jobs, and verifies `DataSourcesDialog` adds/removes sources cleanly.

### Step 5 — CLI & TUI Parity (`apps/cli`, `apps/tui`)
- **`apps/cli`:** Extend `tfm-cli scan <dir1> [dir2 ...]` to accept multiple positional directories and aggregate scanned entries with their source root in both table and `--json` output.
- **`apps/tui`:** Populate the `Tasks` tab from `TaskTracker` snapshots and show active job count in the bottom status bar.
- **Verify:** `TestCliApp` scans 2 directories in a single `scan` invocation; `TestTuiApp` verifies `Tasks` tab displays remaining jobs.

---

## 5. Key Guardrails

- **No Deadlocks on Progress Callbacks:** `TaskTracker` must release its internal `std::mutex` before invoking the observer callback, and `FileManagerController` must always marshal to the GUI thread with `Qt::QueuedConnection`.
- **Per-Source Isolation:** A read error or cancellation on one source directory must mark only that source's job as `Failed`/`Cancelled` without aborting other enabled sources.
- **Zero Qt in Tier 1:** `TaskTracker` and `DataSourceRegistry` remain pure C++17 (`enforce_zero_qt`).
