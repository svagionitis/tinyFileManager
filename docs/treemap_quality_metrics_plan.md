# Treemap Layout Quality Metrics (`meanAspectRatio`, `maxAspectRatio`) — Implementation Plan

> Related docs: [treemap_implementation_investigation.md](treemap_implementation_investigation.md) | [treemap_visualization_plan.md](treemap_visualization_plan.md) | [strip_treemap_lookahead_plan.md](strip_treemap_lookahead_plan.md) | [pivot_treemap_plan.md](pivot_treemap_plan.md) | [squarified_sort_guard_plan.md](squarified_sort_guard_plan.md)

---

## 1. Motivation & HCIL Reference Parity

In the UMD HCIL Java Treemap reference (`LayoutCalculations`), layout quality is evaluated quantitatively using `averageAspectRatio(Mappable[])` alongside worst-case aspect ratio bounds.

In `tinyFileManager`, [TestTreemapLayout.cpp](../tests/FileCoreTests/TestTreemapLayout.cpp) currently computes ad-hoc inline aspect sums inside individual tests and has no reusable, `noexcept` zero-heap metric API on `TreemapLayout` to lock aspect-ratio regression bounds across all rectangular algorithms (`Squarified`, `Strip`, `PivotBySplitSize`, `SliceAndDice`).

---

## 2. API & Mathematical Design

### 2.1 Public API (`libs/FileCore/TreemapLayout.h`)

Add an explicit scope enum (no boolean parameters) and two `[[nodiscard]]` `noexcept` zero-heap static helpers matching `hitTestRect()`'s raw pointer + count interface:

```cpp
/// @enum MetricScope
/// @brief Selects which LayoutRect entries are included in aspect-ratio quality metrics.
enum class MetricScope : std::uint8_t {
    LeavesOnly = 0U, ///< Evaluate non-directory leaf rectangles only (HCIL default).
    AllRects         ///< Evaluate both directory containers and leaf rectangles.
};

[[nodiscard]] static double meanAspectRatio(const LayoutRect* rects,
                                            std::size_t count,
                                            MetricScope scope = MetricScope::LeavesOnly) noexcept;

[[nodiscard]] static double maxAspectRatio(const LayoutRect* rects,
                                           std::size_t count,
                                           MetricScope scope = MetricScope::LeavesOnly) noexcept;
```

### 2.2 Mathematical Invariants & Edge Cases

For each `LayoutRect` $r$ matching `scope`:
1. **Validity guard:** Require `std::isfinite(r.bounds.w) && std::isfinite(r.bounds.h) && r.bounds.w > 1e-12 && r.bounds.h > 1e-12`. Degenerate, negative, zero-area, or non-finite rectangles are skipped without dividing by zero or propagating `NaN`.
2. **Aspect ratio:** $\text{ar}(r) = \max(w / h,\; h / w) \ge 1.0$.
3. **Empty / no-match sentinel:** If `rects == nullptr || count == 0U` or zero valid rectangles match `scope`, return `0.0` (finite sentinel cleanly distinguishable from valid aspect ratios $\ge 1.0$).
4. **CERT ERR55-CPP:** Single-pass stack-only accumulation (`noexcept`, zero dynamic heap allocations).

### ASCII Flow Diagram

```text
+-------------------------------------------------------------------------------+
|                     LAYOUT QUALITY METRICS PIPELINE                           |
|                                                                               |
|  LayoutRect[0..count-1] + MetricScope (LeavesOnly | AllRects)                 |
|        |                                                                      |
|        v                                                                      |
|  Guard: rects == nullptr || count == 0  --> return 0.0                        |
|        |                                                                      |
|        v                                                                      |
|  Single-pass noexcept loop (zero heap allocations):                           |
|    - Skip directory if scope == LeavesOnly                                    |
|    - Skip if !isfinite(w) || !isfinite(h) || w <= 1e-12 || h <= 1e-12         |
|    - ar = max(w / h, h / w)                                                   |
|    - Accumulate sum += ar, maxAr = max(maxAr, ar), ++validCount               |
|        |                                                                      |
|        v                                                                      |
|  validCount == 0 ? 0.0 : (mean: sum / validCount | max: maxAr)                |
+-------------------------------------------------------------------------------+
```

### Mermaid Flow Diagram

```mermaid
flowchart TD
    IN["LayoutRect[0..count-1] + MetricScope"] --> G1{"rects == nullptr<br/>or count == 0?"}
    G1 -->|Yes| ZERO["Return 0.0"]
    G1 -->|No| LOOP["Single-pass noexcept loop"]
    LOOP --> F1{"Skip dir if LeavesOnly<br/>or invalid w/h?"}
    F1 -->|Skip| LOOP
    F1 -->|Valid| ACC["ar = max(w/h, h/w)<br/>update sum, maxAr, validCount"]
    ACC --> LOOP
    LOOP --> DONE{"validCount == 0?"}
    DONE -->|Yes| ZERO
    DONE -->|No| OUT["mean: sum / validCount<br/>max: maxAr"]
```

