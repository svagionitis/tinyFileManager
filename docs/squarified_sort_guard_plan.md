# Explicit Sort Guard in `subdivideSquarified` — Implementation Plan

> Related docs: [treemap_implementation_investigation.md](treemap_implementation_investigation.md) | [treemap_visualization_plan.md](treemap_visualization_plan.md) | [strip_treemap_lookahead_plan.md](strip_treemap_lookahead_plan.md) | [pivot_treemap_plan.md](pivot_treemap_plan.md)

---

## 1. Problem Statement & Root Cause

In [TreemapLayout.cpp](../libs/FileCore/TreemapLayout.cpp), `subdivideSquarified()` currently accepts `const std::vector<WeightedItem>& items` and iterates directly in caller-supplied order:

- **Mathematical requirement (Bruls, Huizing, van Wijk 2000):** The greedy `nextWorst <= curWorst` stopping criterion relies on areas being processed in **non-increasing (descending) order** ($A_0 \ge A_1 \ge \dots \ge A_{n-1}$). When smaller items precede larger items, strips close prematurely or pack tiny items along the longest edge, inflating aspect ratios.
- **Implicit coupling:** `TreemapLayout::computeRects()` currently depends on `DiskUsageTree::childrenOf()` pre-sorting children by `(totalBytes desc, name asc)`. If `childrenOf()` changes or any caller passes unsorted weights, `subdivideSquarified()` degrades silently without error.
- **HCIL Java reference parity:** `SquarifiedLayout.java` explicitly sorts its items descending inside the layout routine itself.

---

## 2. Architecture & Design

### 2.1 In-Function Fast-Path Sort Guard (`subdivideSquarified`)

Inside `subdivideSquarified(std::vector<WeightedItem>& items, RectF rem, std::vector<std::pair<std::uint32_t, RectF>>& outPlaced)`:

1. **Sanitize / guard viewport & empty input:** Early return if `items.empty() || rem.w <= 1e-9 || rem.h <= 1e-9`.
2. **O(n) zero-allocation check (`isDescendingArea`):** Scan adjacent pairs once:
   - Return `false` if any `items[i - 1U].area < items[i].area`.
   - If already sorted (the common `DiskUsageTree::childrenOf()` path), skip sorting completely — **zero extra allocations and O(n) overhead**.
3. **Stable descending sort on unsorted input:** If `!isDescendingArea(items)`, run `std::stable_sort` with `[](const WeightedItem& a, const WeightedItem& b) noexcept { return a.area > b.area; }`.
   - Using `std::stable_sort` preserves deterministic tie-breaking (e.g., alphabetical `name asc` or original `inputIndex` order) for equal-weight items.
4. **Skip non-positive / non-finite items safely:** Ensure any item with `!std::isfinite(area) || area <= 0.0` is excluded before packing so `worstAspect()` never encounters NaN or zero-area divisions.

### 2.2 Public Weight-Packing Entry Point (`TreemapLayout::squarifyWeights`)

Because `DiskUsageTree::childrenOf()` always pre-sorts children, `computeRects(tree, ...)` alone cannot feed unsorted inputs into `subdivideSquarified()` during unit testing. Exposing a cohesive, zero-Qt static helper on `TreemapLayout` decouples squarified packing from `DiskUsageTree` and enables direct unsorted-input tests:

```cpp
struct WeightedRect final {
    std::size_t inputIndex{0U};
    RectF bounds{};
};

static void squarifyWeights(const double* weights,
                            std::size_t count,
                            const RectF& viewport,
                            std::vector<WeightedRect>& outRects);
```

- Filters out `!std::isfinite(w) || w <= 0.0`, normalizes positive weights to `viewport.w * viewport.h`, and delegates directly to `subdivideSquarified()`.
- Zero Qt dependencies, `[[nodiscard]]` where applicable, function name `squarifyWeights` (15 chars `< 30`), strict `<cstddef>` / `<cstdint>` / `std::` qualification.

### ASCII Flow Diagram

```text
+-------------------------------------------------------------------------------+
|                    SQUARIFIED EXPLICIT SORT GUARD FLOW                        |
|                                                                               |
|  computeRects(Squarified)            squarifyWeights(weights, count, vp)      |
|            |                                       |                          |
|            +-------------------+-------------------+                          |
|                                v                                              |
|                    subdivideSquarified(items, rem, out)                       |
|                                |                                              |
|                                v                                              |
|                    isDescendingArea(items)?                                   |
|                      /                  \                                     |
|                 [Yes: O(n)]        [No: unsorted]                             |
|                     |                    |                                    |
|                     |                    v                                    |
|                     |       std::stable_sort(area desc)                       |
|                     |       (preserves tie-break order)                       |
|                     \                    /                                    |
|                      +--------+---------+                                     |
|                               v                                               |
|            Greedy Bruls/Huizing/van Wijk strip packing                        |
+-------------------------------------------------------------------------------+
```

