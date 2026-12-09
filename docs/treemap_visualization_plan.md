# Hierarchical Disk-Usage & Treemap Visualization — Implementation Plan

> Parent roadmap: [implementation_plan.md](implementation_plan.md) | Enhancements: [future_features.md](future_features.md)

## 1. Objective & Visualization Survey

Provide interactive, zero-dependency hierarchical disk-usage visualizations across `libs/FileCore`, `libs/FileManagerQt`, `apps/gui-qt`, `apps/tui`, and `apps/cli` so users can immediately spot large folders, media libraries, and wasted storage at a glance.

### 1.1 Treemap Family (HCIL Shneiderman Lineage)

| Algorithm | Origin | Strengths | Trade-Offs | Role in `tinyFileManager` |
| :--- | :--- | :--- | :--- | :--- |
| **Squarified Treemap** | Bruls, Huizing, van Wijk (2000) | Minimizes aspect ratios (rectangles stay near-square); easy to compare areas & click targets (used by WinDirStat, WizTree, GrandPerspective). | Reorders siblings by size descending (less stable when sizes change slightly). | **Default GUI treemap mode** |
| **Slice-and-Dice Treemap** | Shneiderman (1991, HCIL) | Original HCIL algorithm; strictly preserves alphabetical/input order; O(N) trivial computation. | Produces thin, high-aspect-ratio slivers when sizes vary widely. | **Selectable mode** (order-preserving) |
| **Strip Treemap** | Bederson, Shneiderman, Wattenberg (2002, HCIL) | Preserves input order while keeping average aspect ratios low via horizontal strips. | Slightly worse aspect ratios than Squarified on skewed distributions. | **Selectable mode** (ordered + readable) |
| **Cushion Treemap Shading** | van Wijk & van de Wetering (1999) | Adds subtle quadratic 3D ridge lighting per hierarchy level so nested folder boundaries pop visually without wasting border pixels. | Purely a rendering enhancement layered on top of Squarified/Strip/Slice-and-Dice. | **Toggleable shading overlay** in `StorageMapWidget` |

### 1.2 Complementary Non-Treemap Visualizations

| Visualization | Classic Examples | Strengths | Role in `tinyFileManager` |
| :--- | :--- | :--- | :--- |
| **Sunburst (Radial Ring Chart)** | GNOME Baobab, KDE Filelight | Concentric polar rings make **directory depth** and parent-child nesting immediately obvious; natural click-to-center drill-down. | **Included in Tier 1 + Qt6 GUI** (same `DiskUsageTree` input) |
| **Icicle Plot (Partition Bands)** | Flamegraphs, Chrome DevTools | Horizontal stacked bands give long file/folder names readable horizontal label space; excels on deep trees. | **Included in Tier 1 + Qt6 GUI** (same `DiskUsageTree` input) |
| **Proportional Tree-Bar List** | `ncdu`, WizTree top pane | 100% crisp in monochrome/ANSI terminals; exact sizes + percentage bars + instant keyboard drill-down. | **Included in `tfm-tui`** (Storage view) & `tfm-cli usage` |
| **Voronoi Treemap** | Balzer & Deussen (2005) | Organic polygonal cells with very low aspect ratios. | **Out of scope for v1** (iterative Lloyd relaxation is slow for 100k+ files; additive future extension behind `LayoutAlgorithm`). |

---

## 2. System Architecture

All tree aggregation, layout geometry, cushion ridge math, and hit-testing live in **Tier 1 (`libs/FileCore`, pure C++17, zero Qt)** so CLI, TUI, and Qt6 GUI share one deterministic, unit-tested engine.

### ASCII Diagram: Tiered Disk-Usage Visualization Architecture

