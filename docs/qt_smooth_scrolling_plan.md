# Qt Smooth Scrolling (`ScrollPerPixel`) Implementation Plan

Plan to enable pixel-smooth scrolling across all `QTableView`, `QTreeView`, `QListView`, and `QListWidget` views in `apps/gui-qt/` (plus `setUniformRowHeights(true)` / `setUniformItemSizes(true)` where rows/items are uniform) using one minimal shared helper.

---

## 1. Architecture

### ASCII Diagram

```text
+-----------------------------------------------------------------------+
|                    SMOOTH SCROLLING HELPER                            |
|                                                                       |
|  apps/gui-qt/ThemePalette.{h,cpp}                                     |
|    └── enableSmoothScroll(QAbstractItemView* view)                    |
|          • setVerticalScrollMode(ScrollPerPixel)                      |
|          • setHorizontalScrollMode(ScrollPerPixel)                    |
|                     │                                                 |
|                     ▼                                                 |
|  Applied across 8 apps/gui-qt/*.cpp files (14 item views):            |
|    • MainWindow.cpp (makeTable, 3 QTreeViews, navRail, mediaFiles)    |
|    • ArtworkChooserDialog.cpp (artworkGrid, trailerTable)             |
|    • DataSourcesDialog.cpp, PostProcessDialog.cpp,                    |
|      ScrapeMatchDialog.cpp, SubtitleSearchDialog.cpp,                 |
|      SyncComparisonWidget.cpp (2 tables), TaskPopupDialog.cpp         |
+-----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart LR
    H["enableSmoothScroll(QAbstractItemView*)"] --> V1["MainWindow.cpp (makeTable + trees + navRail + mediaFiles)"]
    H --> V2["ArtworkChooserDialog.cpp (grid + trailers)"]
    H --> V3["SyncComparisonWidget.cpp (plan + conflicts)"]
    H --> V4["Dialogs: DataSources, PostProcess, ScrapeMatch, Subtitle, TaskPopup"]
```

---

## 2. Helper Design

Add one minimal function in [ThemePalette.h](../apps/gui-qt/ThemePalette.h) / [ThemePalette.cpp](../apps/gui-qt/ThemePalette.cpp):

```cpp
/// @brief Enable pixel-based vertical and horizontal scrolling on an item view.
/// @param[in,out] view Target item view (no-op if nullptr).
void enableSmoothScroll(QAbstractItemView* view);
```

Implementation:
```cpp
void enableSmoothScroll(QAbstractItemView* view) {
    if (view == nullptr) {
        return;
    }
    view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
}
```

---

## 3. Exact View-by-View Checklist

| File | Line(s) | View | Calls to Add |
| :--- | ---: | :--- | :--- |
| [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) | 142 | `navRail_` (`QListWidget`) | `enableSmoothScroll(navRail_)` |
| [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) | 192 | `makeTable(...)` (`QTableView` factory for movies/TV/music/files) | `enableSmoothScroll(view)` |
| [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) | 237 | `movieSetTreeView_` (`QTreeView`) | `enableSmoothScroll(movieSetTreeView_)` + `setUniformRowHeights(true)` |
| [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) | 375 | `tvShowTreeView_` (`QTreeView`) | `enableSmoothScroll(tvShowTreeView_)` + `setUniformRowHeights(true)` |
| [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) | 517 | `dupView` (`QTreeView`) | `enableSmoothScroll(dupView)` + `setUniformRowHeights(true)` |
| [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) | 543 | `mediaFilesView_` (`QTableView`) | `enableSmoothScroll(mediaFilesView_)` |
| [ArtworkChooserDialog.cpp](../apps/gui-qt/ArtworkChooserDialog.cpp) | 66, 83 | `artworkGrid_` (`QListView`), trailer `QTableView` | `enableSmoothScroll(...)` (+ `setUniformItemSizes(true)` on grid) |
| [DataSourcesDialog.cpp](../apps/gui-qt/DataSourcesDialog.cpp) | 23 | sources `QTableView` | `enableSmoothScroll(...)` |
| [PostProcessDialog.cpp](../apps/gui-qt/PostProcessDialog.cpp) | 30 | `actionList_` (`QListWidget`) | `enableSmoothScroll(actionList_)` |
| [ScrapeMatchDialog.cpp](../apps/gui-qt/ScrapeMatchDialog.cpp) | 105 | candidates `QListView` | `enableSmoothScroll(...)` |
| [SubtitleSearchDialog.cpp](../apps/gui-qt/SubtitleSearchDialog.cpp) | 82 | results `QTableView` | `enableSmoothScroll(...)` |
| [SyncComparisonWidget.cpp](../apps/gui-qt/SyncComparisonWidget.cpp) | 95, 103 | plan & conflicts `QTableView`s | `enableSmoothScroll(...)` |
| [TaskPopupDialog.cpp](../apps/gui-qt/TaskPopupDialog.cpp) | 27 | task `QTableView` | `enableSmoothScroll(...)` |

> **Scope note:** No model, signal, column, or behavior changes — purely scroll-mode and uniform-height flags on existing views.

---

## 4. Verification Plan

1. Add `enableSmoothScroll(QAbstractItemView*)` and apply to all 8 files above -> verify: `cmake --build build --config RelWithDebInfo --target TestFileManagerQt`.
2. Add `SmoothScrollEnabledOnMainWindowViewsAndNullSafe` to [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp):
   - Verifies `enableSmoothScroll(nullptr)` is a safe no-op.
   - Verifies every `QTableView`, `QTreeView`, and `QListWidget` inside `MainWindow` uses `ScrollPerPixel` for both axes.
   - Verifies every `QTreeView` inside `MainWindow` has `uniformRowHeights() == true`.
3. Run static checks -> verify:
   - `python .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files <touched files> --strict`
   - `python scripts/verify_function_lengths.py apps/gui-qt tests/FileManagerQtTests`
   - `python .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict`
4. Run `TestFileManagerQt` (`ctest -R TestFileManagerQt` + `--gtest_brief=1`, expect **39/39 passed**, 0 warnings).
