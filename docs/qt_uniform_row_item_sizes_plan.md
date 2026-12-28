# Qt Uniform Row Heights & Item Sizes Implementation Plan

Audit and plan for applying `QTreeView::setUniformRowHeights(true)` and `QListView::setUniformItemSizes(true)` across `apps/gui-qt/` so scrolling and layout geometry stay `O(1)` per row/item on large libraries.

---

## 1. Current Baseline Audit

### `QTreeView::setUniformRowHeights(true)` — **Complete**

| Widget | File | Status |
| :--- | :--- | :--- |
| `movieSetTreeView_` | [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) | Already enabled (`setUniformRowHeights(true)`) |
| `tvShowTreeView_` | [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) | Already enabled (`setUniformRowHeights(true)`) |
| `duplicateView_` | [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) | Already enabled (`setUniformRowHeights(true)`) |

Already verified by `SmoothScrollEnabledOnMainWindowViewsAndNullSafe` in [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp).

### `QListView::setUniformItemSizes(true)` (includes `QListWidget`) — **3 Remaining Gaps**

| Widget | Type | File | Status |
| :--- | :--- | :--- | :--- |
| `artworkGrid_` | `QListView` (`IconMode`) | [ArtworkChooserDialog.cpp](../apps/gui-qt/ArtworkChooserDialog.cpp) | Already enabled (`setUniformItemSizes(true)`) |
| `navRail_` | `QListWidget` | [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) | **Unset** — single-line icon + label items |
| `candidateList_` | `QListView` | [ScrapeMatchDialog.cpp](../apps/gui-qt/ScrapeMatchDialog.cpp) | **Unset** — single-line candidate titles |
| `actionList_` | `QListWidget` | [PostProcessDialog.cpp](../apps/gui-qt/PostProcessDialog.cpp) | **Unset** — single-line script names |

---

## 2. Architecture & Helper Design

### ASCII Diagram

```text
+-----------------------------------------------------------------------+
|                UNIFORM ROW / ITEM SIZING ARCHITECTURE                 |
|                                                                       |
|  [ThemePalette.{h,cpp}]                                               |
|    • enableSmoothScroll(QAbstractItemView* view)  [existing]          |
|    • Optional: keep explicit setUniformItemSizes(true) per view       |
|      (avoids enabling it blindly on future multi-line lists)          |
|                     │                                                 |
|         ┌───────────┼───────────────────┐                             |
|         ▼           ▼                   ▼                             |
|  [MainWindow.cpp] [ScrapeMatchDialog] [PostProcessDialog]             |
|   navRail_         candidateList_      actionList_                    |
|   + 3 QTreeViews   (QListView)         (QListWidget)                  |
|   (already done)                                                      |
+-----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart LR
    T["Uniform Sizing Audit (apps/gui-qt)"] --> TR["QTreeView: 3/3 Already Enabled"]
    T --> LV["QListView / QListWidget: 1/4 Enabled"]
    LV --> A1["ArtworkChooserDialog::artworkGrid_ (Done)"]
    LV --> A2["MainWindow::navRail_ (Add)"]
    LV --> A3["ScrapeMatchDialog::candidateList_ (Add)"]
    LV --> A4["PostProcessDialog::actionList_ (Add)"]
```

---

## 3. Design Decisions & Safety Invariants

1. **Apply explicitly per view (not globally inside `enableSmoothScroll()`):** future `QListView`/`QListWidget` instances may intentionally host variable-height wrapped items. Explicit opt-in avoids silently clipping text.
2. **Confirm uniform single-line items before enabling:**
   - `navRail_` holds fixed icon + single-line label entries styled by `QListWidget::item` padding in [ThemeDark.qss](../apps/gui-qt/resources/ThemeDark.qss).
   - `candidateList_` displays single-line `ScrapeCandidateModel` titles without word wrap.
   - `actionList_` displays single-line post-process action names.
3. **Zero behavioral change on `QTreeView`:** all three trees already enable `setUniformRowHeights(true)`. Keep them untouched.
4. **No `QTableView` changes needed:** `QTableView` already uses fixed row height via `verticalHeader()->setDefaultSectionSize(kTableRowHeight)` (see [qt_typography_spacing_plan.md](qt_typography_spacing_plan.md)).
5. **Minimal surgical diff:** 3 single-line calls + unit test assertions.

---

## 4. Planned File Changes

1. **`apps/gui-qt/MainWindow.cpp`**
   - Add `navRail_->setUniformItemSizes(true);` right after `enableSmoothScroll(navRail_);`.
2. **`apps/gui-qt/ScrapeMatchDialog.cpp`**
   - Add `candidateList_->setUniformItemSizes(true);` right after `enableSmoothScroll(candidateList_);`.
3. **`apps/gui-qt/PostProcessDialog.cpp`**
   - Add `actionList_->setUniformItemSizes(true);` right after `enableSmoothScroll(actionList_);`.
4. **`tests/FileManagerQtTests/TestMainWindow.cpp`**
   - Extend `SmoothScrollEnabledOnMainWindowViewsAndNullSafe` (or add `UniformItemSizesEnabledOnListAndTreeViews`):
     - Assert `list->uniformItemSizes()` is `true` for all `MainWindow` `QListWidget`s (`navRail_`).
     - Construct `ScrapeMatchDialog` and `PostProcessDialog` and assert all child `QListView`s / `QListWidget`s return `uniformItemSizes() == true`.
     - Re-confirm `ArtworkChooserDialog` `QListView` (`artworkGrid_`) returns `uniformItemSizes() == true`.
     - Re-confirm all 3 `MainWindow` `QTreeView`s return `uniformRowHeights() == true`.

---

## 5. Rollout Phases (Verifiable Steps)

1. **Step 1 — Enable `setUniformItemSizes(true)`** on `navRail_`, `candidateList_`, and `actionList_`.
   - *verify:* `GuiQtCore` builds cleanly with 0 warnings.
2. **Step 2 — Add unit test assertions** in [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp).
   - *verify:* static checks and `TestFileManagerQt` pass with zero regressions.

---

## 6. Verification Commands

```bash
# Static compliance checks
python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py \
  --files apps/gui-qt/MainWindow.cpp apps/gui-qt/ScrapeMatchDialog.cpp apps/gui-qt/PostProcessDialog.cpp tests/FileManagerQtTests/TestMainWindow.cpp \
  --strict
python3 scripts/verify_function_lengths.py apps/gui-qt tests/FileManagerQtTests
python3 scripts/verify_type_conversions.py apps/gui-qt tests/FileManagerQtTests
python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict

# Build & targeted Qt tests
cmake --build build --target TestFileManagerQt -j 4
env LD_LIBRARY_PATH=/home/theon/Qt/6.4.2/gcc_64/lib QT_QPA_PLATFORM=offscreen \
  ./build/tests/FileManagerQtTests/TestFileManagerQt \
  --gtest_filter="*SmoothScroll*:*UniformItemSizes*" --gtest_brief=1
```
