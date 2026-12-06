---
name: regression-prevention
description: >-
  Use this skill when fixing bugs, refactoring shared code, or preparing to finish a change to perform blast-radius analysis, lock in permanent regression and characterization tests, audit against test erosion, and run the full verification gate across all codebase libraries.
---

# Regression Prevention Runbook

This skill provides a repeatable, step-by-step runbook to prevent functional, protocol, concurrency, and performance regressions across all current and future libraries (`libs/*`, `tests/*`, `apps/*`).

It operationalizes [regression-prevention.md](../../rules/regression-prevention.md) and pairs with [diagnosing-bugs](../diagnosing-bugs/SKILL.md), [tdd-bug-fixing](../tdd-bug-fixing/SKILL.md), [safe-feature-addition](../safe-feature-addition/SKILL.md), and [code-review](../code-review/SKILL.md).

---

## 1. Regression Prevention Workflow

### ASCII Diagram: End-to-End Regression Guard

```
+-------------------------------------------------------------------------------+
|                       REGRESSION PREVENTION RUNBOOK                           |
|                                                                               |
|   Step 1: Baseline & Blast-Radius Map                                         |
|       • Locate all callers, dependent targets, headers, and tests             |
|       • Confirm baseline CTest status before editing                          |
|         │                                                                     |
|         ▼                                                                     |
|   Step 2: Risk Classification                                                 |
|       • Wire/Protocol | Real-Time 0-Heap | Concurrency | State/Math | API     |
|         │                                                                     |
|         ▼                                                                     |
|   Step 3: Lock Behavior Before/During Change                                  |
|       • Bug Fix: RED reproducer + boundary sibling tests                      |
|       • Refactor/Extension: Characterization tests of existing contracts      |
|         │                                                                     |
|         ▼                                                                     |
|   Step 4: Anti-Erosion & Compatibility Diff Audit                             |
|       • Inspect `git diff` for weakened assertions or unintended API drift    |
|         │                                                                     |
|         ▼                                                                     |
|   Step 5: Full Regression Verification Gate                                   |
|       • Build (-Werror) -> Full CTest -> Static Scripts -> Sanitizers         |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Regression Gate Pipeline

```mermaid
flowchart TD
    S1["Step 1: Baseline and Blast-Radius Map"] --> S2["Step 2: Classify Risk Profile"]
    S2 --> S3["Step 3: Add Regression or Characterization Tests"]
    S3 --> S4["Step 4: Anti-Erosion and Compatibility Diff Audit"]
    S4 --> S5["Step 5: Full CTest, Static Scripts, and Sanitizers"]
    S5 --> CHECK{"Zero Regressions and Zero Warnings?"}
    CHECK -->|No| FIX["Isolate Regression and Resolve"]
    FIX --> S5
    CHECK -->|Yes| PASS["Ready for Code Review and Commit"]
```

---

## 2. Step-by-Step Procedure

### Step 1 — Capture Baseline & Map Blast Radius
Before editing any production file:
1. Search for all references to the symbols, headers, structs, or wire constants you plan to modify:
   - Identify direct callers inside the same library (`libs/<Module>`).
   - Identify downstream consumers in other libraries (e.g., `libs/*Qt`, `apps/*`, `tests/*`).
   - Check `CMakeLists.txt` dependencies to see which targets link the modified library.
2. Verify the current build and test baseline so pre-existing issues are distinguished from new regressions:
   ```bash
   cmake --build build --parallel
   ctest --test-dir build --output-on-failure
   ```

### Step 2 — Classify the Change Risk Profile
Determine which invariant categories your change touches and select the corresponding regression guards:

| Risk Category | Examples in Repository | Required Regression Guards |
| :--- | :--- | :--- |
| **Wire / Protocol & Schemas** | `libs/SyncCore`, `libs/MediaCore` (NFO), `libs/ScraperCore` (JSON) | Byte-for-byte MQTT serialization, fragmented streams via `MockTransport`, XML/JSON round-trip and malformed input rejection |
| **Fast / `noexcept` Paths** | MQTT packet framing, file classifier, path token scanner | Zero-heap allocation tests (`Test*ZeroHeap.cpp`), CERT ERR55-CPP verification |
| **Concurrency / Worker Pools** | Task scheduler, scraper rate limiter, MQTT sync worker | Stress tests (`Test*Concurrency.cpp`) + ThreadSanitizer (`tsan`) |
| **Filesystem / Renamer / Sync** | `libs/FileCore`, `libs/SyncCore` | Path traversal rejection, atomic sidecar moves, dry-run immutability, deterministic conflict resolution |
| **Public API / Defaults / UI** | Headers in `libs/*`, config models, Qt bindings | Characterization tests preserving default values and legacy call signatures |

### Step 3 — Lock In Regression & Characterization Tests
1. **When fixing a bug:**
   - Execute [tdd-bug-fixing](../tdd-bug-fixing/SKILL.md): write the failing test first and verify it fails for the exact root cause.
   - Add **boundary sibling tests** in the same test suite (e.g., if fixing an off-by-one at buffer end, also test empty buffer, exact capacity, capacity + 1, and split delivery).
2. **When refactoring or modifying shared logic:**
   - Write **characterization tests** capturing current observable outputs, error codes, and edge-case behavior *before* changing the implementation.
   - Keep characterization tests passing throughout every incremental edit.

### Step 4 — Anti-Erosion & Compatibility Diff Audit
Inspect your working diff before running final gates:
```bash
git diff -- tests/
git diff -- libs/
```
Verify:
- [ ] No existing test was deleted, commented out, or prefixed with `DISABLED_`.
- [ ] No assertion tolerance (`EXPECT_NEAR`, timeout, retry count) was loosened to mask instability.
- [ ] Default constructor values, enum wire values, and public signatures remain backward-compatible unless explicitly requested.
- [ ] Core isolation holds: zero `#include <Q...>` leaked into any non-Qt library.

### Step 5 — Execute the Full Regression Verification Gate
Run the complete verification sequence (never sign off on a single filtered test alone):

1. **Full Build & Complete CTest Suite:**
   ```bash
   cmake --build build --parallel
   ctest --test-dir build --output-on-failure
   ```
2. **Static Compliance & Documentation Checks (on all modified files):**
   ```bash
   python3 scripts/verify_iwyu_cstdint.py --files <changed_cpp_and_h_files>
   python3 scripts/verify_type_conversions.py
   python3 scripts/verify_function_lengths.py
   python3 scripts/verify_relative_doc_paths.py
   ```
3. **Sanitizer Verification (required for memory, parsing, math, or concurrency changes):**
   ```bash
   ./scripts/ci_sanitize_runner.sh asan
   ./scripts/ci_sanitize_runner.sh tsan
   ./scripts/ci_sanitize_runner.sh ubsan
   ```
4. **Final Review Handoff:**
   - Run [code-review](../code-review/SKILL.md) on the final diff to confirm dual-axis standards and specification compliance.
