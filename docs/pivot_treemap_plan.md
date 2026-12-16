# PivotBySplitSize (Ordered Treemap) — Implementation Plan (*Implemented*)

> Related docs: [treemap_implementation_investigation.md](treemap_implementation_investigation.md) | [treemap_visualization_plan.md](treemap_visualization_plan.md) | [strip_treemap_lookahead_plan.md](strip_treemap_lookahead_plan.md)

---

## 1. Goal & Motivation

Add the **PivotBySplitSize** ordered treemap algorithm (Shneiderman & Wattenberg, InfoVis 2001; Bederson, Shneiderman & Wattenberg, TOG 2002) as an additive `LayoutAlgorithm` option in `FileCore`.

- **Why:** `Squarified` minimizes aspect ratios but reorders siblings by size descending, causing large visual jumps when directory sizes change during live scans. `SliceAndDice` is stable and ordered but creates unreadable slivers. `PivotBySplitSize` preserves alphabetical sibling order, maintains low aspect ratios via area-balanced pivot splits, and minimizes layout jitter under weight updates.
- **Backward compatibility:** Existing `LayoutAlgorithm` enum values (`Squarified = 0U`, `SliceAndDice`, `Strip`, `Icicle`, `Sunburst`), default `LayoutOptions`, and existing CLI/GUI behavior remain unchanged.

---

## 2. Blast Radius & Affected Files

| File | Change |
| :--- | :--- |
| [TreemapLayout.h](../libs/FileCore/TreemapLayout.h) | Append `PivotBySplitSize` enumerator to `LayoutAlgorithm`; update `algoName()` Doxygen comment. |
| [TreemapLayout.cpp](../libs/FileCore/TreemapLayout.cpp) | Add iterative `subdividePivot()` + `noexcept` helpers (`findSplitPivot`, `chooseL2Count`, `placeSmallPivot`); wire into `computeRects()` alphabetical sort & dispatch, `algoName()`, and `parseAlgo()`. |
| [StorageMapWidget.cpp](../apps/gui-qt/StorageMapWidget.cpp) | Add `"Pivot Treemap (Ordered)"` entry to `algoCombo_`. |
| [CliApp.cpp](../apps/cli/CliApp.cpp) / [CliParser.cpp](../apps/cli/CliParser.cpp) | Automatically supported via `TreemapLayout::parseAlgo()` and `algoName()`; update `--algo` help string if listed. |
| [TestTreemapLayout.cpp](../tests/FileCoreTests/TestTreemapLayout.cpp) | Add area/bounds, order-preservation, rotational-symmetry, perturbation-stability, MC/DC edge-case, and `ZeroHeapGuard` parser tests. |
| [TestFileManagerQt.cpp](../tests/FileManagerQtTests/TestFileManagerQt.cpp) | Add `LayoutAlgorithm::PivotBySplitSize` to the offscreen widget render loop. |

---

## 3. Algorithm Design (Iterative, Zero-Recursion)

To satisfy `compliance.md` (bounded recursion / no unbounded call-stack growth on untrusted directory fan-out), `subdividePivot()` uses an explicit `std::vector<PivotFrame>` work stack rather than C++ recursion.

### 3.1 Partition Geometry ($R_1, R_P, R_2, R_3$)

For a slice `items[start .. start + count)` in bounding box `rect`:
- **Orientation:** `horiz = (rect.w >= rect.h)`.
- **Pivot selection (`findSplitPivot`):** Choose index $p \in [\text{start}, \text{start} + \text{count})$ minimizing $\left|\sum_{i < p} A_i - \sum_{i > p} A_i\right|$.
  - $L_1 = [\text{start}, p)$ (items before $P$).
  - $P = \text{items}[p]$.
  - Remaining suffix $[p + 1, \text{start} + \text{count})$ is split into $L_2$ (count $k_2$) and $L_3$ (remaining).
- **$L_2$ selection (`chooseL2Count`):** Scan $k_2 \in [0, \text{afterCount}]$ to minimize the aspect ratio of $R_P$ inside the middle band $R_{P2}$:
  - When `horiz == true`: $w_{P2} = \frac{A_P + S(L_2)}{S_{\text{rem}}} \cdot R_{\text{rem}}.w$, $h_P = \frac{A_P}{A_P + S(L_2)} \cdot R_{\text{rem}}.h$, $\text{ar}(R_P) = \max(w_{P2}/h_P,\; h_P/w_{P2})$.
  - When `horiz == false`: symmetric swap of width and height.
- **Termination guarantee:** $P$ is emitted directly into `outPlaced`, so every pushed child frame ($L_1, L_2, L_3$) has strictly fewer items than `count` ($\le \text{count} - 1$).

### ASCII Diagram: Landscape (`rect.w >= rect.h`) Partition

