# Qt6 UI Simplification Plan

Detailed plan to simplify the `apps/gui-qt` main window layout without removing any existing action, filter, or inspector capability.

## 1. Current Pain Points

1. **Toolbar overload:** [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) adds 20 unlabelled monochrome actions in one `QToolBar` row (`Qt::ToolButtonIconOnly`). Several icons look visually similar at 16 px.
2. **Filter bar overload:** [FacetFilterBar.cpp](../apps/gui-qt/FacetFilterBar.cpp) renders 16+ inline controls by default (`No NFO`, `No Art`, `No Subs`, `No Trailer`, `Duplicates`, `Watched`, `Res`, `Codec`, `From`, `To`, `More`, `Clear`, `Presets`, `Save`, `Del`, `Showing X / Y`). It is also shown on non-media pages (`Files`, `Sync Conflicts`, `Duplicates`, `Storage Map`) and currently displays Movie counts on `Files`.
3. **Truncated navigation rail:** `navRail_` has no initial splitter width, so labels clip (`Movi`, `TV Sh`, `Musi`, `Sync`, `Dupli`, `Stora`) and show a horizontal scrollbar.
4. **Crowded right inspector:** `inspectorTabs_` clips `Raw NFO` and hides `Traffic` behind tab scroll buttons; `mediaFilesView_` clips `Size` and shows a horizontal scrollbar. The inspector occupies width even when nothing is selected.
5. **Poor center table sizing and blank empty state:** On the `Files` table, `Modified` expands to most of the viewport while `Path` is squeezed. An empty library renders a blank dark rectangle with no next-step prompt.
6. **Idle progress bar noise:** [TaskProgressBarWidget.cpp](../apps/gui-qt/TaskProgressBarWidget.cpp) shows a `0%` progress bar even when `remainingCount <= 0` (`Jobs: Idle`).

## 2. Target Layout

### ASCII Diagram: Simplified Main Window

```
+-----------------------------------------------------------------------------+
| [Sources] [Scan] [Scrape] [Rename] [Edit]        [Tools v] [Sync v] [Media v]
+-----------------------------------------------------------------------------+
| [Filter files, movies, music...]         [Filters (0) v]  Showing 0 / 0     |
+------------------+------------------------------------------+---------------+
| Files            | Path             | Kind | Size | Modified| [Files|Det|NFO]
| Movies           |                  |      |      |         | (hidden when  |
| TV Shows         |   No sources scanned yet                 |  no selection |
| Music            |      [Add Data Source...]                |  or toggled)  |
| Sync Conflicts   |                  |      |      |         |               |
| Duplicates       |                  |      |      |         |               |
| Storage Map      |                  |      |      |         |               |
+------------------+------------------------------------------+---------------+
| Ready                                                            Jobs: Idle |
+-----------------------------------------------------------------------------+
```

### Mermaid Diagram: Control Redistribution

```mermaid
flowchart LR
    OLD["Current 20-Icon Toolbar"] --> KEEP["Primary Toolbar (5 labelled actions)<br/>Sources, Scan, Scrape, Rename, Edit"]
    OLD --> M_MEDIA["Menu: Media<br/>Artwork, Subtitles, Bulk Edit,<br/>Re-probe, Detect Aspect, Grab Still"]
    OLD --> M_TOOLS["Menu: Tools<br/>NFO Tools, Export, Diagnostics,<br/>Post-Process, Scan Settings"]
    OLD --> M_SYNC["Menu: Sync<br/>Trakt Sync, Kodi, Server,<br/>Sync Filters"]

    FACETS["FacetFilterBar (16+ inline controls)"] --> HIDE_NONMEDIA["Hidden on Files / Sync / Duplicates / Storage Map"]
    FACETS --> COLLAPSE["Collapsed behind 'Filters' toggle<br/>on Movies and TV Shows"]

    INSPECT["Right Inspector (4 clipped tabs)"] --> SHORT["Short labels: Files, Details, NFO, Traffic"]
    INSPECT --> COLLAPSE_I["Traffic hidden by default;<br/>inspector collapsible"]
```

## 3. Architecture & Scope

- **Tier touched:** Tier 3 only (`apps/gui-qt/`). Zero changes to Tier 1 Core (`libs/*Core`) or Tier 2 (`libs/FileManagerQt`).
- **Wire / schema impact:** None. No `docs/protocols/` changes required.
- **Public API impact:** Additive only (`QWidget` helper methods / toggle slots). All existing dialogs, shortcuts, and controller calls remain intact.
- **Localization impact:** Update `MainWindow::retranslateUi()` for renamed tab labels (`Files`, `Details`, `NFO`, `Traffic`) and new menu titles (`Media`, `Tools`, `Sync`).

## 4. Implementation Steps