```text
+-------------------------------------------------------------------------------+
|              HIERARCHICAL DISK-USAGE & TREEMAP ARCHITECTURE                   |
|                                                                               |
|  [Tier 1: libs/FileCore (Pure C++17, Strictly Zero Qt)]                       |
|                                                                               |
|   ScanRootResult[] / ScannedEntry[]                                           |
|        |                                                                      |
|        v                                                                      |
|   [DiskUsageTree (Arena-Indexed, Iterative, Bounded Depth <= 64)]             |
|    • Flat std::vector<DiskNode> (zero raw pointers, zero recursive dtor)      |
|    • Bottom-up totalBytes, fileCount, dirCount, dominant MediaFileKind        |
|    • O(1) drill-down to any nodeIdx + breadcrumb path extraction              |
|        |                                                                      |
|        v                                                                      |
|   [TreemapLayout (Pluggable LayoutAlgorithm)]                                 |
|    • Squarified (Bruls et al.) -> LayoutRect[] (x, y, w, h, depth, nodeIdx)   |
|    • SliceAndDice (Shneiderman 1991) -> LayoutRect[]                          |
|    • Strip (Bederson/Shneiderman 2002) -> LayoutRect[]                        |
|    • Icicle (horizontal depth bands) -> LayoutRect[]                          |
|    • Sunburst (polar rings) -> LayoutArc[] (innerR, outerR, startDeg, sweep)  |
|    • CushionSurface (van Wijk quadratic ridge coefficients, noexcept 0-heap)  |
|    • hitTestRect() / hitTestArc() (noexcept, zero heap)                       |
|        |                                                                      |
|   +----+-------------------------------+------------------------------+       |
|   |                                    |                              |       |
|   v                                    v                              v       |
|  [apps/cli (Zero Qt)]          [apps/tui (Zero Qt)]         [Tier 2: FileManagerQt]
|  • tfm-cli usage <dirs...>     • TuiTab::Storage ('8')       • FileManagerController
|  • Top-N tree bars & --json    • ncdu-style proportional       - rebuildDiskUsage()
|    (exports layout coords)       block bars + Enter/Bksp       - zoomToNode / Up
|                                  drill-down                  • Tier 3: apps/gui-qt
|                                                                - StorageMapWidget
|                                                                  (QPainter Cushion
|                                                                   Treemap / Sunburst
|                                                                   / Icicle + hover
|                                                                   tooltip + zoom)
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Layout & Interaction Pipeline

```mermaid
flowchart TD
    SCAN["ScannedEntry[] / ScanRootResult[]"] --> TREE["DiskUsageTree::build() (Arena, Iterative)"]
    TREE --> ZOOM["Select Active Root (nodeIdx, Breadcrumbs)"]
    ZOOM --> ALGO{"LayoutAlgorithm"}

    ALGO -->|Squarified / Slice / Strip / Icicle| RECTS["TreemapLayout::computeRects() -> LayoutRect[]"]
    ALGO -->|Sunburst| ARCS["TreemapLayout::computeSunburst() -> LayoutArc[]"]

    RECTS --> RENDER_QT["Qt6 StorageMapWidget (QPainter + Cushion Shading)"]
    ARCS --> RENDER_QT
    TREE --> RENDER_TUI["tfm-tui Storage Tab (Proportional Block Bars)"]
    RECTS --> RENDER_CLI["tfm-cli usage (--json Layout Export / Table)"]

    RENDER_QT --> HIT["Hover / Click -> hitTestRect() / hitTestArc() (noexcept)"]
    HIT -->|Click Dir| ZOOM
    HIT -->|Hover| TIP["Tooltip: Path, formatFileSize(), % of Root, File Count"]
