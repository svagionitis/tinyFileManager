# MainWindow Architectural Review & Split Plan

Senior review and zero-behavior-change decomposition plan for [MainWindow.h](../apps/gui-qt/MainWindow.h) and [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp), following the existing repository pattern used for `FileManagerController*.cpp` and [mediacore_large_files_split_plan.md](mediacore_large_files_split_plan.md).

Related docs:
- [ui_simplification_plan.md](ui_simplification_plan.md)
- [ui_followup_optimizations_plan.md](ui_followup_optimizations_plan.md)
- [mediacore_large_files_split_plan.md](mediacore_large_files_split_plan.md)

---

## 1. Baseline Measurements

| Metric | Current Value | Assessment |
| :--- | ---: | :--- |
| [MainWindow.h](../apps/gui-qt/MainWindow.h) | **279 lines** | Bloated header (wide public surface, heavy direct widget includes) |
| [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) | **1,937 lines** | God-object outlier (**2,216 lines** combined) |
| `#include` count in `MainWindow.cpp` | **63** | High compile fan-in; dialog edits trigger full `MainWindow` rebuilds |
| `connect()` calls / inline lambdas | **107 / 53** | Business logic and prompt flows mixed into UI construction |
| `MainWindow::setupUi()` | **673 lines** | **35%** of the entire `.cpp` in one function |
| Inline `QInputDialog` / `QMessageBox` | **13** | Modal prompts embedded directly inside layout setup |

### Largest Methods (`>= 30` lines)

| Span | Line | Method |
| ---: | ---: | :--- |
| 673 lines | L100 | `MainWindow::setupUi()` |
| 130 lines | L773 | `MainWindow::setupToolbar()` |
| 76 lines | L1323 | `MainWindow::openBulkEditDialog()` |
| 66 lines | L971 | `MainWindow::setupEmptyState()` |
| 65 lines | L1479 | `MainWindow::buildRowContextMenu()` |
| 62 lines | L1598 | `MainWindow::applyTableLayout()` |
| 54 lines | L1544 | `MainWindow::buildHeaderMenu()` |
| 48 lines | L903 | `MainWindow::setupShortcuts()` |
| 41 lines | L1852 | `MainWindow::retranslateUi()` |

---

## 2. Architectural Findings

1. **`setupUi()` builds 7 unrelated workspace pages inline:** Movies (set tree + context menu + TMDb collection scrape/missing prompts), TV Shows (tree view + double-click episode editor), Duplicates (mode/decoder combos + delete confirmation), Recovery banner, Inspector, and Filter wiring are all glued into one 673-line function.
2. **Table layout management is a separate cohesive concern:** `applyTableLayout()`, `captureTableLayout()`, `resetTableColumns()`, `buildHeaderMenu()`, `buildRowContextMenu()`, and `setupTableMenus()` total ~300 lines with clear boundaries.
3. **Header bloat & wide public surface:** `MainWindow.h` directly includes widget/dialog headers where forward declarations suffice for stored pointers. Many internal slots are `public` even when only connected inside `MainWindow`.
4. **Magic page indices (`0..6`):** Raw ints are scattered across `selectPage()`, `applyFacetFilter()`, `updateFilterChrome()`, `syncFacetOptions()`, `retranslateUi()`, and `setupShortcuts()`. Adding or reordering a page is error-prone.
5. **Duplicated layout constants:** Window/splitter defaults (`1100`, `700`, `170`, `670`, `260`, `320`) and default column widths are repeated instead of reusing `tfm::media::WindowLayout::kDefault*` / `kMin*`.
6. **Orchestration mixed with layout:** Non-trivial dialog prompts (`Scrape Collection...`, `Check Missing Movies...`, `openBulkEditDialog()`, `openScrapeMatchDialog()`) sit beside layout setup.
7. **Duplicated UI strings:** Labels for `navRail_`, tabs, and toolbar buttons are duplicated between `setupUi()` and `retranslateUi()`. Calling `retranslateUi()` once at the end of `setupUi()` eliminates drift risk.

---

## 3. Target Decomposition (Zero Behavior Change)

### ASCII Diagram

