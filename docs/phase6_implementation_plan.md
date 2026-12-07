# Phase 6 Implementation Plan — `libs/FileManagerQt` & `apps/gui-qt` (`tfm-gui`)

> Parent roadmap: [implementation_plan.md](implementation_plan.md) | Previous phase: [phase5_implementation_plan.md](phase5_implementation_plan.md)

## 1. Objective & Exit Criteria

Phase 6 delivers the optional Qt6 desktop layer guarded strictly behind `-DTFM_ENABLE_QT=ON`:
1. **Tier 2 — `libs/FileManagerQt` (Namespace `tfm::qt`):** `QObject` controller facade, `QAbstractTableModel`/`QAbstractItemModel` adapters (`Files`, `Movies`, `TV Shows`, `Music`, `Tasks`, `Sync Conflicts`), and bounded async `ArtworkCache` isolating all Qt6 headers from Tier 1 Core libraries.
2. **Tier 3 — `apps/gui-qt` (`tfm-gui`):** tinyMediaManager-inspired multi-pane desktop workspace (Left Navigation Rail, Center Filterable Table/Tree, Right Inspector Panel, Bottom Status Bar, and interactive Scrape, Renamer Preview, and Multi-Transport Sync dialogs) communicating **only** with `libs/FileManagerQt`.

**Phase 6 is complete only when all exit gates pass:**
1. Clean build with `-DTFM_ENABLE_QT=OFF` continues to pass 100% with zero Qt headers in Tier 1 Core, `tfm-cli`, and `tfm-tui`.
2. Clean build with `-DTFM_ENABLE_QT=ON -DWARNINGS_AS_ERRORS=ON -DENABLE_HARDENING=ON` on Windows MSVC 2022 and Linux GCC/Clang (when Qt6 is installed).
3. Headless `TestFileManagerQt` passes under `QT_QPA_PLATFORM=offscreen`, verifying:
   - `FileTableModel`, `MovieTableModel`, `TvShowTreeModel`, `MusicTableModel`, `TaskListModel`, and `SyncConflictModel` row/column/data/role contracts.
   - `FileManagerController` queued signal delivery from `TaskScheduler` worker threads to the Qt event loop.
   - `ArtworkCache` bounded LRU eviction and missing-file fallback.
   - `MainWindow` and dialog instantiation + dry-run rename & conflict resolution actions offscreen.
4. Static audits pass with exit code `0`:
   - `verify_iwyu_cstdint.py --strict libs apps tests`
   - `verify_function_lengths.py libs apps tests`
   - `verify_type_conversions.py libs apps tests`
   - `verify_relative_paths.py --strict`

---

## 2. Architecture & Strict Layer Boundaries

### ASCII Diagram: Tier 2 Qt6 Adapter & Tier 3 Desktop GUI

```
+-------------------------------------------------------------------------------+
|               TIER 3: QT6 DESKTOP APPLICATION (apps/gui-qt)                   |
|                                                                               |
|   MainWindow (QMainWindow)                                                    |
|   ├── Left Navigation Rail : Files | Movies | TV Shows | Music | Sync         |
|   ├── Center View          : QTableView / QTreeView + QSortFilterProxyModel   |
|   ├── Right Inspector      : Details | Cast | TechInfo | Artwork | Raw NFO    |
|   ├── Dialogs              : ScrapeDialog | RenamePreviewDialog | SyncDialog  |
|   └── Bottom Status Bar    : Task Progress + Cancel + Sync Transport Badge    |
|                                      │                                        |
|                    (Signals / Slots & Qt Models ONLY)                         |
|                                      ▼                                        |
|               TIER 2: QT6 ADAPTER LAYER (libs/FileManagerQt)                  |
|                                                                               |
|   FileManagerController (QObject; marshals TaskScheduler -> GUI thread)       |
|   ├── Models: FileTableModel, MovieTableModel, TvShowTreeModel,               |
|   │           MusicTableModel, TaskListModel, SyncConflictModel               |
|   └── ArtworkCache (bounded LRU QPixmap loader)                               |
|                                      │                                        |
|                                      ▼                                        |
|         TIER 1: CORE C++17 LIBRARIES (Strictly Zero Qt — Unchanged)           |
|           FileCore  |  MediaCore  |  ScraperCore  |  SyncCore                 |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Qt6 Adapter & GUI Dependencies

```mermaid
flowchart TD
    subgraph Tier3["Tier 3: apps/gui-qt (tfm-gui)"]
        MW["MainWindow"]
        INSP["InspectorPanel"]
        DLG["ScrapeDialog / RenamePreviewDialog / SyncDialog"]
    end

    subgraph Tier2["Tier 2: libs/FileManagerQt"]
        CTRL["FileManagerController (QObject)"]
        MOD["Table &amp; Tree Models<br/>(Files, Movies, TV, Music, Tasks, Conflicts)"]
        ART["ArtworkCache (Bounded LRU QPixmap)"]
    end

    subgraph Tier1["Tier 1: Core Libraries (Zero Qt)"]
        FC["libs/FileCore"]
        MC["libs/MediaCore"]
        SC["libs/ScraperCore"]
        SY["libs/SyncCore"]
    end

    MW --> INSP & DLG & CTRL & MOD & ART
    INSP --> MOD & ART
    DLG --> CTRL & MOD
    CTRL --> FC & MC & SC & SY
    MOD --> FC & MC & SY
    ART --> FC
