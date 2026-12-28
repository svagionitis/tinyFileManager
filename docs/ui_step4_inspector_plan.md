# Step 4 Detailed Plan: Simplify Right Inspector Tabs & Default Visibility

Detailed implementation plan for **Step 4** of [ui_simplification_plan.md](ui_simplification_plan.md): shorten inspector tab labels so they never clip, hide `Traffic` by default behind a `Tools` toggle, collapse the inspector on empty startup, reveal it on selection, and fix `mediaFilesView_` column sizing.

Related docs:
- [ui_simplification_plan.md](ui_simplification_plan.md)
- [ui_step1_toolbar_menus_plan.md](ui_step1_toolbar_menus_plan.md)
- [ui_step3_nav_rail_plan.md](ui_step3_nav_rail_plan.md)
- [rich_visual_inspector_panel_plan.md](rich_visual_inspector_panel_plan.md)

---

## 1. Goals & Non-Goals

**Goals**
- Shorten tab labels so `Files`, `Details`, and `NFO` fit cleanly inside `260 px` with zero `<>` tab scroll buttons.
- Hide the developer-oriented `Traffic` tab by default (`setTabVisible(3, false)`) and expose a checkable **`Show Traffic Inspector`** toggle in the `Tools` menu.
- Hide the entire `inspectorTabs_` pane on startup when nothing is selected; expose a checkable **`Show Inspector`** toggle in the `Tools` menu and auto-reveal on valid Movie, TV Show, or Song selection.
- Fix `mediaFilesView_` column sizing so `Path` stretches while `Kind` and `Size` stay unclipped inside the narrow inspector.
- Keep `MainWindow::trafficInspector()` non-null and functional even when the tab/pane is hidden.

**Non-Goals**
- Do not modify `VisualInspectorWidget`, `TrafficInspectorWidget`, or `MediaFilesModel`.
- Do not remove existing `"Media Files"` / `"Raw NFO"` strings from `EntityEditDialog` or `i18n/tfm_*.ts`.
- Do not change `fileView_` columns, empty state, or `TaskProgressBarWidget` (Steps 5-6).

---

## 2. Target Inspector Layout & State Transitions

### ASCII Diagram

```
+-----------------------------------------------------------------------------+
| Startup (no selection):                                                     |
|   navRail_ (170 px) | centerWrap (930 px) | [inspectorTabs_ hidden]         |
+-----------------------------------------------------------------------------+

+-----------------------------------------------------------------------------+
| Item selected OR Tools -> Show Inspector checked:                           |
|   navRail_ (170 px) | centerWrap (670 px) | [Files | Details | NFO] (260 px)|
|                                           | Kind | Path          | Size     |
+-----------------------------------------------------------------------------+

+-----------------------------------------------------------------------------+
| Tools -> Show Traffic Inspector checked:                                    |
|   ... | [Files | Details | NFO | Traffic] (switches active tab to Traffic)  |
+-----------------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    START["Startup: inspectorTabs_ hidden,<br/>Traffic tab hidden"] --> SEL{"Valid Movie / TV / Song<br/>selection?"}
    SEL -->|Yes| SHOW["setInspectorVisible(true)"]
    TOG_INS["Tools -> Show Inspector"] -->|"toggled(checked)"| SHOW_M["setInspectorVisible(checked)"]
    TOG_TR["Tools -> Show Traffic Inspector"] -->|"toggled(checked)"| TR["setTabVisible(3, checked)<br/>if checked: show inspector & select tab 3"]
```

---

## 3. File-by-File Code Changes

### 3.1 [MainWindow.h](../apps/gui-qt/MainWindow.h)
- Add private helpers (`< 30` chars):
  - `void setInspectorVisible(bool visible);`
- Add private action pointers (initialized with `{nullptr}`):
  - `QAction* inspectorToggleAct_{nullptr};`
  - `QAction* trafficToggleAct_{nullptr};`
- Note: Keep `[[nodiscard]] TrafficInspectorWidget* trafficInspector() noexcept` unchanged so existing callers and tests keep working.

### 3.2 [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp)
- On `inspectorTabs_`:
  - `inspectorTabs_->setObjectName(QStringLiteral("inspectorTabs"));`
  - `inspectorTabs_->setUsesScrollButtons(false);`
  - Tab labels in `setupUi()` and `retranslateUi()`:
    - `0`: `tr("Files")` (was `Media Files`)
    - `1`: `tr("Details")`
    - `2`: `tr("NFO")` (was `Raw NFO`)
    - `3`: `tr("Traffic")`
  - Hide `Traffic` by default: `inspectorTabs_->setTabVisible(3, false);`
  - Hide `inspectorTabs_` by default: `inspectorTabs_->setVisible(false);`
- On `mediaFilesView_` ([MediaFilesModel.h](../libs/FileManagerQt/MediaFilesModel.h) has `kColKind=0`, `kColPath=1`, `kColSize=2`, `kColModified=3`, `kColBadges=4`):
  - `header->setStretchLastSection(false);`
  - `header->setSectionResizeMode(tfm::qt::MediaFilesModel::kColKind, QHeaderView::ResizeToContents);`
  - `header->setSectionResizeMode(tfm::qt::MediaFilesModel::kColPath, QHeaderView::Stretch);`
  - `header->setSectionResizeMode(tfm::qt::MediaFilesModel::kColSize, QHeaderView::ResizeToContents);`
  - `header->setSectionResizeMode(tfm::qt::MediaFilesModel::kColBadges, QHeaderView::ResizeToContents);`
  - `mediaFilesView_->setColumnHidden(tfm::qt::MediaFilesModel::kColModified, true);`
