# Qt Widgets vs QML & Performance Optimization Guide

Trade-off analysis for rewriting `apps/gui-qt` in QML and concrete visual, CPU, and memory optimizations for the existing Qt Widgets frontend built on `libs/FileManagerQt`.

---

## 1. Decision Summary

Keep **Qt Widgets** for `apps/gui-qt` and optimize it incrementally. Consider QML only selectively (e.g., an embedded `QQuickWidget` poster gallery or a separate 10-foot HTPC frontend reusing `libs/FileManagerQt`).

### ASCII Diagram

```text
+-----------------------------------------------------------------------+
|                     UI LAYER ARCHITECTURE CHOICE                      |
|                                                                       |
|  [apps/gui-qt (Qt Widgets)]     [Optional: apps/gui-htpc (QML)]       |
|   • Dense tables/trees/dialogs   • 10-foot/touch poster gallery       |
|   • Fast offscreen CTest         • Animations & shader transitions    |
|               │                                  │                    |
|               └────────────────┬─────────────────┘                    |
|                                ▼                                      |
|              [libs/FileManagerQt (Tier 2 Qt6 Adapter)]                |
|               • QAbstractItemModel / QSortFilterProxyModel            |
|               • FileManagerController signals/slots                   |
+-----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    T2["libs/FileManagerQt (Tier 2: Models & Controller)"]
    W["apps/gui-qt (Qt Widgets - Keep & Optimize)"]
    Q["Optional: QQuickWidget / apps/gui-htpc (QML)"]
    T2 --> W
    T2 -.-> Q
```

---

## 2. QML Rewrite Trade-Offs

### Advantages
- **Smoother visuals & modern UX:** hardware-accelerated animations, transitions, poster/artwork grids, rounded cards, and custom dark/light theming are easier in QML than Qt Widgets / QSS.
- **Responsive layouts & HiDPI scaling:** anchor/Layout bindings scale cleanly across monitors and fractional DPI.
- **Faster UI iteration:** declarative layouts reduce C++ `QVBoxLayout`/`QGridLayout` boilerplate.
- **Touch / cross-form-factor fit:** better suited for tablets, HTPC/10-foot UIs, or mobile targets.
- **Reuses Tier 2 models:** `TvShowTreeModel`, `MovieSetTreeModel`, `MusicTableModel`, `MediaFilterProxyModel`, and `FileManagerController` expose directly to QML with minor `Q_INVOKABLE`/`Q_PROPERTY` additions.

### Disadvantages
- **Weaker dense desktop widgets:** `QTableView` (sorting, column resizing/reordering, keyboard navigation, multi-selection, inline editors, context menus), `QTreeView`, `QDockWidget`, and `QSplitter` are more mature in Qt Widgets than Qt Quick equivalents.
- **Custom painted views:** [StorageMapWidget.cpp](../apps/gui-qt/StorageMapWidget.cpp) and [VisualInspectorWidget.cpp](../apps/gui-qt/VisualInspectorWidget.cpp) would require rewrites (`Canvas`, `QQuickPaintedItem`, or Scene Graph nodes).
- **Large rewrite cost:** rewriting [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) and ~15+ dialogs carries high regression risk for low core-functionality gain.
- **Runtime & tooling overhead:** adds a QML/JS engine (higher memory, slower cold start, dynamic binding errors caught at runtime unless `qmllint`/`qmlcachegen` are enforced).
- **Testing friction:** headless offscreen [TestFileManagerQt](../tests/FileManagerQtTests/TestFileManagerQt.cpp) (37 fast C++ tests) is simpler than testing QML focus, popups, and async bindings with `QtQuickTest`.
- **Native desktop feel:** file dialogs, menus, tooltips, accessibility, and OS theme integration are stronger in Widgets.

---

## 3. Visual Polish Improvements (Qt Widgets)

