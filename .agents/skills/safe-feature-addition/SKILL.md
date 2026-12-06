---
name: safe-feature-addition
description: >-
  Use this skill when designing and implementing a new feature or extending an existing subsystem so new functionality is delivered additively with characterization tests, strong domain seams, and full regression verification without breaking existing behavior.
---

# Safe Feature Addition (Zero-Regression Feature Delivery)

This skill defines a disciplined workflow for adding new features or extending existing subsystems across `libs/*`, `tests/*`, and `apps/*` without introducing regressions in existing APIs, wire protocols, real-time loops, or UI bindings.

It enforces [regression-prevention.md](../../rules/regression-prevention.md), [domain-modeling.md](../../rules/domain-modeling.md), [architecture.md](../../rules/architecture.md), and [compliance.md](../../rules/compliance.md).

---

## 1. Safe Feature Delivery Architecture

### ASCII Diagram: Additive Feature Lifecycle

```
+-------------------------------------------------------------------------------+
|                     SAFE FEATURE ADDITION LIFECYCLE                           |
|                                                                               |
|   1. Contract & Boundary Audit                                                |
|      • Identify existing public APIs, defaults, wire specs, Core/Qt boundary  |
|      • Confirm green baseline (`ctest --test-dir build --output-on-failure`)  |
|         │                                                                     |
|         ▼                                                                     |
|   2. Characterization Lock (Before Touching Shared Code)                      |
|      • Add tests locking existing behavior at every integration point         |
|         │                                                                     |
|         ▼                                                                     |
|   3. Additive, Seam-First Design                                              |
|      • Model domain nouns as strong C++17 value objects (no raw primitives)   |
|      • Isolate I/O behind interfaces (ITransport, ISensor) for mockability    |
|      • Preserve legacy defaults when feature is disabled / unconfigured       |
|         │                                                                     |
|         ▼                                                                     |
|   4. Incremental Implementation + Companion Test Matrix                       |
|      • Unit (happy + boundary + negative)                                     |
|      • End-to-End / Integration (proving existing workflows stay intact)      |
|      • Zero-Heap (`Test*ZeroHeap.cpp`) & Concurrency (`Test*Concurrency.cpp`) |
|         │                                                                     |
|         ▼                                                                     |
|   5. Full Regression & Dual-Axis Review Gate                                  |
|      • Run `regression-prevention` gate + `code-review`                       |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Feature Integration Flow

```mermaid
flowchart TD
    F1["1. Contract and Boundary Audit"] --> F2["2. Lock Existing Behavior with Characterization Tests"]
    F2 --> F3["3. Design Additive Seams and Value Objects"]
    F3 --> F4["4. Implement Core Logic with Zero Qt Leakage"]
    F4 --> F5["5. Add Unit, Negative, Integration, and 0-Heap/MT Tests"]
    F5 --> F6["6. Run Full Regression Gate and Dual-Axis Code Review"]
    F6 --> OK{"Baseline and New Tests 100% Green?"}
    OK -->|No| FIX["Resolve Regression or Spec Gap"]
    FIX --> F6
    OK -->|Yes| DONE["Feature Ready for Delivery"]
```

---

## 2. Step-by-Step Procedure

### Step 1 — Contract & Boundary Audit
Before writing code:
1. **Verify Architecture Placement:**
   - Core logic belongs in `libs/<Module>` with **zero Qt dependencies** (`#include <Q...>` forbidden).
   - Qt/UI adapters belong in companion `libs/<Module>Qt` or `apps/`.
2. **Audit Existing Contracts:**
   - List every existing header, struct, enum, config default, and wire format touched by the feature.
   - Confirm that existing callers compile and behave identically without mandatory call-site changes (unless an explicit breaking change was requested).
3. **Confirm Green Baseline:**
   ```bash
   cmake --build build --parallel
   ctest --test-dir build --output-on-failure
   ```

### Step 2 — Lock Existing Behavior with Characterization Tests
If the new feature extends an existing class, state machine, parser, or worker:
1. Check whether existing tests in `tests/` already cover the current behavior of that integration point.
2. If coverage is sparse, add **characterization tests first** (before modifying production code) that assert current defaults, outputs, and error handling.
3. Confirm those characterization tests pass on the unmodified codebase.

### Step 3 — Additive, Seam-First Design
Design the feature so it cannot destabilize existing execution paths:
1. **Strong Domain Types:** Follow [domain-modeling](../domain-modeling/SKILL.md) — wrap new parameters, limits, angles, speeds, and config options in `explicit` value objects that reject illegal states at construction.
2. **Additive Extension Over Mutation:**
   - Prefer new overloads, new strategy implementations, or explicit configuration fields whose default value preserves legacy behavior.
   - When adding a new `enum class` value, audit every `switch` across the codebase so no unhandled case or unintended `default:` branch alters existing behavior.
3. **Diagnostic & Mock Seams:**
   - Decouple pure logic/parsing from hardware I/O using abstract interfaces (`ITransport`, synthetic generators, raw buffer spans) so every path is testable without physical hardware.
4. **Real-Time & Safety Guarantees:**
   - Any new code on `noexcept` network, parsing, or frame-processing loops must perform **zero dynamic heap allocations** (CERT ERR55-CPP).

### Step 4 — Implement with a Complete Companion Test Matrix
Add hardware-free tests in `tests/` (and register them in `tests/CMakeLists.txt`) covering all four dimensions:

| Test Dimension | Purpose | Repository Pattern |
| :--- | :--- | :--- |
| **Unit & Boundary** | Happy paths, min/max limits, zero/empty inputs, precision clamps | `tests/Test<Feature>.cpp` |
| **Negative / Fault** | Corrupted frames, invalid configs, disconnected transport, out-of-range values | Explicit error/rejection assertions |
| **Non-Regression / End-to-End** | Existing pipelines continue working identically with feature disabled and enabled | `tests/Test<Module>EndToEnd.cpp` |
| **Zero-Heap & Concurrency** | Required whenever touching `noexcept` fast paths or multi-threaded workers | `tests/Test<Module>ZeroHeap.cpp`, `tests/Test<Module>Concurrency.cpp` |

### Step 5 — Execute Full Regression & Compliance Gate
Complete the feature by running the full verification pipeline from [regression-prevention](../regression-prevention/SKILL.md):
1. **Build with warnings as errors & run full CTest suite:**
   ```bash
   cmake --build build --parallel
   ctest --test-dir build --output-on-failure
   ```
2. **Run static verification scripts on all added and modified files:**
   ```bash
   python3 scripts/verify_iwyu_cstdint.py --files <new_and_changed_files>
   python3 scripts/verify_type_conversions.py
   python3 scripts/verify_function_lengths.py
   python3 scripts/verify_relative_doc_paths.py
   ```
3. **Run sanitizers if touching memory, parsing, math, or threads:**
   ```bash
   ./scripts/ci_sanitize_runner.sh all
   ```
4. **Run Dual-Axis Code Review:**
   - Execute [code-review](../code-review/SKILL.md) against `git diff` to verify standards compliance, zero test erosion, and specification integrity.
