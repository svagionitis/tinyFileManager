# Qt Header Resize Mode & Bounded Column Sizing Plan

Audit and plan for keeping `QHeaderView::ResizeToContents` out of all large models in `apps/gui-qt/` and adding bounded `O(1)` sample-based initial column sizing for unpersisted tables.

---

## 1. Current Baseline Audit

- **Zero `ResizeToContents` calls exist:** `grep -rn "ResizeToContents\|resizeColumnsToContents" apps/gui-qt` returns **0 hits**.
- **Zero explicit `setSectionResizeMode()` calls exist:** all tables inherit Qt's default `QHeaderView::Interactive`.
- **Gap on first launch (no persisted layout):** `MainWindow::applyTableLayout()` in [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) returns early when `controller_.tableLayout(tableKey)` is empty, leaving every column at Qt's flat `100 px` default (narrow for `Title`/`Path`/`Badges`, overly wide for `Year`/`Track`).

---

## 2. Architecture & Helper Design

### ASCII Diagram

```text
+-----------------------------------------------------------------------+
|             BOUNDED HEADER SIZING ARCHITECTURE                        |
|                                                                       |
|  [ThemePalette.{h,cpp}]                                               |
|    • kHeaderSampleRows  = 50   (cap rows measured during auto-fit)    |
|    • kHeaderMinColWidth = 56   (px floor)                             |
|    • kHeaderMaxColWidth = 420  (px ceiling)                           |
|    • sampleResizeColumns(QTableView*, maxRows, minW, maxW)            |
|        - Keeps every section in QHeaderView::Interactive              |
|        - Measures header text + first min(rowCount, maxRows) rows     |
|        - Clamps each section width to [minW, maxW]                    |
|                     │                                                 |
|         ┌───────────┴───────────┐                                     |
|         ▼                       ▼                                     |
|  [Persisted TableColumnLayout]  [No Saved Layout]                     |
|   Restore user widths/order     Apply Interactive + sensible initial  |
|   (existing applyTableLayout)   widths for numeric/badge columns      |
+-----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart LR
    MW["MainWindow::applyTableLayout"] --> HAS{"Saved Layout?"}
    HAS -->|Yes| RESTORE["Restore TableColumnLayout (order, widths, hidden)"]
    HAS -->|No| DEFAULTS["Keep QHeaderView::Interactive + fixed initial widths"]
    DEFAULTS --> SAMPLE["ThemePalette::sampleResizeColumns (cap 50 rows)"]
```

---

## 3. Design Decisions & Safety Invariants

1. **Never use `QHeaderView::ResizeToContents`:** it queries `sizeHint` for every row on layout/reset, degrading to `O(N)` stalls on 5,000+ row libraries.
2. **Preserve `QHeaderView::Interactive` on all columns:** users must remain able to resize columns manually, and persisted `TableColumnLayout` widths must keep working unchanged.
3. **Never overwrite persisted user layouts:** initial defaults and `sampleResizeColumns()` run only when `controller_.tableLayout(tableKey)` has no saved entry.
4. **Bounded sampling:** `sampleResizeColumns()` inspects at most `min(rowCount, kHeaderSampleRows)` rows (default `50`), clamping every width to `[kHeaderMinColWidth, kHeaderMaxColWidth]` (`[56, 420]` px).
5. **Defensive guards:** handle `nullptr` view, `nullptr` model, `nullptr` header, `0` columns, `0` rows, and inverted `minW > maxW` / `maxRows <= 0` safely.
6. **Strict compliance:** `#pragma once`, explicit IWYU includes, `{}` initialization, `[[nodiscard]]`, and function names `< 30` chars.

---

## 4. Planned File Changes

1. **`apps/gui-qt/ThemePalette.h` & `apps/gui-qt/ThemePalette.cpp`**
   - Add constants:
     - `inline constexpr int kHeaderSampleRows{50};`
     - `inline constexpr int kHeaderMinColWidth{56};`
     - `inline constexpr int kHeaderMaxColWidth{420};`
   - Add `void sampleResizeColumns(QTableView* view, int maxSampleRows = kHeaderSampleRows, int minWidth = kHeaderMinColWidth, int maxWidth = kHeaderMaxColWidth);`.
2. **`apps/gui-qt/MainWindow.cpp`**
   - Keep `applyTableLayout()` restoring saved `TableColumnLayout` identically.
   - When no saved layout exists, ensure `Interactive` resize mode and apply crisp initial column widths for numeric/status/badge columns on `movieView_`, `tvShowView_`, `musicView_`, `fileView_`, and `mediaFilesView_`.
3. **`tests/FileManagerQtTests/TestMainWindow.cpp`**
   - Add `HeaderResizeModesAvoidResizeToContentsAndSampleBound`:
     - Asserts zero `QHeaderView::ResizeToContents` sections across all `MainWindow` `QTableView`s and `QTreeView`s.
     - Tests `sampleResizeColumns()` with `nullptr`, empty model, `0` columns, inverted `[minWidth, maxWidth]`, and `maxSampleRows <= 0`.
     - Tests clamping (`minWidth` floor on short text, `maxWidth` ceiling on very long text).
     - Tests bounded sampling on a 1,000-row model (row 999 outlier width is ignored when `maxSampleRows = 10`, proving `O(sample)` behavior).
     - Verifies all sections remain `QHeaderView::Interactive` after `sampleResizeColumns()`.

---

## 5. Rollout Phases (Verifiable Steps)

1. **Step 1 — Add constants & `sampleResizeColumns()`** in [ThemePalette.h](../apps/gui-qt/ThemePalette.h) and [ThemePalette.cpp](../apps/gui-qt/ThemePalette.cpp).
   - *verify:* `GuiQtCore` builds cleanly with 0 warnings.
2. **Step 2 — Apply unpersisted initial column defaults** in [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp).
   - *verify:* existing `ContextMenusColumnCustomizationAndFilterPresets` test passes unchanged.
3. **Step 3 — Add edge-case unit tests** in [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp).
   - *verify:* static checks and `TestFileManagerQt` pass with zero regressions.

---

## 6. Verification Commands

```bash
# Confirm zero ResizeToContents calls remain
! grep -rn "ResizeToContents\|resizeColumnsToContents" apps/gui-qt

# Static compliance checks
python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py \
  --files apps/gui-qt/ThemePalette.h apps/gui-qt/ThemePalette.cpp apps/gui-qt/MainWindow.cpp tests/FileManagerQtTests/TestMainWindow.cpp \
  --strict
python3 scripts/verify_function_lengths.py apps/gui-qt tests/FileManagerQtTests
python3 scripts/verify_type_conversions.py apps/gui-qt tests/FileManagerQtTests
python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict

# Build & targeted Qt tests
cmake --build build --target TestFileManagerQt -j 4
env LD_LIBRARY_PATH=/home/theon/Qt/6.4.2/gcc_64/lib QT_QPA_PLATFORM=offscreen \
  ./build/tests/FileManagerQtTests/TestFileManagerQt \
  --gtest_filter="*HeaderResizeModes*:*ContextMenusColumnCustomization*" --gtest_brief=1
```
