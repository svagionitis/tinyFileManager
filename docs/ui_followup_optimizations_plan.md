# Qt6 UI Follow-Up Optimizations Plan

Follow-up backlog of UX, layout, and persistence improvements identified after completing Steps 1-6 of [ui_simplification_plan.md](ui_simplification_plan.md).

Related docs:
- [ui_simplification_plan.md](ui_simplification_plan.md)
- [ui_step5_table_empty_state_plan.md](ui_step5_table_empty_state_plan.md)

---

## 1. Optimization Summary

| # | Priority | Optimization | Primary File(s) |
| :-: | :--- | :--- | :--- |
| 1 | High | Keyboard shortcuts (`Ctrl+F`, `Esc`, `Ctrl+R`/`F5`, `Ctrl+I`, `Ctrl+1..7`) | [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) |
| 2 | High | Native clear button on `filterEdit_` | [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) |
| 3 | High | Empty states for `Movies`, `TV Shows`, and `Music` | [MainWindow.h](../apps/gui-qt/MainWindow.h), [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) |
| 4 | High | Contextual `filterEdit_` visibility & placeholder per page | [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) |
| 5 | Medium | Unlock `mediaFilesView_` `kColPath` (`Interactive` instead of `Stretch`) | [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) |
| 6 | Medium | Favor `Title` over last column on `Movies`/`TV Shows`/`Music` | [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) |
| 7 | Medium | Persist window geometry, splitter sizes, and inspector toggles | [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) |

---

## 2. Roadmap Overview

### ASCII Diagram

```
+-----------------------------------------------------------------------------+
| Phase A (Quick UX Wins)      -> #1 Shortcuts, #2 Clear btn, #5 Unlock Path  |
| Phase B (Consistency)        -> #3 Empty states, #4 Contextual filter, #6   |
| Phase C (State Persistence)  -> #7 Save/restore geometry, splitter, toggles |
+-----------------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart LR
    A["Phase A: Quick UX Wins<br/>#1 Shortcuts | #2 Clear btn | #5 Unlock Path"] --> B["Phase B: Consistency<br/>#3 Empty states | #4 Contextual filter | #6 Title widths"]
    B --> C["Phase C: Persistence<br/>#7 Window, splitter &amp; inspector state"]
```

---

## 3. Detailed Item Specs

### 1. Keyboard Shortcuts
- **Detailed plan:** [ui_followup_shortcuts_clear_plan.md](ui_followup_shortcuts_clear_plan.md)
- **Problem:** `MainWindow.cpp` currently defines zero shortcuts.
- **Change:** Wire `QAction::setShortcut` / `QShortcut` with `Qt::WindowShortcut`:
  - `Ctrl+F` -> focus `filterEdit_` and select all text.
  - `Esc` (scoped to `filterEdit_` via `Qt::WidgetShortcut`) -> clear filter text when non-empty.
  - `Ctrl+R` / `F5` -> trigger `scanAllSources` action.
  - `Ctrl+I` -> toggle `inspectorToggleAct_`.
  - `Ctrl+1` .. `Ctrl+7` -> `navRail_->setCurrentRow(0..6)`.
- **Verify:** Unit test triggering shortcuts/actions offscreen updates active page, filter focus, and inspector visibility cleanly.

### 2. Clear Button in Search Box
- **Detailed plan:** [ui_followup_shortcuts_clear_plan.md](ui_followup_shortcuts_clear_plan.md)
- **Problem:** Clearing `filterEdit_` requires manual text selection + backspace.
- **Change:** Call `filterEdit_->setClearButtonEnabled(true);` in `MainWindow::setupUi()`.
- **Verify:** Assert `filterEdit->isClearButtonEnabled()` in `TestMainWindow.cpp`.

