# Treemap Implementation Investigation

> Related docs: [treemap_visualization_plan.md](treemap_visualization_plan.md) | [strip_treemap_lookahead_plan.md](strip_treemap_lookahead_plan.md) | [pivot_treemap_plan.md](pivot_treemap_plan.md) | [squarified_sort_guard_plan.md](squarified_sort_guard_plan.md) | [treemap_quality_metrics_plan.md](treemap_quality_metrics_plan.md) | [storage_map_scan_sources_bugfix_plan.md](storage_map_scan_sources_bugfix_plan.md)
>
> References:
> - Wikipedia — Treemapping: https://en.wikipedia.org/wiki/Treemapping
> - UMD HCIL — Treemap History: https://www.cs.umd.edu/hcil/treemap-history/index.shtml
> - UMD HCIL — Treemap Java Demos: https://www.cs.umd.edu/hcil/treemap/demos/

---

## 1. Historical Lineage

1. **1990–1991 — Slice-and-Dice** (Shneiderman; Johnson & Shneiderman, UMD HCIL): Created to visualize disk usage on an 80 MB shared hard drive. Alternates horizontal and vertical partitions by tree depth. Preserves input ordering and stability, but produces thin slivers with unbounded aspect ratios.
2. **1999 — Cushion Treemaps** (van Wijk & van de Wetering, TU/e): Adds hierarchical parabolic surface ridges $z(x, y)$ shaded by a directional light source so nesting depth is readable without consuming border pixels.
3. **2000 — Squarified Treemaps** (Bruls, Huizing, van Wijk): Sorts siblings descending by weight and greedily packs strips along the shorter remaining side to minimize worst-case aspect ratio. Sacrifices input ordering and dynamic stability.
4. **2001 — Ordered / Pivot Treemaps** (Shneiderman & Wattenberg, InfoVis 2001): Introduces recursive 3-region ($R_1, R_2, R_3$) pivot partitioning (`PivotByMiddle`, `PivotBySize`, `PivotBySplitSize`) to preserve ordering and stability while keeping aspect ratios low.
5. **2002 — Strip & Quantum Treemaps** (Bederson, Shneiderman, Wattenberg, TOG 2002): Introduces **Strip** (ordered rows optimizing *mean* aspect ratio with optional lookahead) and **Quantum** (quantizes leaf dimensions to integer multiples of a fixed unit tile size, e.g., photo thumbnails in PhotoMesa).
6. **2005+ — Non-Rectangular & Stability Extensions**: **Voronoi Treemaps** (Balzer & Deussen, weighted Voronoi tessellation of arbitrary polygons), **Spiral / Snake**, **Gosper / Hilbert** space-filling curve layouts, and **Local Moves** stability optimizers.

---

## 2. Core Tiling Algorithms & Trade-offs

Every rectangular treemap trades off three competing properties:
- **Aspect ratio:** $\text{ar}(r) = \max(w/h,\, h/w) \ge 1.0$ (lower is better; $1.0$ is a square).
- **Order:** Spatial adjacency matches the input sequence (e.g., alphabetical or chronological).
- **Stability:** Small weight perturbations cause small coordinate changes (low Euclidean corner displacement).

| Algorithm | Ordering | Aspect Ratio | Stability | Partition Rule |
| :--- | :--- | :--- | :--- | :--- |
| **Slice-and-Dice** | Strict | Poor (unbounded slivers) | High | Single strip per level; alternates orientation on `depth % 2`. |
| **BinaryTree** | Partial | Medium | Medium | Splits list into two near-equal-weight halves recursively. |
| **Squarified** | Unordered (size desc) | Best (~1.2–2.0) | Low | Packs strip along $\min(w, h)$ while `worstAspect(row)` decreases. |
| **Strip** | Ordered | Good (~2.0–3.5) | Medium-High | Packs ordered strips while `avgAspect(row)` decreases (+ optional 1-strip lookahead). |
| **PivotByMiddle** | Ordered | Good | High | Pivot $P = L[\lfloor n/2 \rfloor]$; splits into $L_1, \{P\}, L_3 \to R_1, R_2, R_3$. |
| **PivotBySize** | Ordered | Good | Medium | Pivot $P = \arg\max_i w_i$ (largest item); anchors largest area first. |
| **PivotBySplitSize** | Ordered | Very Good | Medium-High | Chooses pivot $P$ minimizing $\left|\sum L_1 - \sum L_3\right|$ to balance sub-regions. |
| **Quantum** | Ordered | Constrained | Medium | Rounds strip dimensions to integer multiples of a unit cell $(u_w, u_h)$. |
| **Voronoi** | Unordered / Stable | Arbitrary polygons | High (seeded) | Iterative weighted Voronoi centroid relaxation; $O(k \cdot N \log N)$. |