---

## 3. Step-by-Step Implementation Plan

### Step 1: Add `MetricScope`, `meanAspectRatio`, and `maxAspectRatio` (`libs/FileCore/TreemapLayout.{h,cpp}`)
- Declare `MetricScope`, `TreemapLayout::meanAspectRatio()`, and `TreemapLayout::maxAspectRatio()` in [TreemapLayout.h](../libs/FileCore/TreemapLayout.h) with full Doxygen documentation (`@brief`, `@param`, `@return`, `@note Exception Safety: noexcept; performs zero dynamic heap allocations`).
- Implement a private `rectAspectRatio(const RectF& bounds, double& outAr) noexcept` helper in [TreemapLayout.cpp](../libs/FileCore/TreemapLayout.cpp) shared by both `meanAspectRatio()` and `maxAspectRatio()`.
- **Verify:** `FileCore` compiles with zero warnings under `/W4 /WX` and `-Wall -Wextra -pedantic -Werror`.

### Step 2: Add Unit, Zero-Heap, MC/DC & Regression-Bound Tests (`tests/FileCoreTests/TestTreemapLayout.cpp`)
- Add dedicated test(s) in [TestTreemapLayout.cpp](../tests/FileCoreTests/TestTreemapLayout.cpp):
  1. **Exact arithmetic & scope filtering:** Verify `LeavesOnly` vs `AllRects` on synthetic directory + leaf rectangles (`100x50` -> `2.0`, `40x160` -> `4.0`, directory `200x20` -> `10.0`).
  2. **Zero-heap verification (`ZeroHeapGuard`):** Assert `allocCount() == 0U` across `meanAspectRatio` and `maxAspectRatio`.
  3. **MC/DC boundary & fault vectors:** `nullptr`, `count == 0`, directories-only under `LeavesOnly`, degenerate (`w == 0`, `h == 0`, negative), and non-finite (`NaN`, `Inf`) entries mixed with valid leaves.
  4. **Locked aspect-ratio regression bounds** on the canonical 7-item `{6, 6, 4, 3, 2, 2, 1}` `600x400` benchmark:
     - `Squarified`: `meanAspectRatio <= 1.75`, `maxAspectRatio <= 3.0`
     - `Strip`: `meanAspectRatio <= 2.2`, `maxAspectRatio <= 3.5`
     - `PivotBySplitSize`: `meanAspectRatio <= 2.5`, `maxAspectRatio <= 4.5`
     - Relative ordering: `Squarified` mean `< SliceAndDice` mean.
- **Verify:** `TestFileCore` passes 100%.

### Step 3: Update Documentation (`docs/treemap_implementation_investigation.md`)
- Add `treemap_quality_metrics_plan.md` to the `Related docs` banner in [treemap_implementation_investigation.md](treemap_implementation_investigation.md).
- Update Section 5 (`Quality metrics` row) and mark Section 6 item #4 as *Implemented*.
- **Verify:** `verify_relative_paths.py --strict` passes with 0 errors.

### Step 4: Full Verification & Static Compliance Gate
- Build full `RelWithDebInfo` across all targets.
- Run full CTest suite (`216+` tests, 100% pass, 0 warnings).
- Run all 4 static compliance scripts:
  - `verify_iwyu_cstdint.py --files libs/FileCore/TreemapLayout.h libs/FileCore/TreemapLayout.cpp tests/FileCoreTests/TestTreemapLayout.cpp --strict`
  - `verify_function_lengths.py libs tests`
  - `verify_type_conversions.py libs tests`
  - `verify_relative_paths.py --strict`
- **Verify:** All gates green.

---

## 4. Affected Files Summary

| File | Action | Purpose |
| :--- | :--- | :--- |
| `libs/FileCore/TreemapLayout.h` | Modify | Add `MetricScope`, `meanAspectRatio()`, and `maxAspectRatio()` |
| `libs/FileCore/TreemapLayout.cpp` | Modify | Implement `noexcept` zero-heap aspect-ratio helpers |
| `tests/FileCoreTests/TestTreemapLayout.cpp` | Modify | Add arithmetic, zero-heap, MC/DC boundary, and algorithm regression-bound tests |
| `docs/treemap_implementation_investigation.md` | Modify | Record quality metrics as implemented in Sections 5 & 6 |
| `docs/treemap_quality_metrics_plan.md` | Create | Detailed implementation plan |
