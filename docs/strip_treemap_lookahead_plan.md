# Strip Treemap Adaptive Orientation & 1-Strip Lookahead — Implementation Plan (*Implemented*)

> Related docs: [treemap_implementation_investigation.md](treemap_implementation_investigation.md) | [treemap_visualization_plan.md](treemap_visualization_plan.md)

---

## 1. Scope & Blast Radius

- **Production files:**
  - [TreemapLayout.cpp](../libs/FileCore/TreemapLayout.cpp) — replace `avgAspect()` and `subdivideStrip()` with zero-allocation slice math (`stripAspectSum`, `greedyStripLen`, `evalTwoStrips`, `layoutRowRange`).
  - [TreemapLayout.h](../libs/FileCore/TreemapLayout.h) — unchanged (preserves existing public ABI/API and `LayoutOptions` defaults).
- **Test files:**
  - [TestTreemapLayout.cpp](../tests/FileCoreTests/TestTreemapLayout.cpp) — add portrait/landscape symmetry, skewed lookahead, order-preservation, and MC/DC edge-case tests.
- **Unchanged callers audited:**
  - [StorageMapWidget.cpp](../apps/gui-qt/StorageMapWidget.cpp)
  - [CliApp.cpp](../apps/cli/CliApp.cpp)
  - [TestFileManagerQt.cpp](../tests/FileManagerQtTests/TestFileManagerQt.cpp)

---

## 2. Design Decisions

1. **Always-on 1-strip lookahead:** No extra `LayoutOptions` flag; preserves backward compatibility for all existing callers.
2. **Container-wide adaptive orientation:** Select `horiz = (rem.w >= rem.h)` once per container (`inner` rect) at entry to `subdivideStrip()`:
   - `rem.w >= rem.h` (landscape): horizontal strips spanning `rem.w`, stacking top-to-bottom.
   - `rem.h > rem.w` (portrait): vertical strips spanning `rem.h`, stacking left-to-right.
   - Keeps sequential reading order uniform within a directory and restores 90-degree rotational symmetry (`W x H` and `H x W` produce identical aspect ratios).
3. **Zero-allocation slice evaluation:** Evaluate candidate strips via index slices `[start, count)` on `items.data()` inside `noexcept` helpers rather than pushing/popping a temporary `std::vector<WeightedItem>`.

---

## 3. Algorithm Architecture

### ASCII Diagram: Adaptive Strip + 1-Strip Lookahead Flow

```
+-----------------------------------------------------------------------+
|              subdivideStrip(items, rem, outPlaced)                    |
|                                                                       |
|  horiz = (rem.w >= rem.h);  side = horiz ? rem.w : rem.h;  idx = 0    |
|                                                                       |
|  while idx < N and rem.w > 1e-9 and rem.h > 1e-9:                     |
|      n1 = greedyStripLen(items, N, idx, side)                         |
|      if idx + n1 < N:                                                 |
|          score0 = evalTwoStrips(idx, n1)      // baseline split       |
|          score+ = evalTwoStrips(idx, n1 + 1)  // pull 1 from strip 2  |
|          score- = evalTwoStrips(idx, n1 - 1)  // push 1 to strip 2    |
|          n1 = argmin(score0, score+, score-)                          |
|      layoutRowRange(items, idx, n1, rem, horiz, outPlaced)            |
|      idx += n1                                                        |
+-----------------------------------------------------------------------+
```

### Mermaid Diagram: Lookahead Decision Flow

```mermaid
flowchart TD
    START["Enter subdivideStrip(items, rem)"] --> ORIENT["horiz = (rem.w >= rem.h)<br/>side = horiz ? rem.w : rem.h"]
    ORIENT --> LOOP{"idx < N and rem valid?"}
    LOOP -->|No| DONE["Return outPlaced"]
    LOOP -->|Yes| GREEDY["n1 = greedyStripLen(idx, side)"]
    GREEDY --> MORE{"idx + n1 < N?"}
    MORE -->|No| PLACE["layoutRowRange(idx, n1, rem, horiz)"]
    MORE -->|Yes| LOOK["Evaluate combined mean AR:<br/>n1, n1 + 1, and n1 - 1 (if n1 > 1)"]
    LOOK --> PICK["Select n1 with minimum combined AR"]
    PICK --> PLACE
    PLACE --> ADV["idx += n1"]
    ADV --> LOOP
```

---

## 4. Verifiable Steps

| Step | Action | Verification Check |
| :--- | :--- | :--- |
| **1. Baseline** | Build and run existing full CTest suite before editing. | `ctest --test-dir build --output-on-failure` passes 100%. |
| **2. RED & Edge-Case Tests** | Add portrait/landscape rotational symmetry, skewed lookahead, strict order preservation, and MC/DC boundary tests in [TestTreemapLayout.cpp](../tests/FileCoreTests/TestTreemapLayout.cpp). | Portrait symmetry test fails (RED) against horizontal-only `subdivideStrip()`. |
| **3. Implementation** | Implement `stripAspectSum()`, `greedyStripLen()`, `evalTwoStrips()`, `layoutRowRange()`, and updated `subdivideStrip()` in [TreemapLayout.cpp](../libs/FileCore/TreemapLayout.cpp). Remove unused `avgAspect()`. | Clean `-Wall -Wextra -pedantic -Werror` build; all `TestTreemapLayout` tests pass (GREEN). |
| **4. Docs Sync** | Update [treemap_implementation_investigation.md](treemap_implementation_investigation.md) and mark this plan implemented. | `verify_relative_paths.py --strict` reports 0 errors. |
| **5. Full Gate** | Run full CTest suite, IWYU, function-length, type-conversion scripts, and ASan/UBSan sanitizers. | Zero failures, zero warnings, zero sanitizer findings. |
