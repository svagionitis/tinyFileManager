# Detailed Plan: Keyboard Shortcuts & Search Clear Button

Detailed implementation plan for items **#1 (Keyboard Shortcuts)** and **#2 (Clear Button in Search Box)** of [ui_followup_optimizations_plan.md](ui_followup_optimizations_plan.md).

Related docs:
- [ui_followup_optimizations_plan.md](ui_followup_optimizations_plan.md)
- [ui_simplification_plan.md](ui_simplification_plan.md)

---

## 1. Goals & Non-Goals

**Goals**
- Enable native one-click clear button inside `filterEdit_` (`setClearButtonEnabled(true)`).
- Wire deterministic, cross-platform keyboard shortcuts (Linux + Windows):
  - `Ctrl+F`: focus `filterEdit_` and select all text (`Qt::WindowShortcut`).
  - `Esc`: clear `filterEdit_` immediately and cancel pending debounce (`Qt::WidgetShortcut`, scoped strictly to `filterEdit_`).
  - `F5` / `Ctrl+R`: trigger `scanAllAct` (`Qt::WindowShortcut`).
  - `Ctrl+I`: toggle `inspectorToggleAct_` (`Qt::WindowShortcut`).
  - `Ctrl+1` .. `Ctrl+7`: switch `navRail_` rows `0..6` (`Qt::WindowShortcut`).
- Update tooltips/placeholder cleanly so shortcuts are discoverable without cluttering buttons.
- Preserve existing `ToolbarAndNavRailIconsAreAllDistinctAndNonNull` and `ToolbarMenusLayoutAndEdgeCases` contracts.