```

---

## 3. Detailed Component Design

### 3.1 Tier 1: `libs/FileCore/DiskUsageTree.{h,cpp}` (Zero Qt)

- **Arena Storage (Zero Raw Pointers, Zero Stack Overflow):**
  - `static constexpr std::uint32_t kInvalidNode{0xFFFFFFFFU};`
  - `static constexpr std::uint16_t kMaxTreeDepth{64U};`
  - `struct DiskNode final`:
    - `std::uint32_t parentIdx{kInvalidNode};`
    - `std::uint32_t firstChildIdx{kInvalidNode};`
    - `std::uint32_t nextSiblingIdx{kInvalidNode};`
    - `std::uint64_t ownBytes{0U};`
    - `std::uint64_t totalBytes{0U};` *(aggregated bottom-up iteratively)*
    - `std::uint32_t fileCount{0U};`
    - `std::uint32_t dirCount{0U};`
    - `std::uint16_t depth{0U};`
    - `MediaFileKind kind{MediaFileKind::Other};`
    - `bool isDirectory{false};`
    - `std::string name{};` *(single path segment)*
    - `std::string fullPath{};` *(root + relative path)*
- **`class DiskUsageTree final`:**
  - `[[nodiscard]] static DiskUsageTree build(const std::vector<ScanRootResult>& results);`
  - `[[nodiscard]] static DiskUsageTree buildSingle(std::string_view rootDir, const std::vector<ScannedEntry>& entries);`
  - `[[nodiscard]] std::size_t nodeCount() const noexcept;`
  - `[[nodiscard]] const DiskNode* nodeAt(std::uint32_t idx) const noexcept;`
  - `[[nodiscard]] std::vector<std::uint32_t> childrenOf(std::uint32_t idx) const;` *(sorted by `totalBytes` desc, then `name` asc)*
  - `[[nodiscard]] std::vector<std::uint32_t> breadcrumbPath(std::uint32_t idx) const;` *(root -> ... -> `idx`)*
  - **Safety Invariants:**
    - Iterative path-segment insertion capped at `kMaxTreeDepth` (excess segments fold into the depth-64 parent cleanly).
    - Iterative bottom-up aggregation in reverse topological order (zero recursion).
    - Saturating `std::uint64_t` addition to prevent integer overflow on malformed sizes.

---

### 3.2 Tier 1: `libs/FileCore/TreemapLayout.{h,cpp}` (Zero Qt)

- **Enums (no booleans for algorithm/mode parameters):**
  - `enum class LayoutAlgorithm : std::uint8_t { Squarified = 0U, SliceAndDice, Strip, Icicle, Sunburst };`
  - `enum class LayoutColorMode : std::uint8_t { ByMediaKind = 0U, ByDepth, ByExtension };`
  - `enum class CushionMode : std::uint8_t { Enabled = 0U, Flat };`
- **Geometry Value Objects:**
  - `struct RectF final { double x{0.0}; double y{0.0}; double w{0.0}; double h{0.0}; };`
  - `struct CushionRidge final { double aX{0.0}; double bX{0.0}; double aY{0.0}; double bY{0.0}; };` *(van Wijk quadratic surface `z(x,y) = aX*x^2 + bX*x + aY*y^2 + bY*y`)*
  - `struct LayoutRect final`:
    - `std::uint32_t nodeIdx{kInvalidNode};`
    - `RectF bounds{};`
    - `CushionRidge cushion{};`
    - `std::uint16_t depth{0U};`
    - `MediaFileKind kind{MediaFileKind::Other};`
    - `bool isDirectory{false};`
  - `struct LayoutArc final`:
    - `std::uint32_t nodeIdx{kInvalidNode};`
    - `double innerRadius{0.0};` *(normalized `[0.0, 1.0]`)*
    - `double outerRadius{0.0};` *(normalized `[0.0, 1.0]`)*
    - `double startAngleDeg{0.0};` *(in `[0.0, 360.0)`)*
    - `double sweepAngleDeg{0.0};` *(in `(0.0, 360.0]`)*
    - `std::uint16_t depth{0U};`
    - `MediaFileKind kind{MediaFileKind::Other};`
    - `bool isDirectory{false};`
  - `struct LayoutOptions final`:
    - `LayoutAlgorithm algorithm{LayoutAlgorithm::Squarified};`
    - `std::uint16_t maxVisibleDepth{6U};` *(clamped to `[1, 16]`)*
    - `double minPixelArea{4.0};` *(prunes sub-pixel noise for 100k+ file trees)*
    - `double paddingPx{1.0};` *(optional inset for nested directories)*
    - `double cushionHeight{0.5};` *(van Wijk `h` in `[0.0, 1.0]`)*
    - `double cushionScale{0.75};` *(van Wijk `f` decay per depth in `[0.2, 0.95]`)*
    - `double sunburstInnerRatio{0.18};` *(center hub radius for "Up / Root" click target)*
    - `double minArcSweepDeg{0.5};` *(prunes invisible hairline wedges)*
- **Core Algorithms (`class TreemapLayout final`):**
  1. **`computeRects(const DiskUsageTree& tree, std::uint32_t rootIdx, const RectF& viewport, const LayoutOptions& opts, std::vector<LayoutRect>& outRects)`:**
     - Uses an explicit iterative work stack (`std::vector<WorkItem>`, zero recursion!) capped at `maxVisibleDepth`.
     - **Squarified:** Greedily builds rows along the shorter viewport edge while the worst aspect ratio `max(w/h, h/w)` improves, then subdivides the remaining rectangle.
     - **SliceAndDice:** Alternates horizontal (`depth % 2 == 0`) and vertical (`depth % 2 == 1`) proportional strips in deterministic sibling order.
     - **Strip:** Packs siblings into horizontal strips in input order while average aspect ratio decreases.
     - **Icicle:** Allocates equal vertical band height `viewport.h / (maxVisibleDepth + 1)` per depth and splits horizontal width proportionally by `totalBytes`.
     - Computes van Wijk `CushionRidge` accumulation per level (`addRidge(ridge, x0, x1, h)`).
  2. **`computeSunburst(const DiskUsageTree& tree, std::uint32_t rootIdx, const LayoutOptions& opts, std::vector<LayoutArc>& outArcs)`:**
     - Iterative BFS/stack traversal assigning angular spans `[startDeg, startDeg + sweepDeg]` proportional to `child.totalBytes / parent.totalBytes` across concentric rings `[innerR, outerR]`.
  3. **Zero-Heap Hit-Testing & Shading (`noexcept`, CERT ERR55-CPP):**
     - `[[nodiscard]] static std::uint32_t hitTestRect(const LayoutRect* rects, std::size_t count, double px, double py) noexcept;` *(returns deepest matching `nodeIdx`, or `kInvalidNode`)*
     - `[[nodiscard]] static std::uint32_t hitTestArc(const LayoutArc* arcs, std::size_t count, double normRadius, double angleDeg) noexcept;`
     - `[[nodiscard]] static float cushionShade(const CushionRidge& ridge, double px, double py) noexcept;` *(evaluates surface normal dot directional light `I in [0.15, 1.0]`)*
  4. **Slug Helpers (`noexcept`, zero heap):**
     - `layoutAlgorithmName(LayoutAlgorithm)` / `parseLayoutAlgorithm(std::string_view, LayoutAlgorithm&)`.

---

### 3.3 Tier 2 (`libs/FileManagerQt`) & Tier 3 (`apps/gui-qt`, `apps/tui`, `apps/cli`)

1. **Tier 2 (`libs/FileManagerQt/FileManagerController.{h,cpp}`):**
   - Owns `tfm::file::DiskUsageTree diskUsageTree_{};` and `std::uint32_t diskUsageRoot_{0U};`.
   - Rebuilds `diskUsageTree_` automatically after `scanDirectory()` / `scanAllSources()` (or on demand via `refreshDiskUsage()`).
   - Exposes `diskUsageTree()`, `diskUsageRoot()`, `zoomDiskUsage(std::uint32_t nodeIdx)`, `zoomDiskUsageUp()`, `resetDiskUsageZoom()`, and signal `diskUsageUpdated()`.
2. **Tier 3 Qt6 GUI (`apps/gui-qt/StorageMapWidget.{h,cpp}` + `MainWindow.{h,cpp}`):**
   - New `StorageMapWidget` (`QWidget` subclass) communicating strictly with `FileManagerController`:
     - Toolbar: Algorithm selector (`Squarified Treemap`, `Strip Treemap`, `Slice-and-Dice`, `Sunburst`, `Icicle`), Shading toggle (`Cushion` / `Flat`), Max Depth spinbox (`2..10`), and Breadcrumb bar (`Root > Movies > 4K`).
     - `paintEvent()`:
       - For rectangular modes: renders `LayoutRect[]` via `QPainter`; in Cushion mode renders a fast cached `QImage` buffer evaluated with `TreemapLayout::cushionShade()` (re-rendered only on resize, zoom, or data change — smooth 60 FPS hover highlight!).
       - For Sunburst mode: renders concentric `QPainterPath` ring wedges (`arcMoveTo` / `arcTo`) with center hub showing total size (`formatFileSize()`).
       - Draws crisp labels on cells larger than `60x20` px and a color legend by `MediaFileKind` (Video, Audio, Image, Subtitle, Document, Archive, Other).
     - `mouseMoveEvent()` / `mousePressEvent()`: uses `hitTestRect()` / `hitTestArc()` for instant hover outline + rich tooltip (`fullPath`, `formatFileSize(totalBytes)`, `% of view`, `fileCount`) and left-click to drill down into directories / right-click or back-button to zoom out.
   - `MainWindow`: appends `"Storage Map"` to `navRail_` and `centerStack_` (page index `6`, preserving `0..5`).
3. **Tier 3 TUI (`apps/tui`):**
   - Append `TuiTab::Storage` (key `'8'`) displaying `ncdu`-style proportional Unicode block bars (`[######----] 62.4%  4.20 GiB  Movies/`) with `Enter` to drill into a directory and `Backspace` to ascend.
4. **Tier 3 CLI (`apps/cli`):**
   - Add `tfm-cli usage <dirs...> [--layout squarified|slice|strip|sunburst|icicle] [--depth <1..16>] [--top <N>] [--json]` exporting both human-readable proportional bars and machine-readable layout coordinates (`--json`).

---

## 4. Safety, Compliance & MC/DC Test Matrix

- **Zero Qt** in `libs/FileCore`, `apps/cli`, `apps/tui` (`enforce_zero_qt`).
- **Zero raw `new`/`delete`** and **zero recursion** in `DiskUsageTree` and `TreemapLayout` (arena + explicit work stack -> immune to stack overflow on adversarial 100-level paths).
- **Zero heap in `noexcept` fast paths** (`hitTestRect`, `hitTestArc`, `cushionShade`, `parseLayoutAlgorithm`) verified under `ZeroHeapGuard` (CERT ERR55-CPP).
- **All function names `< 30` chars**, `{}` on every `if`, explicit `static_cast` (MISRA 7.0.6 / CERT INT31-C), full Doxygen on public APIs.

| Test Suite | Test Cases | Coverage Focus |
| :--- | :--- | :--- |
| `tests/FileCoreTests/TestTreemapLayout.cpp` | `DiskUsageTreeAggregatesNestedSizesAndCapsDepth` | Bottom-up byte/count totals, deterministic child sort, 0-byte files, depth > 64 folding, saturating sum. |
| `tests/FileCoreTests/TestTreemapLayout.cpp` | `SquarifiedSliceStripAndIcicleConserveAreaAndBounds` | Mathematical invariants: every rect inside viewport, zero overlap among same-depth siblings, `sum(leafAreas) == viewportArea` (within `1e-3`), Squarified mean aspect ratio <= Slice-and-Dice. |
| `tests/FileCoreTests/TestTreemapLayout.cpp` | `SunburstArcsCover360DegreesAndRespectDepthRings` | Sum of sibling sweeps == parent sweep, concentric `innerRadius < outerRadius <= 1.0`, `minArcSweepDeg` pruning. |
| `tests/FileCoreTests/TestTreemapLayout.cpp` | `HitTestCushionShadeAndParserAreZeroHeapAndMcdc` | `ZeroHeapGuard` (`allocCount() == 0U`), deepest-node hit-test, out-of-bounds/NaN/zero-viewport MC/DC vectors. |
| `tests/CliTuiTests/TestCliParser.cpp` & `TestCliApp.cpp` | `ParsesAndRunsUsageCommandWithLayoutsAndJson` | `tfm-cli usage` flags, invalid `--layout`/`--depth`, deterministic table & JSON coordinate export. |
| `tests/CliTuiTests/TestTuiApp.cpp` | `NavigatesStorageTabAndDrillsDownDirectories` | Key `'8'` (`TuiTab::Storage`), proportional bar rendering, `Enter`/`Backspace` drill-down. |
| `tests/FileManagerQtTests/TestFileManagerQt.cpp` | `StorageMapWidgetRendersAllLayoutsAndZooms` | `MainWindow::selectPage(6)`, renders Squarified/Cushion/Strip/Slice/Sunburst/Icicle offscreen without crash, verifies controller drill-down & zoom-out. |

---

## 5. Verifiable Execution Steps (`Step -> verify: [check]`)

| Step | Goal & Deliverables | Verification Gate (`Step -> verify: [check]`) |
| :--- | :--- | :--- |
| **1. `DiskUsageTree` (`FileCore`)** | Implement arena-indexed `libs/FileCore/DiskUsageTree.{h,cpp}` with iterative bottom-up aggregation, depth cap, and breadcrumb path extraction. | Unit tests in `TestTreemapLayout.cpp` pass (aggregation, sorting, 0-byte, depth > 64, overflow saturation). |
| **2. `TreemapLayout` (`FileCore`)** | Implement `libs/FileCore/TreemapLayout.{h,cpp}` (Squarified, Slice-and-Dice, Strip, Icicle, Sunburst, van Wijk cushion ridge math, `noexcept` zero-heap hit-testing). | `TestTreemapLayout.cpp` passes area conservation, aspect-ratio, 360-degree Sunburst, `ZeroHeapGuard`, and MC/DC tests. |
| **3. CLI & TUI Integration (`apps/cli`, `apps/tui`)** | Add `tfm-cli usage` (`--layout`, `--depth`, `--top`, `--json`) and `TuiTab::Storage` (`'8'`, `ncdu`-style proportional bars + drill-down). | `TestCliTui` passes all new parser, CLI, and TUI tests; zero Qt enforced. |
| **4. Qt6 `StorageMapWidget` & `MainWindow` (`FileManagerQt`, `gui-qt`)** | Add `FileManagerController` disk-usage/zoom APIs, `apps/gui-qt/StorageMapWidget.{h,cpp}` (cached Cushion Treemap + Sunburst + Icicle + hover tooltip + breadcrumbs), and `MainWindow` page index `6`. | `TestFileManagerQt` renders all 5 layout algorithms offscreen and verifies zoom/breadcrumb navigation. |
| **5. Full Verification & Sanitizer Gate** | Run full CTest, ASan, `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`, and update `docs/future_features.md`. | 100% green across all builds, sanitizers, and static compliance scripts. |
