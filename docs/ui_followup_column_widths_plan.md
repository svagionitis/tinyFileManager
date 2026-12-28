# Detailed Plan: Unlock `mediaFilesView_` Path & Favor `Title` Column Widths

Detailed implementation plan for items **#5 (Unlock `mediaFilesView_` `kColPath`)** and **#6 (Favor `Title` Over Last Column on `Movies`, `TV Shows`, `Music`)** of [ui_followup_optimizations_plan.md](ui_followup_optimizations_plan.md).

Related docs:
- [ui_followup_optimizations_plan.md](ui_followup_optimizations_plan.md)
- [ui_step4_inspector_plan.md](ui_step4_inspector_plan.md)
- [ui_step5_table_empty_state_plan.md](ui_step5_table_empty_state_plan.md)

---

## 1. Goals & Non-Goals

**Goals**
- Switch `mediaFilesView_` `kColPath` from `QHeaderView::Stretch` to `QHeaderView::Interactive` (default `160 px`) so users can drag its divider to resize it.
- Disable `setStretchLastSection(false)` on `movieView_`, `tvShowView_`, and `musicView_` so the rightmost column (`Badges`/`Status`) does not absorb all extra width.
- Set every column on all 4 views to `QHeaderView::Interactive` with generous default widths favoring **`Title`** (and preserving the repository's zero-`ResizeToContents` invariant).
- Ensure persisted `TableColumnLayout` values applied later in `applyAllTableLayouts()` continue to override defaults cleanly.

**Non-Goals**
- Do not persist window/splitter/inspector state (item #7).
- Do not modify `FileTableModel`, `MovieTableModel`, `TvShowTableModel`, `MusicTableModel`, or `MediaFilesModel`.
- Do not touch Tier 1 Core or Tier 2 `FileManagerQt`.

---

## 2. Default Column Width Tables

### ASCII Diagram

```
+-----------------------------------------------------------------------------+
| mediaFilesView_ (inspector, stretchLastSection = false, all Interactive)    |
|   Kind (56) | Path (160) | Size (68) | [Modified hidden] | Badges (72)      |
+-----------------------------------------------------------------------------+
| movieView_ (stretchLastSection = false, all Interactive)                    |
|   Title (280) | Year (64) | Runtime (80) | Watched (76) | Badges (180)      |
+-----------------------------------------------------------------------------+
| tvShowView_ (stretchLastSection = false, all Interactive)                   |
|   Title (280) | Year (64) | Seasons (76) | Episodes (80) | Status (120)     |
+-----------------------------------------------------------------------------+
| musicView_ (stretchLastSection = false, all Interactive)                    |
|   Artist (160) | Album (160) | Track (56) | Title (240) | Dur (80) | Bdg(160)|
+-----------------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart LR
    MF["mediaFilesView_<br/>Path=Interactive (160)"] --> INV["Zero Stretch Lock<br/>Zero ResizeToContents"]
    MV["movieView_<br/>Title=280 (widest)"] --> INV
    TV["tvShowView_<br/>Title=280 (widest)"] --> INV
    MU["musicView_<br/>Title=240 (widest)"] --> INV
    INV --> PERS["applyAllTableLayouts() overrides<br/>when saved layout exists"]
```

---

## 3. File-by-File Code Changes

### 3.1 [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp)
- Add direct includes (IWYU): `"TvShowTableModel.h"` and `"MusicTableModel.h"` (`"MovieTableModel.h"`, `"MediaFilesModel.h"`, and `"FileTableModel.h"` are already included).
- On `mediaFilesView_`:
  - Change `mfHeader->setSectionResizeMode(tfm::qt::MediaFilesModel::kColPath, QHeaderView::Stretch);` -> `QHeaderView::Interactive`.
  - Add `mediaFilesView_->setColumnWidth(tfm::qt::MediaFilesModel::kColPath, 160);`.
- In `makeTable(...)` helper inside `setupUi()`:
  - Change `view->horizontalHeader()->setStretchLastSection(true);` -> `false`.
- Add a concise local lambda `applyDefaults(view, widths)` setting `QHeaderView::Interactive` and default column widths for each catalog view:
  - `movieView_` (`MovieTableModel`): `{280, 64, 80, 76, 180}` (sum `680 px`, `kColTitle` widest).
  - `tvShowView_` (`TvShowTableModel`): `{280, 64, 76, 80, 120}` (sum `620 px`, `kColTitle` widest).
  - `musicView_` (`MusicTableModel`): `{160, 160, 56, 240, 80, 160}` (sum `856 px`, `kColTitle` widest).
- Note: `applyAllTableLayouts()` runs at the end of `setupUi()` and overrides these defaults whenever a user has previously saved a custom layout.

### 3.2 [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp)
- **Existing test update (deliberate contract shift):**
  - `InspectorTabsDefaultStateAndToggles`: update `mediaFilesView` `kColPath` expectation from `QHeaderView::Stretch` to `QHeaderView::Interactive`, assert default width `160`, and verify `setColumnWidth(kColPath, 220)` resizes it cleanly.
- **New regression & edge-case test:**
  - `CatalogTablesFavorTitleAndAllowManualResize`:
    - Check `movieView_`, `tvShowView_`, and `musicView_` (`win.tableViewForKey(...)`):
      - `horizontalHeader()->stretchLastSection() == false`.
      - Every column resize mode is `QHeaderView::Interactive` (never `Stretch`, never `ResizeToContents`).
      - `kColTitle` is strictly wider than every other column on each view.
      - Calling `setColumnWidth(kColTitle, 320)` updates the width to `320` on all three views.

---

## 4. Verification Steps

1. **Build:** `cmake --build build -j$(nproc)` -> verify: zero warnings under `-Wall -Wextra -pedantic -Werror`.
2. **Full test suite:** `ctest --test-dir build --output-on-failure` -> verify: 100% pass (including `HeaderResizeModesAvoidResizeToContentsAndSampleBound` and updated/new tests).
3. **Static checks:**
   - `python3 scripts/verify_function_lengths.py apps tests`
   - `python3 scripts/verify_type_conversions.py apps tests`
   - `python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files apps/gui-qt/MainWindow.cpp tests/FileManagerQtTests/TestMainWindow.cpp --strict`
   - `python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict --files docs/ui_followup_column_widths_plan.md docs/ui_followup_optimizations_plan.md`