**Non-Goals**
- Do not change `filterEdit_` visibility per page (item #4 in [ui_followup_optimizations_plan.md](ui_followup_optimizations_plan.md)).
- Do not add empty states for `Movies`/`TV Shows`/`Music` (item #3).
- Do not touch Tier 1 Core or Tier 2 `FileManagerQt`.

---

## 2. Shortcut Matrix & Architecture

### ASCII Diagram

```
+-----------------------------------------------------------------------------+
|                           MainWindow Shortcut Map                           |
|                                                                             |
|  [Window-scoped]                                                            |
|    Ctrl+F       -> filterEdit_->setFocus() + selectAll()                    |
|    F5 / Ctrl+R  -> scanAllAct->trigger()  (Scan All Sources)                |
|    Ctrl+I       -> inspectorToggleAct_->toggle()  (Show/Hide Inspector)     |
|    Ctrl+1..7    -> navRail_->setCurrentRow(0..6)                            |
|                                                                             |
|  [Widget-scoped: filterEdit_ only]                                          |
|    Esc          -> if non-empty: clear() + setFilterText("")                |
|    [x] button   -> native QLineEdit clear action                            |
+-----------------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    MW["MainWindow (setupShortcuts())"] --> F["Ctrl+F (WindowShortcut)<br/>focus + selectAll filterEdit_"]
    MW --> R["F5 / Ctrl+R (scanAllAct)<br/>scanAllSources()"]
    MW --> I["Ctrl+I (inspectorToggleAct_)<br/>setInspectorVisible(!vis)"]
    MW --> N["Ctrl+1..7 (WindowShortcut)<br/>navRail_->setCurrentRow(0..6)"]
    FE["filterEdit_ (clearButtonEnabled = true)"] --> E["Esc (WidgetShortcut)<br/>clear + setFilterText('')"]
```

---

## 3. File-by-File Code Changes

### 3.1 [MainWindow.h](../apps/gui-qt/MainWindow.h)
- Add private helper (`< 30` chars):
  - `void setupShortcuts();`
- Add private member pointer (initialized with `{nullptr}`):
  - `QAction* scanAllAct_{nullptr};` (so `setupShortcuts()` can attach `F5` / `Ctrl+R` cleanly without searching `mainToolBar_->actions()`).

### 3.2 [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp)
- Add `#include <QKeySequence>` and `#include <QShortcut>` (IWYU).
- On `filterEdit_` in `setupUi()`:
  - `filterEdit_->setObjectName(QStringLiteral("filterEdit"));`
  - `filterEdit_->setClearButtonEnabled(true);`
  - Update placeholder in `setupUi()` and `retranslateUi()`: `tr("Filter files, movies, music... (Ctrl+F)")`.
- In `setupToolbar()`:
  - Store `scanAllAct_` (instead of local `scanAllAct`).
  - Set `scanAllAct_->setToolTip(tr("Scan All Sources (F5 / Ctrl+R)"))`.
  - Set `inspectorToggleAct_->setShortcut(QKeySequence{Qt::CTRL | Qt::Key_I});` and `inspectorToggleAct_->setShortcutContext(Qt::WindowShortcut);`.
  - Call `setupShortcuts();` at the end of `setupToolbar()` (after `scanAllAct_` and `inspectorToggleAct_` exist).
- Implement `MainWindow::setupShortcuts()`:
  - Assign `scanAllAct_->setShortcuts({QKeySequence{Qt::Key_F5}, QKeySequence{Qt::CTRL | Qt::Key_R}});` and `scanAllAct_->setShortcutContext(Qt::WindowShortcut);`.
  - Create `QShortcut` for `Ctrl+F` (`objectName = "shortcutFocusFilter"`, `Qt::WindowShortcut`): focuses `filterEdit_` and calls `selectAll()`.
  - Create `QShortcut` for `Esc` (`objectName = "shortcutClearFilter"`, parented to `filterEdit_`, `Qt::WidgetShortcut`): when `!filterEdit_->text().isEmpty()`, clears `filterEdit_` and calls `setFilterText(QString{})` immediately (cancelling pending debounce).
  - Loop `i = 0..6`: create `QShortcut` for `Qt::CTRL | (Qt::Key_1 + i)` (`objectName = "shortcutPage1".."shortcutPage7"`, `Qt::WindowShortcut`): calls `navRail_->setCurrentRow(i)` if `navRail_ != nullptr && i < navRail_->count()`.
- Note on `QShortcut` ownership: pass `this` (or `filterEdit_` for `Esc`) as parent using `std::make_unique<QShortcut>(...)` followed by `.release()` (no raw `new`).
- Note on `Esc` scope: `Qt::WidgetShortcut` ensures pressing `Esc` in modal dialogs (`DataSourcesDialog`, `EntityEditDialog`, `TaskPopupDialog`) closes those dialogs without clearing the main filter.

### 3.3 [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp)
- **Existing tests:** Zero changes required (`ToolbarAndNavRailIconsAreAllDistinctAndNonNull` and `ToolbarMenusLayoutAndEdgeCases` stay unchanged because no actions are added/removed from the toolbar or menus).
- **New regression & edge-case tests:**
  1. `FilterEditClearButtonAndEscShortcut`:
     - Assert `filterEdit->isClearButtonEnabled()` is `true`.
     - Assert `shortcutClearFilter` has key `Qt::Key_Escape` and context `Qt::WidgetShortcut`.
     - Set text `"matrix"`, emit `activated()` on `shortcutClearFilter` -> assert `filterEdit->text().isEmpty()` and `!win.hasPendingFilter()`.
     - Emit `activated()` again when already empty -> safe no-op (no crash).
  2. `MainWindowShortcutsWireActionsAndPages`:
     - Assert `shortcutFocusFilter` has `Ctrl+F` and `Qt::WindowShortcut`.
     - Assert `toggleInspectorAct` has shortcut `Ctrl+I`.
     - Assert `Scan` toolbar action has shortcuts `{F5, Ctrl+R}` and non-empty tooltip.
     - For `i = 0..6`, locate `shortcutPage<i+1>`, emit `activated()`, and assert `win.currentPage() == i`.

---

## 4. Verification Steps

1. **Build:** `cmake --build build -j$(nproc)` -> verify: zero warnings under `-Wall -Wextra -pedantic -Werror`.
2. **Full test suite:** `ctest --test-dir build --output-on-failure` -> verify: 100% pass (all 449+ tests).
3. **Static checks:**
   - `python3 scripts/verify_function_lengths.py apps tests`
   - `python3 scripts/verify_type_conversions.py apps tests`
   - `python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files apps/gui-qt/MainWindow.h apps/gui-qt/MainWindow.cpp tests/FileManagerQtTests/TestMainWindow.cpp --strict`
   - `python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict --files docs/ui_followup_shortcuts_clear_plan.md docs/ui_followup_optimizations_plan.md`
4. **Manual spot check:** Launch `tfm-gui`, test `Ctrl+F` -> type -> click `x` and `Esc`, `Ctrl+1..7`, `Ctrl+I`, and `F5`/`Ctrl+R`.