```
+---------------------------------------------------------------+
|               |           R_P (Pivot P)        |              |
|      R_1      |--------------------------------|     R_3      |
|     (L_1)     |              R_2               |    (L_3)     |
|               |             (L_2)              |              |
+---------------------------------------------------------------+
     w1 = S1/S * W       wP2 = (Ap+S2)/S * W       w3 = S3/S * W
```

### Mermaid Diagram: Iterative `subdividePivot()` Flow

```mermaid
flowchart TD
    START["Push PivotFrame{0, items.size(), rect}"] --> LOOP{"Stack non-empty?"}
    LOOP -->|No| DONE["Return outPlaced"]
    LOOP -->|Yes| POP["Pop frame (start, count, rect)"]
    POP --> SMALL{"count <= 2?"}
    SMALL -->|Yes| BASE["layoutRowRange along longer side"]
    BASE --> LOOP
    SMALL -->|No| PIVOT["p = findSplitPivot(start, count)"]
    PIVOT --> L2["k2 = chooseL2Count(p, afterCount, remRect)"]
    L2 --> SPLIT["Compute R1, R_P, R2, R3"]
    SPLIT --> EMIT["Emit R_P; push R3, R2, R1 (reverse for L1->P->L2->L3 order)"]
    EMIT --> LOOP
```

### 3.2 Base Cases & Ordering Invariant
- `count == 0` or `rect.w <= 1e-9` or `rect.h <= 1e-9`: skip.
- `count == 1`: emit `items[start]` occupying full `rect`.
- `count == 2`: call `layoutRowRange(data, start, 2U, rect, rect.w >= rect.h, outPlaced)`.
- For `count >= 3`: push in reverse order (`R3`, `R2`, `P` marker or direct emit in LIFO order) so `outPlaced` stays in deterministic order and area sums to `rect.w * rect.h` without drift (last sub-region snaps to `rect` edge).

### 3.3 CLI / Config Slugs (`noexcept`, Zero-Heap)
- `algoName(LayoutAlgorithm::PivotBySplitSize)` -> `"pivot"`.
- `parseAlgo()` accepts `"pivot"`, `"pivot-split"`, and `"pivot-by-split-size"` case-insensitively via `equalsIgnoreCase()`.

---

## 4. Safety & Compliance Constraints

- **Tier 1 zero-Qt:** Pure C++17 in `libs/FileCore` only.
- **Function names `< 30` chars:** `findSplitPivot` (14), `chooseL2Count` (13), `subdividePivot` (14).
- **MISRA / CERT:** Explicit `static_cast<double>`, `{}` initialization, `{}` on all `if` statements, `[[nodiscard]]` and `noexcept` on pure math helpers, zero heap allocations inside `parseAlgo()` / `algoName()` / `hitTestRect()`.
- **Bounded work:** Iterative stack only; every frame strictly reduces `count` by at least 1, so max stack depth is bounded by `items.size()`.

---

## 5. Verifiable Implementation Steps

| Step | Action | Verification Check |
| :--- | :--- | :--- |
| **1. Baseline** | Build `build-core` and confirm full CTest passes before edits. | 100% existing tests pass, 0 warnings. |
| **2. Enum & Parser Wiring** | Add `LayoutAlgorithm::PivotBySplitSize` to [TreemapLayout.h](../libs/FileCore/TreemapLayout.h), wire `algoName()` / `parseAlgo()` and `StorageMapWidget` combo item. | Clean build with `-Wall -Wextra -pedantic -Werror`. |
| **3. Iterative `subdividePivot()`** | Implement `findSplitPivot()`, `chooseL2Count()`, `subdividePivot()` in [TreemapLayout.cpp](../libs/FileCore/TreemapLayout.cpp) and wire into `computeRects()`. | Area conservation, bounds, and non-overlapping layout pass. |
| **4. Unit, Stability & Edge-Case Tests** | Add tests in [TestTreemapLayout.cpp](../tests/FileCoreTests/TestTreemapLayout.cpp) (and [TestFileManagerQt.cpp](../tests/FileManagerQtTests/TestFileManagerQt.cpp)): area/bounds, rotational symmetry (`W x H` vs `H x W`), perturbation stability (weight tweak causes lower corner drift than `Squarified`), `count = 1..5, 50`, `1e9 : 1` skew, zero-byte siblings, `NaN`/zero viewport, and `ZeroHeapGuard` on `parseAlgo("pivot")`. | All new and existing `TreemapLayoutTests` pass GREEN. |
| **5. Full Verification Gate** | Run full CTest suite, `verify_iwyu_cstdint.py --strict`, `verify_relative_paths.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and ASan + UBSan on `TestFileCore`. | 0 test failures, 0 compliance errors, 0 sanitizer findings. |
| **6. Docs Sync** | Mark `PivotBySplitSize` implemented in [treemap_implementation_investigation.md](treemap_implementation_investigation.md) and this plan. | `verify_relative_paths.py --strict` reports 0 errors. |
