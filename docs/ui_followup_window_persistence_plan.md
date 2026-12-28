# Detailed Plan: Persist Window Geometry, Splitter Sizes & Inspector Toggles

Detailed implementation plan for item **#7 (Persist Window Geometry, Splitter Sizes & Inspector Toggles)** of [ui_followup_optimizations_plan.md](ui_followup_optimizations_plan.md).

Related docs:
- [ui_followup_optimizations_plan.md](ui_followup_optimizations_plan.md)
- [ui_step3_nav_rail_plan.md](ui_step3_nav_rail_plan.md)
- [ui_step4_inspector_plan.md](ui_step4_inspector_plan.md)

---

## 1. Design Choice: Reuse `UiViewPrefs` (`ui_prefs.json`), Not `QSettings`

The repository does not use `QSettings`. All UI layout preferences live in `ui_prefs.json` via:
- **Tier 1 (zero Qt):** [UiViewPrefs.h](../libs/MediaCore/UiViewPrefs.h) / [UiViewPrefs.cpp](../libs/MediaCore/UiViewPrefs.cpp)
- **Tier 2:** [FileManagerController.h](../libs/FileManagerQt/FileManagerController.h) / [FileManagerControllerPrefs.cpp](../libs/FileManagerQt/FileManagerControllerPrefs.cpp)
- **Tier 3:** [MainWindow.h](../apps/gui-qt/MainWindow.h) / [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp)

Reusing `UiViewPrefs` keeps persistence atomic (`IFileSystem::writeAtomic()`), cross-platform (POSIX + Win32), bounded against corrupt JSON, and 100% testable offscreen with `MockFileSystem`.

---

## 2. Goals & Non-Goals

**Goals**
- Persist and restore across restarts:
  - Window dimensions (`width`, `height`, clamped to safe bounds `[800..7680]` x `[600..4320]`).
  - `mainSplitter_` pane sizes (`navWidth`, `centerWidth`, `inspectorWidth`).
  - `Show Inspector` toggle state (`inspectorVisible`, default `false`).
  - `Show Traffic Inspector` toggle state (`trafficVisible`, default `false`).
- Keep existing `ui_prefs.json` files (without a `"window"` object) 100% backward-compatible with safe defaults (`1100x700`, `{170, 670, 260}`, inspector hidden, traffic hidden).
- Save on `MainWindow::closeEvent()` (and/or `saveWindowLayout()` called on toggle changes) so closing cleanly persists the latest layout without spamming disk writes on every resize pixel.
- Reject corrupt, negative, zero-overflow, or out-of-range JSON values cleanly and fall back to defaults.

**Non-Goals**
- Do not introduce `QSettings` or write outside `IFileSystem`.
- Do not alter `TableColumnLayout` or `SavedFilterPreset` schema.
- Do not change existing default layout values (`1100x700`, `{170, 670, 260}`, inspector hidden, traffic hidden).

---

## 3. Architecture & Data Flow

### ASCII Diagram

```
+-----------------------------------------------------------------------------+
|  [Startup]                                                                  |
|    MainWindow::setupUi() -> restoreWindowLayout()                           |
|      <- FileManagerController::windowLayout()                               |
|        <- UiViewPrefs::window (from ui_prefs.json, defaults if absent)      |
|      -> clamp & apply resize(), inspector/traffic toggles, splitter sizes   |
|                                                                             |
|  [Shutdown / Explicit Save]                                                 |
|    MainWindow::closeEvent() -> captureWindowLayout()                        |
|      -> FileManagerController::saveWindowLayout(WindowLayout)               |
|        -> UiViewPrefs::save(fs_, "ui_prefs.json", uiPrefs_)  [writeAtomic]  |
+-----------------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart LR
    DISK["ui_prefs.json<br/>(IFileSystem atomic)"] <-->|"load / save"| PREFS["UiViewPrefs::window<br/>(Tier 1 WindowLayout)"]
    PREFS <-->|"windowLayout() / saveWindowLayout()"| CTRL["FileManagerController<br/>(Tier 2)"]
    CTRL <-->|"restoreWindowLayout() / captureWindowLayout()"| MW["MainWindow<br/>(Tier 3 closeEvent &amp; setupUi)"]
```

---

## 4. Schema Extension (`ui_prefs.json`)

Additive optional `"window"` object inside existing `ui_prefs.json` (version stays `1U`; missing `"window"` keeps defaults):

```json
{
  "version": 1,
  "tables": [],
  "filterPresets": [],
  "window": {
    "width": 1280,
    "height": 800,
    "navWidth": 180,
    "centerWidth": 820,
    "inspectorWidth": 280,
    "inspectorVisible": true,
    "trafficVisible": false
  }
}
```

### Bounds Validation (`WindowLayout::normalize()`)

| Field | Default | Valid Range | On Invalid / Missing |
| :--- | :---: | :---: | :--- |
| `width` | `1100` | `[800, 7680]` | Clamp or fallback to `1100` |
| `height` | `700` | `[600, 4320]` | Clamp or fallback to `700` |
| `navWidth` | `170` | `[160, 200]` | Clamp to `[160, 200]` |
| `centerWidth` | `670` | `[320, 7680]` | Clamp to `[320, 7680]` |
| `inspectorWidth` | `260` | `[260, 2000]` | Clamp to `[260, 2000]` |
| `inspectorVisible` | `false` | `bool` | Default `false` |
| `trafficVisible` | `false` | `bool` | Default `false` |

