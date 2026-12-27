# Base Style (`Fusion`) + `QPalette` + Lean QSS Plan

Implementation plan to replace the global `QMainWindow, QWidget` color override in [ThemeDark.qss](../apps/gui-qt/resources/ThemeDark.qss) with the Qt `Fusion` base style, a single dark `QPalette`, and a lean structural QSS sheet applied consistently across `MainWindow` and all dialogs.

---

## 1. Current Problems

1. [main.cpp](../apps/gui-qt/main.cpp) does not set `Fusion` style or an application-level `QPalette`, so dialogs, buttons, scrollbars, combo boxes, menus, and disabled states mix native OS colors with dark QSS.
2. [ThemeDark.qss](../apps/gui-qt/resources/ThemeDark.qss) applies `QMainWindow, QWidget { background-color: ...; color: ...; }`, which forces stylesheet painting on every widget, increases style-polish cost, and overrides disabled/inactive palette roles.
3. `MainWindow::applyDarkTheme()` calls `setStyleSheet(...)` on the `MainWindow` instance rather than configuring `QApplication` style/palette once.

---

## 2. Target Architecture

### ASCII Diagram

```text
+-----------------------------------------------------------------------+
|                       QT6 THEMING PIPELINE                            |
|                                                                       |
|  [apps/gui-qt/ThemePalette.{h,cpp}]                                   |
|    • makeDarkPalette() -> exact token map for Active/Inactive/Disabled|
|    • applyDarkTheme(QApplication& app) -> Fusion + QPalette + QSS     |
|                     │                                                 |
|                     ▼                                                 |
|  [1. QStyleFactory::create("Fusion")]   (consistent base metrics)     |
|  [2. app.setPalette(makeDarkPalette())] (all widgets, menus, dialogs) |
|  [3. Lean ThemeDark.qss]                (radius, padding, accent bar) |
+-----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart LR
    A["main.cpp / MainWindow::applyDarkTheme()"] --> B["Fusion Base Style"]
    B --> C["makeDarkPalette() (Active / Inactive / Disabled)"]
    C --> D["Lean ThemeDark.qss (Structure & Accent Only)"]
    D --> E["MainWindow + All Dialogs + Menus + Tooltips"]
```

---

## 3. Exact Token Mapping (`ThemeDark.qss` -> `QPalette`)

| `QPalette::ColorRole` | Hex | Replaces / Covers |
| :--- | :--- | :--- |
| `Window` | `#1a1c1e` | `QMainWindow`, dialogs, panels |
| `WindowText` | `#e2e4e7` | Default labels & text (disabled: `#6b7280`) |
| `Base` | `#202327` | `QLineEdit`, `QPlainTextEdit`, `QTableView`, `QTreeView`, `QListWidget` |
| `AlternateBase` | `#24282d` | Alternating table/tree row tint |
| `Text` | `#e2e4e7` | Input/item text (disabled: `#6b7280`) |
| `Button` | `#262a2f` | `QPushButton`, `QHeaderView::section`, `QTabBar` |
| `ButtonText` | `#e2e4e7` | Button labels (disabled: `#6b7280`) |
| `BrightText` | `#ffffff` | High-contrast active/error text |
| `ToolTipBase` | `#262a2f` | Tooltips |
| `ToolTipText` | `#e2e4e7` | Tooltip text |
| `Highlight` | `#2b5b84` | Selection background |
| `HighlightedText` | `#ffffff` | Selection foreground |
| `Link` | `#4da3ff` | Clickable links & selected tab accent |
| `Mid` / `Dark` | `#2d3136` / `#141618` | Borders / sunken status bar |
| `PlaceholderText` | `#7c8590` | Search/filter input placeholders |

Disabled group (`QPalette::Disabled`) dims `WindowText`, `Text`, and `ButtonText` to `#6b7280` so disabled controls remain legible and distinct.

---

## 4. Planned File Changes

1. **`apps/gui-qt/ThemePalette.{h,cpp}`** (new, co-located, zero Qt in Core — Tier 3 only)
   - `[[nodiscard]] QPalette makeDarkPalette();`
   - `[[nodiscard]] bool applyDarkTheme(QApplication& app);`
   - Applies `Fusion` style (if available), sets `makeDarkPalette()`, loads `:/themes/ThemeDark.qss`, and applies it on `app` (falling back safely to palette-only if QSS fails to open).
2. **`apps/gui-qt/CMakeLists.txt`**
   - Register `ThemePalette.h` and `ThemePalette.cpp` in `GuiQtCore`.
3. **`apps/gui-qt/resources/ThemeDark.qss`**
   - Remove the global `QMainWindow, QWidget { background-color; color; }` block and redundant `selection-*` / `background-color` rules already supplied by `QPalette`.
   - Keep only lean structural polish:
     - Input/view `border: 1px solid #2d3136; border-radius: 4px;`
     - `QHeaderView::section` padding, border, `font-weight: 600`
     - `QTabWidget::pane` border & radius
     - `QTabBar::tab` padding, radius, selected bottom accent bar (`#4da3ff`)
     - `QStatusBar` top border (`#2d3136`)
     - `QListWidget::item` padding, margin, radius, sidebar selection pill (`#1e293b` / `#38bdf8`)
     - `QToolBar` spacing, padding, bottom border
   - Set base font (`12px` sans-serif) via `QApplication::setFont()` instead of wildcard QSS.
4. **`apps/gui-qt/main.cpp`**
   - Call `static_cast<void>(tfm::gui::applyDarkTheme(app));` before creating/showing `MainWindow`.
5. **`apps/gui-qt/MainWindow.cpp`**
   - Keep `MainWindow::applyDarkTheme()` as a backward-compatible wrapper calling `tfm::gui::applyDarkTheme(*qApp)` when `qApp != nullptr`, so existing callers keep working cleanly.
6. **`tests/FileManagerQtTests/TestMainWindow.cpp`**
   - Add a focused test `DarkThemeAppliesFusionPaletteAndLeanQss`:
     - Verifies `applyDarkTheme()` returns `true`.
     - Checks `QPalette::Window`, `Base`, `Highlight`, and `Disabled` `WindowText` tokens.
     - Confirms global `QMainWindow, QWidget` background override is absent from loaded QSS.
     - Verifies `Fusion` style is active when available in the offscreen plugin.

---

## 5. Verification Steps

1. Implement `ThemePalette.{h,cpp}`, lean `ThemeDark.qss`, `main.cpp`, `MainWindow.cpp`, and `CMakeLists.txt` -> verify: `cmake --build build --config RelWithDebInfo --target TestFileManagerQt`.
2. Add `DarkThemeAppliesFusionPaletteAndLeanQss` to [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp) -> verify: `ctest --test-dir build -C RelWithDebInfo -R TestFileManagerQt --output-on-failure` (all **38/38** GTest cases pass, 0 warnings).
3. Run static checks -> verify:
   - `python .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files apps/gui-qt/ThemePalette.h apps/gui-qt/ThemePalette.cpp apps/gui-qt/main.cpp apps/gui-qt/MainWindow.cpp tests/FileManagerQtTests/TestMainWindow.cpp --strict`
   - `python scripts/verify_function_lengths.py apps/gui-qt tests/FileManagerQtTests`
   - `python .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict`
