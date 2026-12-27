# Qt Typography & Spacing Implementation Plan

Plan to apply consistent row heights, header padding, tabular numeric font helpers, and inspector breathing room across `apps/gui-qt/` with minimal, surgical changes.

---

## 1. Architecture & Tokens

### ASCII Diagram

```text
+-----------------------------------------------------------------------+
|                   TYPOGRAPHY & SPACING TOKENS                         |
|                                                                       |
|  apps/gui-qt/ThemePalette.{h,cpp}                                     |
|    • kTableRowHeight   = 26 px   (table/tree default row height)      |
|    • kInspectorMargin  = 10 px   (inspector outer margin)             |
|    • kInspectorSpacing =  8 px   (inspector vertical rhythm)          |
|    • tabularFont() -> FixedFont @ 11 px (size/duration/bitrate cols)  |
|                     │                                                 |
|         ┌───────────┼───────────┐                                     |
|         ▼           ▼           ▼                                     |
|  [MainWindow.cpp] [ThemeDark.qss] [VisualInspectorWidget.cpp]         |
|  row height = 26  header pad 6x10 margins 10 / spacing 8              |
+-----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart LR
    T["ThemePalette.{h,cpp} (Tokens + tabularFont())"]
    T --> MW["MainWindow.cpp (makeTable + mediaFilesView_)"]
    T --> VI["VisualInspectorWidget.cpp (margins 10 / spacing 8)"]
    QSS["ThemeDark.qss (QHeaderView::section padding 6px 10px)"]
```

---

## 2. Planned File Changes

1. **`apps/gui-qt/ThemePalette.h` & `ThemePalette.cpp`**
   - Add shared UI spacing constants:
     - `inline constexpr int kTableRowHeight{26};`
     - `inline constexpr int kInspectorMargin{10};`
     - `inline constexpr int kInspectorSpacing{8};`
   - Add `[[nodiscard]] QFont tabularFont();` returning `QFontDatabase::systemFont(QFontDatabase::FixedFont)` sized to `11 px` (for size, duration, bitrate, and year columns).
2. **`apps/gui-qt/MainWindow.cpp`**
   - In `makeTable(...)` and for `mediaFilesView_`:
     - Set `verticalHeader()->setDefaultSectionSize(tfm::gui::kTableRowHeight);`
     - Set `verticalHeader()->setMinimumSectionSize(tfm::gui::kTableRowHeight);`
   - Preserve existing header visibility and column layouts.
3. **`apps/gui-qt/resources/ThemeDark.qss`**
   - Bump `QHeaderView::section` padding from `5px 8px` to `6px 10px`.
   - Add subtle `QTableView::item, QTreeView::item { padding: 2px 6px; }` for horizontal breathing room.
4. **`apps/gui-qt/VisualInspectorWidget.cpp`**
   - Update `root->setContentsMargins(6, 6, 6, 6)` -> `root->setContentsMargins(kInspectorMargin, kInspectorMargin, kInspectorMargin, kInspectorMargin)`.
   - Update `root->setSpacing(6)` -> `root->setSpacing(kInspectorSpacing)`.
5. **`tests/FileManagerQtTests/TestMainWindow.cpp`**
   - Add `TypographySpacingAndTabularFontApplied`:
     - Verifies `kTableRowHeight == 26`, `tabularFont().pixelSize() == 11`, and `QFontInfo(tabularFont()).fixedPitch()` is `true` (or font family non-empty on headless offscreen).
     - Verifies all `MainWindow` `QTableView`s have `verticalHeader()->defaultSectionSize() == kTableRowHeight`.
     - Verifies `ThemeDark.qss` contains `QHeaderView::section` with `padding: 6px 10px`.

---

## 3. Verification Steps

1. Apply edits to `ThemePalette.{h,cpp}`, `MainWindow.cpp`, `ThemeDark.qss`, `VisualInspectorWidget.cpp`, and `TestMainWindow.cpp`.
2. Run static checks:
   - `python .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files apps/gui-qt/ThemePalette.h apps/gui-qt/ThemePalette.cpp apps/gui-qt/MainWindow.cpp apps/gui-qt/VisualInspectorWidget.cpp tests/FileManagerQtTests/TestMainWindow.cpp --strict`
   - `python scripts/verify_function_lengths.py apps/gui-qt tests/FileManagerQtTests`
   - `python .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict`
3. Build & run `TestFileManagerQt` (`ctest -R TestFileManagerQt` + `--gtest_brief=1`, expect **40/40 passed**, 0 warnings).
