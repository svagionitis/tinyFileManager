# Qt StorageMapWidget Backing `QPixmap` Cache Plan

Plan to replace per-mode/partial caching in [StorageMapWidget.cpp](../apps/gui-qt/StorageMapWidget.cpp) with a single DPR-aware backing `QPixmap` cache covering Cushion Treemap, Flat Treemap/Icicle, and Sunburst so hover/tooltip repaints become a single blit plus one highlight overlay.

---

## 1. Current Baseline & Gaps

- **Only Cushion rectangular mode caches:** `cushionCache_` (`QImage`) is rendered only when `algo_ != Sunburst && cushionMode_ == Enabled`.
- **Sunburst re-renders every frame:** every hover `mouseMoveEvent()` recomputes all `QPainterPath` arcs, fills, strokes, and root size text.
- **Flat treemap/icicle re-renders every frame:** every hover repaint re-fills/strokes every cell and redraws every cell label.
- **Image-to-pixmap overhead:** `painter.drawImage(area.topLeft(), cushionCache_)` converts `QImage` on each repaint instead of blitting a native DPR-aware `QPixmap`.

---

## 2. Architecture & Design

### ASCII Diagram

```text
+-----------------------------------------------------------------------+
|               STORAGEMAPWIDGET BACKING PIXMAP CACHE                   |
|                                                                       |
|  Invalidation Triggers:                                               |
|    • rebuildLayout() (data change, zoom, algo, depth, resize)         |
|    • setCushionMode()                                                 |
|    • canvas size or devicePixelRatioF() changed                       |
|                     │                                                 |
|                     ▼                                                 |
|  [renderBackingCache(area, dpr)]                                      |
|    • Sunburst : draw all arcs + borders + center total onto QPixmap   |
|    • Cushion  : shade QImage -> convert once to backingCache_ QPixmap |
|    • Flat     : draw all rects + borders + labels onto QPixmap        |
|    • Rectangular modes: draw labels onto QPixmap once                 |
|                     │                                                 |
|                     ▼                                                 |
|  [paintEvent()]  (hot path on hover / tooltip / expose)               |
|    1. painter.drawPixmap(area.topLeft(), backingCache_)  [1 blit]     |
|    2. Draw ONLY hoveredNode_ highlight overlay (rect or arc)          |
+-----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart LR
    EV["paintEvent()"] --> CHK{"cacheDirty_ or size/DPR mismatch?"}
    CHK -->|Yes| RB["renderBackingCache() -> QPixmap (all modes + labels)"]
    RB --> BLIT["painter.drawPixmap(area.topLeft(), backingCache_)"]
    CHK -->|No| BLIT
    BLIT --> HOV["Draw hoveredNode_ highlight overlay only"]
```

---

## 3. Design Decisions & Safety Invariants

1. **Single backing cache for all layouts:** keep `cushionCache_` only as the temporary scanline buffer inside Cushion rendering; store the final drawable surface in `QPixmap backingCache_`.
2. **DPR-aware rendering:** allocate `backingCache_` at `lround(area.width() * dpr)` × `lround(area.height() * dpr)` with `backingCache_.setDevicePixelRatio(dpr)` and track `cacheDpr_` so moving the window across monitors invalidates cleanly.
3. **Zero hover rebuilds:** `mouseMoveEvent()` updates `hoveredNode_` and calls `update()` **without** setting `cacheDirty_ = true`. Labels, arcs, and borders are already baked into `backingCache_`.
4. **Empty tree & zero-size guards:** when `tree.empty()` or `area.width() <= 0 || area.height() <= 0`, clear `backingCache_` and draw the empty-state prompt directly.
5. **Lightweight observability for tests:** expose `[[nodiscard]] std::uint64_t cacheRenderCount() const noexcept` and `[[nodiscard]] QSize backingCacheSize() const noexcept` so tests prove hover repaints do not increment `cacheRenderCount()`.
6. **Strict compliance:** `#pragma once`, explicit `<cstdint>`, `std::`, `static_cast`, `{}` initialization, and function names `< 30` chars.

---

## 4. Planned File Changes

1. **`apps/gui-qt/StorageMapWidget.h` & `apps/gui-qt/StorageMapWidget.cpp`**
   - Add `QPixmap backingCache_{};`, `qreal cacheDpr_{1.0};`, `std::uint64_t cacheRenderCount_{0U};`.
   - Add `void renderBackingCache(const QRect& area, qreal dpr);` and `void paintHoverOverlay(QPainter& painter, const QRect& area);`.
   - Add `[[nodiscard]] std::uint64_t cacheRenderCount() const noexcept;` and `[[nodiscard]] QSize backingCacheSize() const noexcept;`.
   - In `paintEvent()`: blit `backingCache_` (re-rendering only when dirty, size mismatch, or DPR mismatch) then call `paintHoverOverlay()`.
2. **`tests/FileManagerQtTests/TestMainWindow.cpp`** (or existing `StorageMapWidget` test)
   - Add `StorageMapWidgetCachesBackingPixmapAcrossHoverRepaints`:
     - Populates a small `DiskUsageTree` via `controller_`.
     - Tests all three modes (`Squarified` Cushion, `Squarified` Flat, `Sunburst`):
       - First paint increments `cacheRenderCount()` to `N`.
       - Multiple simulated hover repaints (`QWidget::grab()` / `mouseMoveEvent`) keep `cacheRenderCount() == N`.
       - Changing `setCushionMode()`, `setAlgorithm()`, `setMaxDepth()`, or resizing increments `cacheRenderCount()`.
     - Tests empty tree and zero/tiny resize safely without crashing.

---

## 5. Rollout Phases (Verifiable Steps)

1. **Step 1 — Add `backingCache_` + `paintHoverOverlay()`** in [StorageMapWidget.h](../apps/gui-qt/StorageMapWidget.h) and [StorageMapWidget.cpp](../apps/gui-qt/StorageMapWidget.cpp).
   - *verify:* `GuiQtCore` builds cleanly with 0 warnings.
2. **Step 2 — Add edge-case caching tests** in [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp).
   - *verify:* existing `StorageMapWidgetRendersAllLayoutsAndZooms` and new caching test pass with zero regressions.

---

## 6. Verification Commands

```bash
# Static compliance checks
python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py \
  --files apps/gui-qt/StorageMapWidget.h apps/gui-qt/StorageMapWidget.cpp tests/FileManagerQtTests/TestMainWindow.cpp \
  --strict
python3 scripts/verify_function_lengths.py apps/gui-qt tests/FileManagerQtTests
python3 scripts/verify_type_conversions.py apps/gui-qt tests/FileManagerQtTests
python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict

# Build & targeted Qt tests
cmake --build build --target TestFileManagerQt -j 4
env LD_LIBRARY_PATH=/home/theon/Qt/6.4.2/gcc_64/lib QT_QPA_PLATFORM=offscreen \
  ./build/tests/FileManagerQtTests/TestFileManagerQt \
  --gtest_filter="*StorageMapWidget*" --gtest_brief=1
```