---

## 3. Key Mathematical Formulas

### 3.1 Squarified Worst Aspect Ratio

For a candidate strip of areas $R = \{A_1, \dots, A_k\}$ with sum $S = \sum_{i=1}^{k} A_i$ placed along the shorter remaining side $s = \min(w, h)$:

$$\text{worst}(R, s) = \max\!\left(\frac{s^2 \max(A_i)}{S^2},\; \frac{S^2}{s^2 \min(A_i)}\right)$$

Items are appended to $R$ while $\text{worst}(R \cup \{A_{\text{next}}\}, s) \le \text{worst}(R, s)$. Otherwise $R$ is committed, the remaining rectangle is shrunk by thickness $S / s$, and a new strip starts.

### 3.2 Ordered Pivot Partition ($R_1, R_2, R_3$)

For bounding box $R$ oriented along its longer side (e.g., $w \ge h$), choose pivot $P$ via `PivotByMiddle`, `PivotBySize`, or `PivotBySplitSize`. Partition list $L$ into $L_1$ (items before $P$), $L_2$ (items immediately after $P$ sized so $P$'s aspect ratio is closest to $1.0$), and $L_3$ (remaining items), then recurse on $R_1, R_2, R_3$ until $|L| \le 4$:

```
+---------------------------------------------------+
|         |        R_P (Pivot P)       |            |
|   R_1   |----------------------------|    R_3     |
|  (L_1)  |            R_2             |   (L_3)    |
|         |           (L_2)            |            |
+---------------------------------------------------+
```

```mermaid
flowchart LR
    L["Ordered List L"] --> P["Select Pivot P<br/>(Middle / Size / SplitSize)"]
    P --> L1["L1 -> R1 (Left)"]
    P --> LP["P -> R_P (Middle-Top)"]
    P --> L2["L2 -> R2 (Middle-Bottom)"]
    P --> L3["L3 -> R3 (Right)"]
```

### 3.3 Van Wijk Cushion Ridge Shading

Each nested rectangle $[x_0, x_1] \times [y_0, y_1]$ at depth $d$ adds a parabolic ridge of height $h_d = h_0 \cdot f^d$ ($0 < f < 1$) to accumulated quadratic coefficients $(a_x, b_x, a_y, b_y)$:

$$a_x \mathrel{+}= -\frac{4 h_d}{(x_1 - x_0)^2}, \qquad b_x \mathrel{+}= \frac{4 h_d (x_0 + x_1)}{(x_1 - x_0)^2}$$

(and analogously for $a_y, b_y$ over $[y_0, y_1]$). At pixel $(x, y)$, the unnormalized surface normal is:

$$\mathbf{n} = \left(-(2 a_x x + b_x),\; -(2 a_y y + b_y),\; 1\right)$$

Directional shading intensity is computed via Lambertian reflectance $I = I_a + I_s \max(0, \hat{\mathbf{n}} \cdot \hat{\mathbf{l}})$.

---

## 4. UMD HCIL Java Reference Implementation (`cs.umd.edu/hcil/treemap/demos/`)

Authored by Martin Wattenberg and Ben Bederson at UMD HCIL (mirrored on SourceForge and adapted by Ben Fry for *Visualizing Data*).

### 4.1 Class & Interface Hierarchy

```
+-----------------------------------------------------------------------+
|                    HCIL JAVA TREEMAP ARCHITECTURE                     |
|                                                                       |
|   MapModel ──► Mappable[] (getSize, getBounds, setBounds, getOrder)   |
|       │                                                               |
|       ▼                                                               |
|   MapLayout (interface: layout(MapModel, Rect), getName, getDesc)     |
|       └── AbstractMapLayout (totalSize, sortDescending, sliceLayout)  |
|             ├── SliceLayout       (HORIZONTAL/VERTICAL/BEST/ALTERNATE)|
|             ├── SquarifiedLayout  (sortDescending + worst-aspect row) |
|             ├── StripTreemap      (ordered strips + lookahead flag)   |
|             ├── BinaryTreeLayout  (balanced-weight binary partition)  |
|             └── OrderedTreemap / PivotByMiddle / PivotBySize /        |
|                 PivotBySplitSize                                      |
+-----------------------------------------------------------------------+
```

```mermaid
classDiagram
    class MapModel {
        <<interface>>
        +getItems() Mappable[]
    }
    class Mappable {
        <<interface>>
        +getSize() double
        +getBounds() Rect
        +setBounds(Rect) void
        +getOrder() int
        +getDepth() int
    }
    class MapLayout {
        <<interface>>
        +layout(MapModel, Rect) void
        +getName() String
        +getDescription() String
    }
    class AbstractMapLayout {
        <<abstract>>
        +totalSize(Mappable[]) double
        +sortDescending(Mappable[]) Mappable[]
        +sliceLayout(Mappable[], Rect, int) void
    }
    MapModel --> Mappable
    MapLayout <|.. AbstractMapLayout
    AbstractMapLayout <|-- SliceLayout
    AbstractMapLayout <|-- SquarifiedLayout
    AbstractMapLayout <|-- StripTreemap
    AbstractMapLayout <|-- BinaryTreeLayout
    AbstractMapLayout <|-- OrderedTreemap
    OrderedTreemap <|-- PivotByMiddle
    OrderedTreemap <|-- PivotBySize
    OrderedTreemap <|-- PivotBySplitSize
```

### 4.2 Notable Reference Implementation Details

- **Decoupled Data Model:** `Mappable` abstracts leaf/branch items (`size`, `bounds`, `order`, `depth`); `TreeModel` wraps hierarchical trees and invokes any `MapLayout` recursively per level with optional `Border` insets.
- **Strip Lookahead (`StripTreemap.setLookahead(boolean)`):** After closing strip $k$, when lookahead is enabled, the algorithm tests moving items across the boundary between strip $k$ and strip $k + 1$ and commits whichever split minimizes the **combined** average aspect ratio of both strips. This prevents degenerate trailing strips.
- **Evaluation Harness (`LayoutCalculations`):** Benchmarks algorithms across synthetic and real hierarchies using three metrics:
  1. `averageAspectRatio(Mappable[])` — mean aspect ratio across all leaves.
  2. `distanceChange(before, after)` — layout stability across incremental weight updates.
  3. `readability(Mappable[])` — fraction of direction reversals when scanning items in sequential order.

---

## 5. Comparison With Current `tinyFileManager` Implementation

Current implementation resides in:
- [TreemapLayout.h](../libs/FileCore/TreemapLayout.h)
- [TreemapLayout.cpp](../libs/FileCore/TreemapLayout.cpp)
- [DiskUsageTree.h](../libs/FileCore/DiskUsageTree.h)
- [StorageMapWidget.cpp](../apps/gui-qt/StorageMapWidget.cpp)
- [TestTreemapLayout.cpp](../tests/FileCoreTests/TestTreemapLayout.cpp)

| Aspect | HCIL Java Reference | `tinyFileManager` (`TreemapLayout.cpp`) | Gap / Observation |
| :--- | :--- | :--- | :--- |
| **Execution model** | Recursive `TreeModel` + `MapLayout` | Iterative explicit work stack (`WorkItem`) | Stronger stack safety; depth capped at `kMaxDepth = 16`. |
| **Squarified** | Explicitly sorts `Mappable[]` descending inside `SquarifiedLayout` | Explicit $O(n)$ `isDescendingArea()` check + `std::stable_sort` inside `subdivideSquarified()`, plus public `squarifyWeights()` ([TreemapLayout.cpp](../libs/FileCore/TreemapLayout.cpp)) | Implemented ([squarified_sort_guard_plan.md](squarified_sort_guard_plan.md)); decoupled from `DiskUsageTree::childrenOf()` with zero overhead when pre-sorted. |
| **Strip layout** | Supports **lookahead** across adjacent strips + adaptive orientation | Adaptive container orientation (`rem.w >= rem.h`) + Bederson/Shneiderman 1-strip lookahead (`n1`, `n1 + 1`, `n1 - 1`) via zero-alloc slice helpers | Implemented ([strip_treemap_lookahead_plan.md](strip_treemap_lookahead_plan.md)); matches HCIL rotational symmetry and avoids trailing slivers. |
| **Ordered Pivot layouts** | `PivotByMiddle`, `PivotBySize`, `PivotBySplitSize` | Iterative `PivotBySplitSize` (`LayoutAlgorithm::PivotBySplitSize`, slug `"pivot"`) | Implemented ([pivot_treemap_plan.md](pivot_treemap_plan.md)); ordered, rotationally symmetric, low perturbation jitter. |
| **Slice-and-Dice** | `HORIZONTAL`, `VERTICAL`, `BEST`, `ALTERNATE` | `ALTERNATE` (`cur.relDepth % 2 == 0`) | Matches classic Shneiderman 1991. |
| **Cushion shading** | Not in base HCIL Java demo (from van Wijk 1999) | Full van Wijk quadratic ridge accumulation + directional lighting | Exact van Wijk math; `noexcept` zero-heap evaluation. |
| **Hit-testing** | Linear scan over `Mappable` tree | `noexcept` zero-heap linear scan picking deepest matching rect | Compliant with CERT ERR55-CPP. |
| **Quality metrics** | `averageAspectRatio`, `distanceChange`, `readability` | `noexcept` zero-heap `meanAspectRatio()` & `maxAspectRatio()` with `MetricScope` ([TreemapLayout.h](../libs/FileCore/TreemapLayout.h)) | Implemented ([treemap_quality_metrics_plan.md](treemap_quality_metrics_plan.md)); locks aspect-ratio regression bounds in [TestTreemapLayout.cpp](../tests/FileCoreTests/TestTreemapLayout.cpp). |

---

## 6. Concrete Improvement Opportunities

1. ~~**Strip orientation & lookahead:**~~ *Implemented* — adaptive container orientation (`rem.w >= rem.h`) and 1-strip lookahead in `subdivideStrip()` ([strip_treemap_lookahead_plan.md](strip_treemap_lookahead_plan.md)).
2. ~~**Add `PivotBySplitSize` (Ordered):**~~ *Implemented* — iterative `PivotBySplitSize` with `findSplitPivot()` and `chooseL2Count()` ([pivot_treemap_plan.md](pivot_treemap_plan.md)).
3. ~~**Explicit sort guard in `subdivideSquarified`:**~~ *Implemented* — $O(n)$ `isDescendingArea()` check + `std::stable_sort` in `subdivideSquarified()` and `TreemapLayout::squarifyWeights()` ([squarified_sort_guard_plan.md](squarified_sort_guard_plan.md)).
4. ~~**Layout quality metrics:**~~ *Implemented* — `noexcept` zero-heap `meanAspectRatio()` and `maxAspectRatio()` with `MetricScope` and locked regression bounds in [TestTreemapLayout.cpp](../tests/FileCoreTests/TestTreemapLayout.cpp) ([treemap_quality_metrics_plan.md](treemap_quality_metrics_plan.md)).
