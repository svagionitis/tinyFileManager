# Step 3 Detailed Plan: Fix Left Navigation Rail Width & Scrollbars

Detailed implementation plan for **Step 3** of [ui_simplification_plan.md](ui_simplification_plan.md): eliminate truncated navigation rail labels and the horizontal scrollbar by setting explicit rail bounds, splitter stretch factors, and initial pane sizes.

Related docs:
- [ui_simplification_plan.md](ui_simplification_plan.md)
- [ui_step2_facet_filter_plan.md](ui_step2_facet_filter_plan.md)

---

## 1. Goals & Non-Goals

**Goals**
- Show all 7 navigation rail labels (`Files`, `Movies`, `TV Shows`, `Music`, `Sync Conflicts`, `Duplicates`, `Storage Map`) without truncation at default `1100x700` startup width.
- Remove the horizontal scrollbar on `navRail_` permanently (`Qt::ScrollBarAlwaysOff`).
- Configure `mainSplitter_` so resizing the window gives extra horizontal space to the center pane (not the nav rail or inspector) and never collapses any pane to `0 px`.
- Assign deterministic initial widths via `mainSplitter_->setSizes(...)` summing cleanly to the window width (`1100`).

**Non-Goals**
- Do not change inspector tab labels, `Traffic` visibility, or default inspector collapse behavior (Step 4).
- Do not modify `fileView_` column sizing or empty-state prompt (Step 5).
- Do not touch Tier 1 Core or Tier 2 `FileManagerQt`.

---

## 2. Target Geometry & Splitter Policy

### ASCII Diagram (`1100x700` default)

```
+-----------------------------------------------------------------------------+
|                         mainSplitter_ (horizontal)                          |
|  [0] navRail_            [1] centerWrap                 [2] inspectorTabs_  |
|  min: 160  max: 200      min: 320                       min: 260            |
|  init: 170 px            init: 670 px                   init: 260 px        |
|  stretch: 0              stretch: 1                     stretch: 0          |
|  hscroll: AlwaysOff      (absorbs window resize)        (fixed on resize)   |
+-----------------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart LR
    WIN["MainWindow (1100x700)"] --> SPL["mainSplitter_ (childrenCollapsible = false)"]
    SPL --> NAV["navRail_<br/>min 160, max 200, init 170<br/>stretch 0, hscroll Off"]
    SPL --> CTR["centerWrap<br/>min 320, init 670<br/>stretch 1"]
    SPL --> INS["inspectorTabs_<br/>min 260, init 260<br/>stretch 0"]
```

---

## 3. File-by-File Code Changes

### 3.1 [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp)
- On `mainSplitter_`:
  - `mainSplitter_->setObjectName(QStringLiteral("mainSplitter"));`
  - `mainSplitter_->setChildrenCollapsible(false);`
- On `navRail_`:
  - `navRail_->setObjectName(QStringLiteral("navRail"));`
  - `navRail_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);`
  - `navRail_->setTextElideMode(Qt::ElideRight);`
  - `navRail_->setMinimumWidth(160);`
  - `navRail_->setMaximumWidth(200);` (raised from `190` so longer translated labels like German/Greek/French have extra headroom while staying compact).
- After all 3 panes (`navRail_`, `centerWrap`, `inspectorTabs_`) are added to `mainSplitter_`:
  - `mainSplitter_->setStretchFactor(0, 0);`
  - `mainSplitter_->setStretchFactor(1, 1);`
  - `mainSplitter_->setStretchFactor(2, 0);`
  - `mainSplitter_->setSizes({170, 670, 260});`
- Note: keep `resize(1100, 700)` unchanged so smaller laptop screens still fit cleanly; `170 + 670 + 260 = 1100`.
- Note: keep `centerWrap->setMinimumWidth(320)` added in Step 2 so hiding `facetBar_` can never collapse the center pane.

### 3.2 [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp)
- **Existing tests:** No changes needed; `ToolbarAndNavRailIconsAreAllDistinctAndNonNull` and `UniformItemSizesEnabledOnListAndTreeViews` continue to pass unchanged.
- **New regression & edge-case test:** `NavRailBoundsAndSplitterSizingPolicy`
  1. Look up `navRail` and `mainSplitter` by object name; assert non-null.
  2. Assert `navRail->horizontalScrollBarPolicy() == Qt::ScrollBarAlwaysOff`.
  3. Assert `navRail->textElideMode() == Qt::ElideRight`.
  4. Assert `navRail->minimumWidth() == 160` and `navRail->maximumWidth() == 200`.
  5. Assert `mainSplitter->count() == 3` and `!mainSplitter->childrenCollapsible()`.
  6. Assert `mainSplitter->sizes()` respects pane minimums (`sizes[0] >= 160`, `sizes[1] >= 320`, `sizes[2] >= 260`).
  7. Resize window to a narrow edge case (`800x600`) and assert no pane collapses to `0 px` and `navRail->horizontalScrollBarPolicy()` stays `Qt::ScrollBarAlwaysOff`.
  8. Resize window wider (`1600x900`), verify `navRail` stays `<= 200 px` (doesn't steal space from the center table).

---

## 4. Verification Steps

1. **Build:** `cmake --build build -j$(nproc)` -> verify: zero warnings under `-Wall -Wextra -pedantic -Werror`.
2. **Full test suite:** `ctest --test-dir build --output-on-failure` -> verify: 100% pass (including `StorageMapWidgetRendersAllLayoutsAndZooms` and new `NavRailBoundsAndSplitterSizingPolicy`).
3. **Static checks:**
   - `python3 scripts/verify_function_lengths.py apps tests`
   - `python3 scripts/verify_type_conversions.py apps tests`
   - `python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict --files docs/ui_step3_nav_rail_plan.md docs/ui_simplification_plan.md`
4. **Visual check:** Launch `tfm-gui` at `1100x700` and confirm all 7 nav rail labels render untruncated with zero horizontal scrollbar, and dragging the window wider expands the center pane only.