### 3. Empty States for `Movies`, `TV Shows`, and `Music`
- **Detailed plan:** [ui_followup_empty_filter_plan.md](ui_followup_empty_filter_plan.md)
- **Problem:** Only `Files` (page 0) has an empty-state prompt; `Movies`, `TV Shows`, and `Music` still show blank dark rectangles when empty or filtered to 0 rows.
- **Change:** Extract a small reusable helper (e.g. `wrapEmptyState(QTableView*, ...)`) mirroring `filePageStack_` from [ui_step5_table_empty_state_plan.md](ui_step5_table_empty_state_plan.md), keeping `centerStack_` indices (`0..6`) and `tableViewForKey()` unchanged.
  - Empty source -> `"No sources scanned yet"` + **`Add Data Source...`**.
  - Filter miss -> `"No items match the current filter"` + **`Clear Filter`**.
- **Verify:** Extend empty-state tests to cover `Movies`, `TV Shows`, and `Music` transitions (no source -> rows -> filter miss -> clear -> empty).

### 4. Contextual `filterEdit_` Visibility & Placeholder
- **Detailed plan:** [ui_followup_empty_filter_plan.md](ui_followup_empty_filter_plan.md)
- **Problem:** `filterEdit_` stays visible on `Sync Conflicts` (4), `Duplicates` (5), and `Storage Map` (6) where it does not filter those views.
- **Change:** In `MainWindow::selectPage(int index)`:
  - Show `filterEdit_` on pages `0..3` (`Files`, `Movies`, `TV Shows`, `Music`); hide on `4..6`.
  - Update placeholder per page (`"Filter files..."`, `"Filter movies..."`, `"Filter TV shows..."`, `"Filter music..."`).
- **Verify:** Assert `filterEdit->isHidden()` on pages `4..6` and visible with page-specific placeholder on `0..3`.

### 5. Unlock `mediaFilesView_` `kColPath`
- **Detailed plan:** [ui_followup_column_widths_plan.md](ui_followup_column_widths_plan.md)
- **Problem:** `mediaFilesView_` still sets `MediaFilesModel::kColPath` to `QHeaderView::Stretch`, preventing manual dragging (same issue already fixed on `fileView_`).
- **Change:** Switch `MediaFilesModel::kColPath` to `QHeaderView::Interactive` with a sensible default width (e.g. `160 px`).
- **Verify:** Assert `sectionResizeMode(kColPath) == QHeaderView::Interactive` and verify `setColumnWidth(kColPath, ...)` updates width.

### 6. Favor `Title` Over Last Column on `Movies`, `TV Shows`, `Music`
- **Detailed plan:** [ui_followup_column_widths_plan.md](ui_followup_column_widths_plan.md)
- **Problem:** `makeTable()` still sets `setStretchLastSection(true)` on `movieView_`, `tvShowView_`, and `musicView_`, stretching the rightmost metadata column rather than `Title`.
- **Change:** Disable `setStretchLastSection(false)` for those three catalog tables and assign `QHeaderView::Interactive` with a wider default `Title` column (avoiding `ResizeToContents` per the project performance invariant).
- **Verify:** `HeaderResizeModesAvoidResizeToContentsAndSampleBound` stays green and `Title` is the widest default column on all three views.

### 7. Persist Window Geometry, Splitter Sizes & Inspector Toggles
- **Detailed plan:** [ui_followup_window_persistence_plan.md](ui_followup_window_persistence_plan.md)
- **Problem:** Resizing the window, dragging `mainSplitter_`, or toggling `Show Inspector` / `Show Traffic Inspector` resets on restart.
- **Change:** Save/restore window geometry, `mainSplitter_->saveState()`/`restoreState()`, and toggle states via existing app settings storage (`QSettings` or `UiViewPrefs`) using safe defaults when missing/corrupt.
- **Verify:** Unit test round-trip save/restore and verify corrupt/empty blobs fall back cleanly to default layout (`{170, 670, 260}` with inspector hidden).

---

## 4. Verification Gate (Per Phase)

- Build: `cmake --build build -j$(nproc)` (zero warnings under `-Wall -Wextra -pedantic -Werror`).
- Full CTest suite: `ctest --test-dir build --output-on-failure`.
- Static checks: `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_iwyu_cstdint.py --strict`, and `verify_relative_paths.py --strict`.