```
+-----------------------------------------------------------------------------+
|  MainWindow (single class, co-located .cpp files matching Controller split) |
|                                                                             |
|  MainWindow.cpp        (~450 lines) : ctor, setupUi, toolbar, shortcuts,    |
|                                       selectPage, closeEvent, retranslateUi |
|  MainWindowPages.cpp   (~450 lines) : buildMoviesPage, buildTvShowsPage,    |
|                                       buildDuplicatesPage, buildInspector,  |
|                                       setupEmptyState, updateEmptyState     |
|  MainWindowTables.cpp  (~300 lines) : apply/capture/resetTableLayout,       |
|                                       buildHeaderMenu, buildRowContextMenu, |
|                                       setupTableMenus                       |
|  MainWindowDialogs.cpp (~450 lines) : open*Dialog(), reprobeSelected(),     |
|                                       detectSelectedAspect(),               |
|                                       grabSelectedStill(),                  |
|                                       cacheSelectedActors()                 |
+-----------------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    HDR["MainWindow.h<br/>(+ WorkspacePage enum, forward decls,<br/>WindowLayout constants)"] --> SHELL["MainWindow.cpp (~450 lines)<br/>Shell, Toolbar, Shortcuts, Persistence"]
    HDR --> PAGES["MainWindowPages.cpp (~450 lines)<br/>Movies, TV, Duplicates, Inspector, EmptyState"]
    HDR --> TABLES["MainWindowTables.cpp (~300 lines)<br/>Column Layouts &amp; Context Menus"]
    HDR --> DIALOGS["MainWindowDialogs.cpp (~450 lines)<br/>Dialog Launchers &amp; Media Actions"]
```

---

## 4. Phased Execution Plan

1. **Step 1 — Typed `WorkspacePage` enum & `WindowLayout` constants:**
   - Add `enum class WorkspacePage : int { Files = 0, Movies, TvShows, Music, Sync, Duplicates, StorageMap };` in `MainWindow.h` (or anonymous helper casts where Qt signals pass `int`).
   - Replace magic `0..6` literals and duplicate window/splitter literals with `WorkspacePage` and `tfm::media::WindowLayout::kDefault*` / `kMin*`.
   - Call `retranslateUi()` once at the end of `setupUi()` so labels are defined in one place.
2. **Step 2 — Extract `MainWindowTables.cpp`:**
   - Move `applyTableLayout()`, `captureTableLayout()`, `resetTableColumns()`, `buildHeaderMenu()`, `buildRowContextMenu()`, `setupTableMenus()`, and `applyAllTableLayouts()`.
   - Register in [CMakeLists.txt](../apps/gui-qt/CMakeLists.txt).
3. **Step 3 — Extract `MainWindowDialogs.cpp`:**
   - Move all `open*Dialog()`, `reprobeSelected()`, `detectSelectedAspect()`, `grabSelectedStill()`, and `cacheSelectedActors()`.
   - Move dialog-only `#include` headers out of `MainWindow.cpp` into `MainWindowDialogs.cpp`.
4. **Step 4 — Extract `MainWindowPages.cpp`:**
   - Decompose `setupUi()` into `buildMoviesPage()`, `buildTvShowsPage()`, `buildDuplicatesPage()`, `buildInspectorPane()`, plus `setupEmptyState()` / `updateEmptyState()`.
   - Register in [CMakeLists.txt](../apps/gui-qt/CMakeLists.txt).
5. **Step 5 — Trim `MainWindow.h` includes:**
   - Forward-declare private pointer-only widget types in `MainWindow.h` to reduce rebuild blast radius while keeping the public API unchanged.

---

## 5. Non-Goals (Avoid Over-Engineering)

- **Do not** create 7 separate `QWidget` page subclasses unless a page actually gains independent reusable state — splitting `.cpp` files gives ~90% of the readability and compile-time benefit with zero boilerplate.
- **Do not** rename or remove any `objectName` (`filePageStack`, `inspectorTabs`, `libraryToolBar`, `mediaMenu`, `toolsMenu`, `syncMenu`, `filterEdit`, `navRail`, `mainSplitter`, etc.) or public `MainWindow` methods — all 450 existing tests must pass unchanged.
- **Do not** alter Tier 1 Core (`libs/*Core`) or Tier 2 (`libs/FileManagerQt`).

---

## 6. Verification Gate

- Build: `cmake --build build -j$(nproc)` (zero warnings under `-Wall -Wextra -pedantic -Werror`).
- Full CTest suite: `ctest --test-dir build --output-on-failure` (all 450+ tests pass with zero test edits required).
- Static checks:
  - `python3 scripts/verify_function_lengths.py apps tests`
  - `python3 scripts/verify_type_conversions.py apps tests`
  - `python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files apps/gui-qt/MainWindow*.h apps/gui-qt/MainWindow*.cpp --strict`
  - `python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict --files docs/mainwindow_split_plan.md`
