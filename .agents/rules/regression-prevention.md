---
trigger: always_on
---

# Regression Prevention Standard (Bug Fixes & New Features)

This rule mandates strict regression prevention across the **entire codebase** (`libs/*`, `tests/*`, `apps/*`, and any future libraries) whenever **fixing a bug**, **refactoring shared code**, or **adding a new feature**.

---

## 1. Core Regression-Prevention Invariants

1. **Green Baseline & Blast-Radius Audit Before Editing:**
   - Before modifying production code, identify all callers, dependent libraries, shared interfaces, wire formats, and existing test targets affected by the change.
   - Verify the existing baseline builds and passes (`ctest --test-dir build --output-on-failure`) before introducing changes so pre-existing failures are never conflated with new regressions.

2. **Permanent Regression Lock for Every Bug Fix:**
   - Follow strict TDD ([testing.md](testing.md)): write a deterministic failing test (RED) reproducing the exact bug before patching production code.
   - Cover both the **exact defect** and **adjacent boundary conditions** (off-by-one limits, empty/max payloads, disconnected states, fragmented streams, concurrency edge cases) so the bug class cannot resurface.
   - Reference the regression workflow in [regression-prevention](../skills/regression-prevention/SKILL.md) and [tdd-bug-fixing](../skills/tdd-bug-fixing/SKILL.md).

3. **Backward-Compatible, Additive Feature Design:**
   - Preserve existing public APIs, default configuration values, wire/protocol formats, and state-machine transitions unless an explicit breaking change is requested.
   - Prefer **additive extensions** (new overloads, new strategy/interface implementations, explicit opt-in configuration value objects) over mutating existing default behavior.
   - Add **characterization tests** locking in current behavior *before* modifying shared code paths to accommodate a new feature.
   - Follow [safe-feature-addition](../skills/safe-feature-addition/SKILL.md) for all new capabilities.

4. **Strict Prohibition of Test Erosion:**
   - Never delete, comment out, disable (`DISABLED_`), or weaken assertions/tolerances in existing tests to make a bug fix or new feature pass.
   - If an existing test genuinely conflicts with an explicitly requested behavioral change, document the contract change and obtain user confirmation before updating the test.

5. **Full-Suite & Multi-Axis Verification Gate (No Partial Sign-Off):**
   - Passing only the newly added unit test is **never sufficient**.
   - Before completing any bug fix or feature:
     - Run the **full** CTest suite (`ctest --test-dir build --output-on-failure`) with zero failures.
     - Confirm zero compiler warnings under `-Wall -Wextra -pedantic -Werror` (and `/W4` on MSVC).
     - Run relevant repository verification scripts (`scripts/verify_iwyu_cstdint.py`, `scripts/verify_type_conversions.py`, `scripts/verify_function_lengths.py`, `scripts/verify_relative_doc_paths.py`).
     - Run sanitizers (`./scripts/ci_sanitize_runner.sh`) when modifying memory management, parsing, `noexcept` fast paths, or multi-threaded code.

---

## 2. Regression-Prevention Architecture

### ASCII Diagram: Dual-Track Regression Guard

```
+-------------------------------------------------------------------------------+
|                      REGRESSION PREVENTION LIFECYCLE                          |
|                                                                               |
|   Incoming Change (Bug Fix OR New Feature)                                    |
|         │                                                                     |
|         ▼                                                                     |
|   [1. Baseline & Blast Radius]                                                |
|       • Map callers, headers, wire contracts, dependent libs                  |
|       • Confirm green baseline via full CTest run                             |
|         │                                                                     |
|         ├──────────────────────────────┐                                      |
|         ▼                              ▼                                      |
|   [Track A: Bug Fix]            [Track B: New Feature]                        |
|   • Write RED reproducer        • Add characterization tests for legacy path  |
|   • Add boundary sibling tests  • Design additive, backward-compatible seam   |
|   • Implement minimal fix       • Add unit, negative, integration, 0-heap/MT  |
|         │                              │                                      |
|         └──────────────┬───────────────┘                                      |
|                        ▼                                                      |
|   [2. Anti-Erosion & Diff Audit]                                              |
|       • Zero disabled/weakened tests in git diff                              |
|       • Existing defaults, APIs, and wire formats preserved                   |
|                        │                                                      |
|                        ▼                                                      |
|   [3. Full Verification Gate]                                                 |
|       • Full CTest suite (100% pass, 0 warnings)                              |
|       • Static compliance scripts & Sanitizers (ASan/TSan/UBSan)              |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Regression Guard Decision Flow

```mermaid
flowchart TD
    START["Change Request: Bug Fix or New Feature"] --> BASE["1. Baseline and Blast-Radius Audit"]
    BASE --> TYPE{"Change Type"}

    TYPE -->|Bug Fix| BUG1["Write RED Reproducer and Boundary Tests"]
    BUG1 --> BUG2["Implement Minimal Compliant Fix"]
    BUG2 --> AUDIT

    TYPE -->|New Feature| FEAT1["Lock Existing Behavior with Characterization Tests"]
    FEAT1 --> FEAT2["Implement Additive Seam and Companion Test Suite"]
    FEAT2 --> AUDIT

    AUDIT["2. Anti-Erosion and Compatibility Diff Audit"] --> GATE["3. Full CTest, Static Scripts, and Sanitizers"]
    GATE --> PASS{"All Gates Green?"}
    PASS -->|No| FIX["Diagnose and Fix Before Completion"]
    FIX --> GATE
    PASS -->|Yes| DONE["Safe to Complete"]
```

---

## 3. Mandatory Coverage Matrix by Change Risk

| Risk Area Touched | Required Regression Coverage | Verification Command |
| :--- | :--- | :--- |
| **Any Bug Fix** | Targeted RED-then-GREEN test + adjacent boundary cases | `ctest --test-dir build --output-on-failure` |
| **Public API / Config / Defaults** | Characterization tests proving legacy callers and defaults behave identically | Full `ctest` + `git diff` API audit |
| **Wire Protocols & Schemas (MQTT Sync, NFO XML, Scraper JSON)** | Byte-exact framing, fragmentation, XML/JSON round-trip, and malformed-input tests | Full `ctest` + `MockTransport` / `MockHttpClient` replay |
| **Real-Time / `noexcept` Fast Paths** | Zero-heap allocation tests (e.g., `Test*ZeroHeap.cpp`, CERT ERR55-CPP) | Full `ctest` + `./scripts/ci_sanitize_runner.sh asan` |
| **Multi-Threaded / Worker Pool Code** | Concurrency stress tests (e.g., `Test*Concurrency.cpp`) | `./scripts/ci_sanitize_runner.sh tsan` |
| **File Operations / Renamer / Sync Conflicts** | Atomic move safety, path traversal rejection, conflict resolution tests | Full `ctest` + `./scripts/ci_sanitize_runner.sh ubsan` |

---

## 4. Pre-Completion Regression Checklist

Before marking any bug fix or feature complete, verify:
- [ ] Blast radius (callers, headers, dependent libraries) was audited before editing.
- [ ] For bug fixes: a permanent regression test reproduces the defect and passes after the fix.
- [ ] For new features: existing default behavior is preserved and verified by characterization/integration tests.
- [ ] Zero existing tests were deleted, disabled, or had assertions weakened.
- [ ] The **entire** CTest suite passes with zero warnings and zero failures.
- [ ] Static verification scripts and applicable sanitizers pass cleanly.