### Mermaid Flow Diagram

```mermaid
flowchart TD
    A["computeRects (Squarified)"] --> C["subdivideSquarified(items, rem, out)"]
    B["squarifyWeights(weights, count, vp)"] --> C
    C --> D{"isDescendingArea(items)?"}
    D -->|Yes - O(n) fast path| F["Greedy worstAspect strip packing"]
    D -->|No - unsorted| E["std::stable_sort(area desc)"]
    E --> F
    F --> G["Emit positioned rectangles"]
```

---

## 3. Step-by-Step Implementation Plan

### Step 1: Add Explicit Sort Guard & `squarifyWeights()` (`libs/FileCore/TreemapLayout.{h,cpp}`)
- Add `WeightedRect` and `TreemapLayout::squarifyWeights()` with full Doxygen documentation to [TreemapLayout.h](../libs/FileCore/TreemapLayout.h).
- Add `isDescendingArea()` helper and update `subdivideSquarified()` in [TreemapLayout.cpp](../libs/FileCore/TreemapLayout.cpp) to check `isDescendingArea(items)` and `std::stable_sort` descending by `area` whenever unsorted.
- Implement `TreemapLayout::squarifyWeights()` delegating to `subdivideSquarified()`, rejecting invalid viewports, `nullptr`, `count == 0`, non-finite (`NaN`, `Inf`), and `<= 0.0` weights cleanly.
- **Verify:** `FileCore` compiles with zero warnings under `/W4` / `-Wall -Wextra -pedantic -Werror`.

### Step 2: Add Edge-Case, Order-Invariance & MC/DC Unit Tests (`tests/FileCoreTests/TestTreemapLayout.cpp`)
- Add targeted unit tests in [TestTreemapLayout.cpp](../tests/FileCoreTests/TestTreemapLayout.cpp):
  1. **Order-invariance (descending vs ascending vs shuffled):** Feed `{6, 6, 4, 3, 2, 2, 1}`, `{1, 2, 2, 3, 4, 6, 6}`, and `{1, 6, 2, 6, 3, 4, 2}` into `squarifyWeights()` on a `600x400` viewport; assert identical area conservation, identical geometry/aspect-ratio distribution, and `meanAspect < 1.8`.
  2. **Tie-break stability (`std::stable_sort`):** Feed equal weights `{5.0, 5.0, 5.0, 5.0}` and mixed ties `{1.0, 5.0, 5.0, 2.0}`; assert equal-weight items retain their relative `inputIndex` order in `outRects`.
  3. **Boundary & fault inputs (MC/DC guard vectors):** `weights == nullptr`, `count == 0`, invalid viewport (`w <= 0`, `h <= 0`, `NaN`, `Inf`), single item, all-zero/negative weights, mixed `NaN`/`Inf`/`-5.0` alongside valid positive weights (verifying only finite positive items are emitted and conserve viewport area).
  4. **Existing `computeRects(Squarified)` regression check:** Verify existing `DiskUsageTree` squarified layout tests remain 100% identical.
- **Verify:** `TestFileCore` passes 100%.

### Step 3: Update Documentation (`docs/treemap_implementation_investigation.md`)
- Add `squarified_sort_guard_plan.md` to the `Related docs` header in [treemap_implementation_investigation.md](treemap_implementation_investigation.md).
- Update Section 5 (`Squarified` row) to note that `subdivideSquarified()` enforces descending area order via an $O(n)$ fast-path check + `std::stable_sort`, removing implicit coupling to `DiskUsageTree::childrenOf()`.
- Mark Section 6 item #3 as *Implemented* with a relative link to [squarified_sort_guard_plan.md](squarified_sort_guard_plan.md).
- **Verify:** `verify_relative_paths.py --strict` passes with 0 errors.

### Step 4: Full Verification & Static Compliance Gate
- Build full `RelWithDebInfo` across all targets.
- Run full CTest suite (`194+` tests, 100% pass, 0 warnings).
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
| `libs/FileCore/TreemapLayout.h` | Modify | Add `WeightedRect` and `TreemapLayout::squarifyWeights()` |
| `libs/FileCore/TreemapLayout.cpp` | Modify | Add `isDescendingArea()` fast-path + `std::stable_sort` guard in `subdivideSquarified()` and implement `squarifyWeights()` |
| `tests/FileCoreTests/TestTreemapLayout.cpp` | Modify | Add order-invariance, tie-break stability, and MC/DC boundary tests |
| `docs/treemap_implementation_investigation.md` | Modify | Record sort guard as implemented in Sections 5 & 6 |
| `docs/squarified_sort_guard_plan.md` | Create | Detailed implementation plan |