1. **Base style + `QPalette` + lean QSS:** use `Fusion` style with a cohesive `QPalette` (dark/light tokens) and keep QSS minimal (spacing, borders, radius, tab/header polish). Heavy global QSS slows widget creation and overrides native metrics. See [qt_theme_fusion_palette_plan.md](qt_theme_fusion_palette_plan.md).
2. **Smooth scrolling:** set `setVerticalScrollMode(QAbstractItemView::ScrollPerPixel)` and `setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel)` on tables and trees (currently unset in `apps/gui-qt`). See [qt_smooth_scrolling_plan.md](qt_smooth_scrolling_plan.md).
3. **Typography & spacing:** set consistent row heights (`verticalHeader()->setDefaultSectionSize(...)`), add subtle `QHeaderView` padding, use tabular digits for size/duration/bitrate columns, and keep generous inspector padding. See [qt_typography_spacing_plan.md](qt_typography_spacing_plan.md).
4. **Refined delegates:** extend [BadgeDelegate.cpp](../apps/gui-qt/BadgeDelegate.cpp) to paint crisp thumbnails, rounded poster cards, status dots, and subtle row hover highlights directly with `QPainter` (no nested child `QWidget`s per row). See [qt_refined_delegates_plan.md](qt_refined_delegates_plan.md).
5. **HiDPI-aware SVG icons:** ensure [IconFactory.cpp](../apps/gui-qt/IconFactory.cpp) keys cached pixmaps by `(name, size, devicePixelRatio, color)` for sharp rendering on fractional DPI (125% / 150%). See [qt_hidpi_svg_icons_plan.md](qt_hidpi_svg_icons_plan.md).
6. **Subtle micro-feedback:** use `QPropertyAnimation` sparingly on occasional transitions (recovery banner, toast, tab switch). See [qt_micro_feedback_plan.md](qt_micro_feedback_plan.md).

---

## 4. CPU & Memory Efficiency Improvements

| # | Optimization | Target | Current Gap / Impact |
| :- | :--- | :--- | :--- |
| 1 | `setUniformRowHeights(true)` | All `QTreeView`s (`TvShowTreeModel`, `MovieSetTreeModel`, duplicates tree) | Enabled on all 3 trees; turns layout/scroll math from `O(N)` to `O(1)`. See [qt_uniform_row_item_sizes_plan.md](qt_uniform_row_item_sizes_plan.md) |
| 2 | `setUniformItemSizes(true)` | All `QListView`/`QListWidget` views (`artworkGrid_`, `navRail_`, `candidateList_`, `actionList_`) | Enabled on all 4 list views; avoids per-item size queries during scrolling. See [qt_uniform_row_item_sizes_plan.md](qt_uniform_row_item_sizes_plan.md) |
| 3 | Avoid `setIndexWidget()` / `setCellWidget()` | All tables and trees (including dialogs) | Eliminated repo-wide via `EditorDelegates` (`SpinBoxDelegate`, `ComboBoxDelegate`). See [qt_no_cell_widget_plan.md](qt_no_cell_widget_plan.md) |
| 4 | Avoid `QHeaderView::ResizeToContents` on large models | Movie/TV/music tables (5,000+ rows) | Zero `ResizeToContents` calls; `Interactive` + bounded `sampleResizeColumns()` (cap 50 rows). See [qt_header_resize_mode_plan.md](qt_header_resize_mode_plan.md) |
| 5 | Backing `QPixmap` cache | [StorageMapWidget.cpp](../apps/gui-qt/StorageMapWidget.cpp) | Unified DPR-aware `QPixmap` backing cache across Cushion, Flat, Sunburst + labels; blits on hover. See [qt_storagemap_backing_cache_plan.md](qt_storagemap_backing_cache_plan.md) |
| 6 | Bounded `ArtworkCache` & off-thread decoding | [ArtworkCache.cpp](../libs/FileManagerQt/ArtworkCache.cpp) | Bounded LRU (`128` entries) + `QImageReader::setScaledSize()` worker decode + in-flight dedup. See [qt_artwork_cache_async_decode_plan.md](qt_artwork_cache_async_decode_plan.md) |
| 7 | Coalesce updates & debounce filter | Bulk scan/scrape, [FacetFilterBar.cpp](../apps/gui-qt/FacetFilterBar.cpp), [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) | Done — `150 ms` debounce timer in `MainWindow` + coalescing timer in `FacetFilterBar` (sync programmatic APIs preserved). See [qt_debounce_coalesce_updates_plan.md](qt_debounce_coalesce_updates_plan.md) |
| 8 | Precompute delegate styles | [BadgeDelegate.cpp](../apps/gui-qt/BadgeDelegate.cpp) | Done — `StyleCache` reuses `QColor`/`QFont`/`QFontMetrics` invalidated only on font change. See [qt_refined_delegates_plan.md](qt_refined_delegates_plan.md) |

---

## 5. Recommended First Steps

1. Enable `setUniformRowHeights(true)` and `ScrollPerPixel` on tree/table views in [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp).
2. Add a backing `QPixmap` cache to `StorageMapWidget::paintEvent()` (invalidate only on resize or data change).
3. Verify `FacetFilterBar` debounces typing and large tables avoid `ResizeToContents`.
4. Audit `BadgeDelegate::paint()` and `IconFactory` cache keys for hot-path allocations and fractional DPI sharpness.