### Step 1: Simplify Top Toolbar + Group Secondary Actions into Menus
- **Detailed plan:** [ui_step1_toolbar_menus_plan.md](ui_step1_toolbar_menus_plan.md)
- **Files:** [MainWindow.h](../apps/gui-qt/MainWindow.h), [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp), [ThemeDark.qss](../apps/gui-qt/resources/ThemeDark.qss)
- **Changes:**
  - Set `toolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon)` and `toolbar->setMovable(false)`.
  - Keep 5 primary actions on the toolbar with concise labels: `Sources`, `Scan`, `Scrape`, `Rename`, `Edit`.
  - Add 3 menu buttons (or menu bar entries) on the right side of the toolbar (separated by a spacer or `QMenuBar`):
    - **Media:** `Artwork && Trailers...`, `Subtitles...`, `Bulk Edit...`, `Re-probe Media`, `Detect Aspect`, `Grab Still`.
    - **Tools:** `NFO Tools...`, `Export Catalog...`, `Post-Process...`, `Scan Settings...`, `Diagnostics...`.
    - **Sync:** `Trakt Sync...`, `Kodi...`, `Server...`, `Sync Filters...`.
  - Add a toggle action (in `View` or on the toolbar corner) to show/hide the right inspector pane.
  - Keep `QAction*` pointers accessible so existing icons and uniqueness checks still cover all 20 actions (see Section 5).
- **Verify:** Build `tfm-gui` and verify all 20 actions remain reachable via toolbar or menus with zero warnings.

### Step 2: Make `FacetFilterBar` Contextual & Collapsible
- **Detailed plan:** [ui_step2_facet_filter_plan.md](ui_step2_facet_filter_plan.md)
- **Files:** [FacetFilterBar.h](../apps/gui-qt/FacetFilterBar.h), [FacetFilterBar.cpp](../apps/gui-qt/FacetFilterBar.cpp), [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp)
- **Changes:**
  - In `MainWindow::selectPage(int index)`, show `facetBar_` only on media pages (`Movies` = index 1, `TV Shows` = index 2). Hide it on `Files` (0), `Music` (3), `Sync Conflicts` (4), `Duplicates` (5), and `Storage Map` (6).
  - Refactor `FacetFilterBar` layout into:
    - **Always-visible compact row (when on Movies/TV):** `Filters` checkable toggle button (shows active filter count when `> 0`, e.g. `Filters (2)`), `Clear` button (visible only when a filter is active), and `Showing X / Y` label.
    - **Collapsible drawer row (collapsed by default):** Existing checkboxes (`No NFO`, `No Art`, `No Subs`, `No Trailer`, `Duplicates`), dropdowns (`Watched`, `Res`, `Codec`), year spinboxes (`From`, `To`), preset controls (`Presets...`, `Save...`, `Del`), and `More` toggle for extended facets.
  - Preserve `currentCriteria()`, `applyCriteria()`, `setPresetNames()`, `updateMatchCount()`, and all signals so existing controller wiring stays unchanged.
- **Verify:** Verify default state on `Files` hides `FacetFilterBar`; default state on `Movies`/`TV Shows` shows only the compact row; toggling `Filters` reveals all facet and preset controls.

### Step 3: Fix Left Navigation Rail Width & Scrollbars
- **Detailed plan:** [ui_step3_nav_rail_plan.md](ui_step3_nav_rail_plan.md)
- **Files:** [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp)
- **Changes:**
  - Set `navRail_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff)`.
  - Set `navRail_->setMinimumWidth(160)` and `navRail_->setMaximumWidth(200)`.
  - Apply explicit initial splitter sizes via `mainSplitter_->setSizes({170, 720, 290})` and set stretch factors (`setStretchFactor(0, 0)`, `setStretchFactor(1, 1)`, `setStretchFactor(2, 0)`).
  - Raise initial window size from `1100x700` to `1200x740` (or keep `1100x700` with inspector collapsed by default — preferred if targeting smaller screens).
- **Verify:** No nav rail label is truncated (`Files`, `Movies`, `TV Shows`, `Music`, `Sync Conflicts`, `Duplicates`, `Storage Map`) and no horizontal scrollbar appears at `1100x700`.

### Step 4: Simplify Right Inspector Tabs & Default Visibility
- **Detailed plan:** [ui_step4_inspector_plan.md](ui_step4_inspector_plan.md)
- **Files:** [MainWindow.h](../apps/gui-qt/MainWindow.h), [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp)
- **Changes:**
  - Shorten tab labels in `setupUi()` and `retranslateUi()`:
    - `Media Files` -> `Files`
    - `Details` -> `Details`
    - `Raw NFO` -> `NFO`
    - `Traffic` -> `Traffic`
  - Hide `Traffic` tab by default (`inspectorTabs_->setTabVisible(3, false)`); expose a toggle (`Show Traffic Inspector`) under the `Tools` menu.
  - Collapse/hide `inspectorTabs_` when no item is selected on startup; reveal it on user selection or explicit toggle button.
  - In `mediaFilesView_`, stretch `Path` column and size `Kind`/`Size` to contents to avoid clipping `Size`.