```

---

## 3. Deliverables & Exact File List

All headers (`.h`) and implementations (`.cpp`) are co-located in `libs/FileManagerQt/` and `apps/gui-qt/`.

| Step | Production Files | Companion Tests |
| :--- | :--- | :--- |
| **6.1** | `libs/FileManagerQt/FileTableModel.{h,cpp}`, `MovieTableModel.{h,cpp}`, `TvShowTreeModel.{h,cpp}`, `MusicTableModel.{h,cpp}` | `tests/FileManagerQtTests/TestQtModels.cpp` |
| **6.2** | `libs/FileManagerQt/TaskListModel.{h,cpp}`, `SyncConflictModel.{h,cpp}`, `ArtworkCache.{h,cpp}` | `tests/FileManagerQtTests/TestQtModels.cpp` |
| **6.3** | `libs/FileManagerQt/FileManagerController.{h,cpp}` | `tests/FileManagerQtTests/TestController.cpp` |
| **6.4** | `apps/gui-qt/InspectorPanel.{h,cpp}`, `ScrapeDialog.{h,cpp}`, `RenamePreviewDialog.{h,cpp}`, `SyncDialog.{h,cpp}` | `tests/FileManagerQtTests/TestGuiOffscreen.cpp` |
| **6.5** | `apps/gui-qt/MainWindow.{h,cpp}`, `apps/gui-qt/main.cpp` | `tests/FileManagerQtTests/TestGuiOffscreen.cpp` |
| **6.6** | `libs/FileManagerQt/CMakeLists.txt`, `apps/gui-qt/CMakeLists.txt`, root `CMakeLists.txt` | `tests/FileManagerQtTests/CMakeLists.txt` + `tests/CMakeLists.txt` |

---

## 4. Detailed Step-by-Step Plan (Verifiable Goals)

### Step 6.1 — Media & File Qt Item Models (`libs/FileManagerQt`)
- **`FileTableModel.{h,cpp}`**: `QAbstractTableModel` exposing `Path`, `Kind`, `Size`, `Modified`, and `SHA-256` columns from `FileCore::ScannedEntry`.
- **`MovieTableModel.{h,cpp}`**: `QAbstractTableModel` exposing `Title`, `Year`, `Rating`, `Resolution`, `Watched`, and `NFO` status from `MediaCore::Movie`.
- **`TvShowTreeModel.{h,cpp}`**: `QAbstractItemModel` exposing 3-level `TvShow` -> `Season` -> `Episode` hierarchy.
- **`MusicTableModel.{h,cpp}`**: `QAbstractTableModel` exposing `Artist`, `Album`, `Track`, `Title`, `Duration`, and `Codec` from `MediaCore::Artist`/`Album`/`Song`.
- **Verify:** `TestQtModels` validates `rowCount`, `columnCount`, `data(DisplayRole/UserRole)`, out-of-range `QModelIndex` safety, and `QSortFilterProxyModel` sorting/filtering.

### Step 6.2 — Task Model, Sync Conflict Model & `ArtworkCache`
- **`TaskListModel.{h,cpp}`**: tracks queued, running, completed, and cancelled background tasks with progress percentage.
- **`SyncConflictModel.{h,cpp}`**: displays unresolved `SyncCore::SyncConflict` records (`Path`, `ConflictKind`, `LocalMtime`, `RemoteMtime`) and exposes policy actions (`KeepBoth`, `LocalWins`, `RemoteWins`).
- **`ArtworkCache.{h,cpp}`**: bounded LRU `QPixmap` thumbnail cache (default cap `128` entries / `64 MiB`) loading images asynchronously without blocking the UI thread.
- **Verify:** `TestQtModels` tests LRU eviction, missing-file placeholder behavior, and conflict resolution row removal.

### Step 6.3 — `FileManagerController` (`QObject` Facade)
- **`FileManagerController.{h,cpp}`**:
  - Accepts injectable `IFileSystem&` (defaults to `LocalFileSystem` in production, `MockFileSystem` in tests) and owns `TaskScheduler`, `FileTableModel`, `MovieTableModel`, `TvShowTreeModel`, `MusicTableModel`, `TaskListModel`, `SyncConflictModel`, and `ArtworkCache`.
  - Exposes `Q_INVOKABLE` slots: `scanDirectory`, `previewRename`, `applyRename`, `searchScraper`, `runSyncOnce` (supporting `LocalFolder`, `Mqtt`, `DirectTcp`, `HttpRest`), `resolveConflict`, and `cancelActiveTasks`.
  - Marshals all worker-thread progress and completion callbacks back to the Qt GUI thread via `QMetaObject::invokeMethod(..., Qt::QueuedConnection)`.
- **Verify:** `TestController` uses `QSignalSpy` with `MockFileSystem` to verify async scan completion, rename preview/apply, and multi-transport sync signals.

### Step 6.4 — Inspector Panel & Interactive Dialogs (`apps/gui-qt`)
- **`InspectorPanel.{h,cpp}`**: tabbed right-hand inspector (`Details`, `Cast & Crew`, `TechInfo`, `Artwork`, `Raw NFO`).
- **`ScrapeDialog.{h,cpp}`**: search bar, provider selector (`MetaScraper` + built-in movie/TV/music providers), ranked candidate table (`MatchScore`, year, overview).
- **`RenamePreviewDialog.{h,cpp}`**: template editor (`${title} (${year})`), side-by-side old -> new preview table, collision highlight, `Apply` / `Cancel`.
- **`SyncDialog.{h,cpp}`**: transport selector (`Local Folder`, `MQTT v3.1.1`, `Direct TCP`, `HTTP/WebDAV`), sync variant (`Two-Way`, `Mirror`, `Update`), deletion policy (`Versioning` / `Permanent`), and embedded `SyncConflictModel` resolver view.
- **Verify:** `TestGuiOffscreen` instantiates each widget/dialog under `QT_QPA_PLATFORM=offscreen` and verifies dry-run preview population and conflict action dispatch.

### Step 6.5 — `MainWindow` & `tfm-gui` Entry Point (`apps/gui-qt`)
- **`MainWindow.{h,cpp}`**: tinyMediaManager-style 3-pane `QMainWindow` with navigation rail (`QListWidget`), stacked center view (`QStackedWidget` + `QSortFilterProxyModel`), `InspectorPanel`, menu/toolbar actions, and bottom status bar (`QProgressBar` + Cancel button + Sync badge).
- **`main.cpp`**: initializes `QApplication`, constructs `LocalFileSystem` + `FileManagerController`, shows `MainWindow`.
- **Verify:** `TestGuiOffscreen` constructs `MainWindow` offscreen, switches across all navigation tabs (`Files`, `Movies`, `TV Shows`, `Music`, `Sync`), filters items, and shuts down cleanly.

### Step 6.6 — CMake Wiring & Full Verification Gate
- Add `libs/FileManagerQt/CMakeLists.txt` (`CMAKE_AUTOMOC ON`, links `Qt6::Core Qt6::Gui Qt6::Widgets` + Tier 1 Core libs), `apps/gui-qt/CMakeLists.txt` (links `FileManagerQt` only — never raw Tier 1 internals), and `tests/FileManagerQtTests/CMakeLists.txt` (sets `ENVIRONMENT "QT_QPA_PLATFORM=offscreen"` on CTest).
- Wire behind `if(TFM_ENABLE_QT)` in root `CMakeLists.txt` and `tests/CMakeLists.txt`.
- **Verify:**
  - `-DTFM_ENABLE_QT=OFF` build & full CTest pass (0 regressions, zero Qt in Core/CLI/TUI).
  - `-DTFM_ENABLE_QT=ON` build & full CTest pass (when Qt6 SDK is available on host/CI).
  - Static compliance scripts (`verify_iwyu_cstdint.py`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py`) all exit `0`.

---

## 5. Key Risks & Guardrails

- **Strict Qt Isolation:** Never `#include <Q...>` in `libs/FileCore`, `libs/MediaCore`, `libs/ScraperCore`, `libs/SyncCore`, `apps/cli`, or `apps/tui`.
- **GUI Thread Safety:** Never mutate Qt models or emit Qt widget updates directly from `TaskScheduler` worker threads; always marshal through `QMetaObject::invokeMethod(..., Qt::QueuedConnection)`.
- **Qt MOC + Strict Warnings:** Apply `apply_compiler_flags` cleanly while ensuring Qt6 headers are included as `SYSTEM` targets so `-Werror` / `/WX` never fails on third-party Qt headers.