- In `setupToolbar()`, append a separator and two checkable actions (`QAction::NoRole`, no icon so the 27-icon uniqueness contract in `ToolbarAndNavRailIconsAreAllDistinctAndNonNull` is untouched) to `toolsMenu_`:
  - `inspectorToggleAct_`: `tr("Show Inspector")`, objectName `"toggleInspectorAct"`, default unchecked.
  - `trafficToggleAct_`: `tr("Show Traffic Inspector")`, objectName `"toggleTrafficAct"`, default unchecked.
  - Wire `inspectorToggleAct_::toggled` -> `setInspectorVisible(checked)`.
  - Wire `trafficToggleAct_::toggled` ->
    - `inspectorTabs_->setTabVisible(3, checked);`
    - If `checked`: `setInspectorVisible(true); inspectorTabs_->setCurrentIndex(3);`
    - If `!checked` and `currentIndex() == 3`: switch to tab `0`.
- Implement `MainWindow::setInspectorVisible(bool visible)`:
  - Guard `if (inspectorTabs_ == nullptr) { return; }`.
  - Sync `inspectorToggleAct_` checked state with `QSignalBlocker` (avoids recursive toggle).
  - `inspectorTabs_->setVisible(visible);`
  - If `visible` and `mainSplitter_ != nullptr`: ensure pane 2 gets at least `260 px` if currently `0`.
- Auto-reveal on selection: in `movieView_`, `tvShowView_`, and `musicView_` `currentRowChanged` lambdas, when `curr.isValid()`, call `setInspectorVisible(true);` right after `controller_.select*(...)`.
- In `retranslateUi()`: update `inspectorTabs_` tab texts (`Files`, `Details`, `NFO`, `Traffic`) and the two toggle action labels.

### 3.3 Existing Test Impact & New Tests ([TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp))
- **Existing tests to update deliberately:**
  1. `ToolbarAndNavRailIconsAreAllDistinctAndNonNull`:
     - Filter `toolsMenu` actions to exclude `inspectorToggleAct_` and `trafficToggleAct_` (or check `act->isCheckable()`? Even cleaner: skip `isCheckable()` view toggles so the 20 tool actions / 27 unique chrome icons contract stays exact and strict).
  2. `ToolbarMenusLayoutAndEdgeCases`:
     - Update `toolsMenu` expected separator count from `1` to `2` and allow checkable view-toggle actions in `toolsMenu` to omit icons.
  3. `NavRailBoundsAndSplitterSizingPolicy`:
     - On startup, `inspectorTabs_` is hidden, so assert `initSizes[2] == 0`.
     - Trigger `toggleInspectorAct` and assert `sizes[2] >= 260`, then verify narrow (`800x600`) and wide (`1600x900`) resize invariants with the inspector open.
- **New regression & edge-case tests:**
  1. `InspectorTabsDefaultStateAndToggles`:
     - Assert `inspectorTabs` is hidden on startup and `isTabVisible(3)` (`Traffic`) is `false`.
     - Assert visible tab texts are `"Files"`, `"Details"`, `"NFO"`.
     - Assert `mediaFilesView_` hides `kColModified` and stretches `kColPath`.
     - Assert `win.trafficInspector()` is non-null even while hidden.
     - Toggle `toggleTrafficAct` ON -> asserts `Traffic` tab visible, inspector visible, active index is `3`.
     - Toggle `toggleTrafficAct` OFF -> asserts `Traffic` tab hidden and active index falls back to `0`.
     - Toggle `toggleInspectorAct` OFF -> asserts inspector hidden.
  2. `InspectorAutoRevealsOnCatalogSelection`:
     - Seed a movie in `ctrl.movieModel()`.
     - Assert inspector starts hidden; select row 0 in `movieView_` -> assert inspector becomes visible.

---

## 4. Verification Steps

1. **Build:** `cmake --build build -j$(nproc)` -> verify: zero warnings under `-Wall -Wextra -pedantic -Werror`.
2. **Full test suite:** `ctest --test-dir build --output-on-failure` -> verify: 100% pass (including updated toolbar/nav-rail tests and new inspector tests).
3. **Static checks:**
   - `python3 scripts/verify_function_lengths.py apps tests`
   - `python3 scripts/verify_type_conversions.py apps tests`
   - `python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files apps/gui-qt/MainWindow.h apps/gui-qt/MainWindow.cpp tests/FileManagerQtTests/TestMainWindow.cpp --strict`
   - `python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict --files docs/ui_step4_inspector_plan.md docs/ui_simplification_plan.md docs/rich_visual_inspector_panel_plan.md`
4. **Visual check:** Launch `tfm-gui` at `1100x700` and confirm inspector starts hidden, opens cleanly on selection, shows `Files | Details | NFO` with no scroll arrows, and `Kind | Path | Size` fit cleanly.