- **Verify:** Visible tabs (`Files`, `Details`, `NFO`) fit without tab scroll arrows at 260 px minimum width; `Traffic` remains accessible via `Tools`.

### Step 5: Fix Center Table Column Proportions & Add Empty State
- **Detailed plan:** [ui_step5_table_empty_state_plan.md](ui_step5_table_empty_state_plan.md)
- **Files:** [MainWindow.h](../apps/gui-qt/MainWindow.h), [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp)
- **Changes:**
  - In `applyTableLayout()` default path (when no persisted layout exists), avoid letting `Modified` stretch to fill the viewport. For `fileView_`, set `Path` column to `QHeaderView::Stretch` (or assign sensible default widths with `Path` widest) and size `Kind`, `Size`, `Modified` to contents.
  - Wrap `fileView_` / `movieView_` / `tvShowView_` / `musicView_` or use a stacked empty-state widget shown when `model()->rowCount() == 0` and no filter is active:
    - Short message: `No sources scanned yet`
    - Primary button: `Add Data Source...` -> connects to `MainWindow::openDataSourcesDialog`.
  - When a filter is active and yields 0 rows, show `No items match the current filter` + `Clear Filter` button instead.
- **Verify:** Empty startup shows the prompt instead of a blank dark rectangle; adding/scanning sources switches automatically to the table view with `Path` receiving the majority of horizontal space.

### Step 6: Hide Idle Progress Bar in Status Bar
- **Detailed plan:** [ui_step6_idle_progress_plan.md](ui_step6_idle_progress_plan.md)
- **Files:** [TaskProgressBarWidget.cpp](../apps/gui-qt/TaskProgressBarWidget.cpp)
- **Changes:**
  - In constructor, call `bar_->setVisible(false)`.
  - In `updateStatus(remainingCount, aggregatePercent, headline)`:
    - When `remainingCount <= 0`: set label to `Jobs: Idle`, reset value to `0`, and call `bar_->setVisible(false)`.
    - When `remainingCount > 0`: call `bar_->setVisible(true)` and update label/value/indeterminate range as before.
- **Verify:** Status bar displays `Jobs: Idle` without a `0%` bar when idle; shows the bar immediately when a task starts and hides it when tasks complete.

## 5. Blast Radius & Existing Test Impact

- **Blast radius:** Strictly `apps/gui-qt/` (`MainWindow.{h,cpp}`, `FacetFilterBar.{h,cpp}`, `TaskProgressBarWidget.cpp`) and `tests/FileManagerQtTests/TestMainWindow.cpp`.
- **Known test contract to update deliberately:**
  - [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp) (around lines 1245-1275) enumerates `navRail` (7 items) + `toolbarActions` (20 items) and asserts `seenImages.size() == 27`.
  - Because 15 actions move from `QToolBar` into `Media`/`Tools`/`Sync` menus, update that test to traverse toolbar actions **plus** those menu actions (keeping the exact same icon-uniqueness and non-blank assertions across all 27 items). Do not weaken or delete the uniqueness check.
- **New regression tests to add in `TestMainWindow.cpp`:**
  1. `FacetFilterBar` is hidden on `Files`, `Sync Conflicts`, `Duplicates`, `Storage Map` and visible (collapsed by default) on `Movies` and `TV Shows`.
  2. Toggling `Filters` exposes all facet controls and preset buttons; active filter count updates correctly.
  3. `navRail_` has horizontal scrollbar disabled and minimum width `>= 160`.
  4. `inspectorTabs_` has `Traffic` hidden by default and toggled visible via `Tools` action; tab labels fit cleanly (`Files`, `Details`, `NFO`).
  5. `TaskProgressBarWidget` hides its `QProgressBar` when `remainingCount == 0` and shows it when `remainingCount > 0`.
  6. Empty-state widget is visible when models are empty and hidden once data is loaded.

## 6. Verification Checklist

- [ ] Build succeeds cleanly with `-Wall -Wextra -pedantic -Werror`: `./scripts/build.sh`
- [ ] Full CTest suite passes (including updated icon-uniqueness test + new layout tests): `ctest --test-dir build --output-on-failure`
- [ ] Relative doc paths check passes: `python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict`
- [ ] Function length and conversion checks pass for touched files: `python3 scripts/verify_function_lengths.py apps tests` and `python3 scripts/verify_type_conversions.py apps tests`
- [ ] Visual sanity check screenshot at `1100x700` and `1440x900` confirms no clipped labels, no idle scrollbars, and clear visual hierarchy.

## 7. Follow-Up Optimizations

See [ui_followup_optimizations_plan.md](ui_followup_optimizations_plan.md) for the next-phase backlog (keyboard shortcuts, search clear button, Movies/TV/Music empty states, contextual filter visibility, unlocking `mediaFilesView_` `kColPath`, `Title` column proportions, and layout state persistence).