Invariant: if `trafficVisible` is `true`, `inspectorVisible` is forced `true` (so restoring never leaves the Traffic tab visible inside a hidden inspector).

---

## 5. File-by-File Code Changes

### 5.1 [UiViewPrefs.h](../libs/MediaCore/UiViewPrefs.h) & [UiViewPrefs.cpp](../libs/MediaCore/UiViewPrefs.cpp)
- Add `struct WindowLayout final` with:
  - `std::uint16_t width{1100U};`
  - `std::uint16_t height{700U};`
  - `std::uint16_t navWidth{170U};`
  - `std::uint16_t centerWidth{670U};`
  - `std::uint16_t inspectorWidth{260U};`
  - `bool inspectorVisible{false};`
  - `bool trafficVisible{false};`
  - `void normalize() noexcept;`
- Add `WindowLayout window{};` member to `UiViewPrefs`.
- Serialize `"window"` in `UiViewPrefs::toJson()` and parse optionally in `UiViewPrefs::fromJson()` (calling `normalize()` on load, ignoring unknown/wrong-typed fields safely and keeping existing bounds checks).

### 5.2 [FileManagerController.h](../libs/FileManagerQt/FileManagerController.h) & [FileManagerControllerPrefs.cpp](../libs/FileManagerQt/FileManagerControllerPrefs.cpp)
- Add:
  - `[[nodiscard]] const tfm::media::WindowLayout& windowLayout() const noexcept;`
  - `void saveWindowLayout(tfm::media::WindowLayout layout);` (calls `layout.normalize()`, updates `uiPrefs_.window`, calls existing `persistUiPrefs()`).

### 5.3 [MainWindow.h](../apps/gui-qt/MainWindow.h) & [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp)
- Override `void closeEvent(QCloseEvent* event) override;` (add `#include <QCloseEvent>`).
- Add private helpers (`< 30` chars):
  - `void restoreWindowLayout();`
  - `void captureWindowLayout();`
- Call `restoreWindowLayout();` near the end of `MainWindow::setupUi()` (after `setupToolbar()` and `applyAllTableLayouts()`).
- In `restoreWindowLayout()`:
  - Read `WindowLayout layout{controller_.windowLayout()}; layout.normalize();`.
  - `resize(static_cast<int>(layout.width), static_cast<int>(layout.height));`
  - Apply `trafficToggleAct_->setChecked(layout.trafficVisible)` and `setInspectorVisible(layout.inspectorVisible || layout.trafficVisible)` (using `QSignalBlocker` where needed to avoid redundant tab flips).
  - Apply `mainSplitter_->setSizes({navWidth, centerWidth, inspectorWidth})` when `layout.inspectorVisible` is true, or `{navWidth, centerWidth + inspectorWidth, 0}` when hidden.
- In `captureWindowLayout()`:
  - Capture `width()`, `height()`, `inspectorToggleAct_->isChecked()`, `trafficToggleAct_->isChecked()`, and `mainSplitter_->sizes()` (preserving last positive `inspectorWidth` >= `260` when inspector is hidden so reopening restores the preferred width).
  - Call `controller_.saveWindowLayout(layout);`.
- Call `captureWindowLayout();` inside `MainWindow::closeEvent(QCloseEvent* event)` before forwarding to `QMainWindow::closeEvent(event)`.

### 5.4 Tests
- **`tests/MediaCoreTests/` (UiViewPrefs tests):**
  - Round-trip `WindowLayout` through `toJson()` / `fromJson()` and `save()` / `load()`.
  - Backward compatibility: legacy JSON without `"window"` loads cleanly with defaults.
  - Bounds/fault injection: out-of-range dimensions (`0`, `99999`), negative values, wrong JSON types, and `trafficVisible = true` with `inspectorVisible = false` normalize safely.
- **`tests/FileManagerQtTests/TestMainWindow.cpp`:**
  - `WindowLayoutPersistsAcrossRestartAndFallsBackOnCorruptJson`:
    - Configure `ctrl1` with `MockFileSystem` and data dir `"/cfg"`.
    - Construct `win1`, resize to `1280x800`, enable `toggleTrafficAct`, adjust splitter sizes, close `win1` (`win1.close()`).
    - Construct `ctrl2` and `win2` backed by the same `MockFileSystem` and `"/cfg"` -> assert `1280x800`, `inspectorTabs` visible, `Traffic` tab visible.
    - Overwrite `"/cfg/ui_prefs.json"` with corrupt JSON -> construct `ctrl3` and `win3` -> assert safe defaults (`1100x700`, inspector hidden, traffic hidden).

---

## 6. Verification Steps

1. **Build:** `cmake --build build -j$(nproc)` -> verify: zero warnings under `-Wall -Wextra -pedantic -Werror`.
2. **Full test suite:** `ctest --test-dir build --output-on-failure` -> verify: 100% pass across all targets (MediaCore + FileManagerQt + CLI/TUI).
3. **Static checks:**
   - `python3 scripts/verify_function_lengths.py libs apps tests`
   - `python3 scripts/verify_type_conversions.py libs apps tests`
   - `python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files libs/MediaCore/UiViewPrefs.h libs/MediaCore/UiViewPrefs.cpp libs/FileManagerQt/FileManagerController.h libs/FileManagerQt/FileManagerControllerPrefs.cpp apps/gui-qt/MainWindow.h apps/gui-qt/MainWindow.cpp tests/FileManagerQtTests/TestMainWindow.cpp --strict`
   - `python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict --files docs/ui_followup_window_persistence_plan.md docs/ui_followup_optimizations_plan.md`
