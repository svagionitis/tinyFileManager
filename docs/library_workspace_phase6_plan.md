# Phase 6 Implementation Plan: Full Compliance & Verification Gate (`LibraryWorkspace`)

Parent plan: [library_workspace_plan.md](library_workspace_plan.md)  
Previous phase: [library_workspace_phase5_plan.md](library_workspace_phase5_plan.md)

## Objective

Execute the final multi-axis verification gate across all layers touched in Phases 1–5 (`libs/MediaCore`, `libs/FileManagerQt`, `apps/cli`, `apps/tui`, `apps/gui-qt`, `tests/`, and `docs/`) to prove zero regressions, zero memory/UB faults, zero test erosion, and 100% compliance with MISRA C++:2023, SEI CERT C++, IWYU, and zero-Qt Tier 1 invariants.

---

## 1. Multi-Axis Verification Pipeline

### ASCII Verification Gate

```
+-------------------------------------------------------------------------------+
|                 PHASE 6 FULL COMPLIANCE & VERIFICATION GATE                   |
|                                                                               |
|  [Gate 1: Dual Build Matrix (-Werror + Hardening)]                            |
|     ├─ Zero-Qt build (-DTFM_ENABLE_QT=OFF): FileCore, MediaCore, Cli, Tui     |
|     └─ Qt6 build (-DTFM_ENABLE_QT=ON): + FileManagerQt, tfm-gui, Qt tests     |
|                                  │                                            |
|                                  ▼                                            |
|  [Gate 2: Full CTest Suite (257/257, 0 Failures)]                             |
|     ├─ TestMediaCore (incl. 6 TestLibraryWorkspace edge-case tests)           |
|     ├─ TestCliTui (incl. 5 TestCliParser, 6 TestCliApp, 10 TestTuiApp)        |
|     └─ TestFileManagerQt (13/13 offscreen Qt tests)                           |
|                                  │                                            |
|                                  ▼                                            |
|  [Gate 3: Dynamic Sanitizers (ASan + LSan + UBSan + TSan*)]                   |
|     └─ TestLibraryWorkspace, TestCliParser, TestCliApp, TestTuiApp            |
|                                  │                                            |
|                                  ▼                                            |
|  [Gate 4: Static Compliance & Anti-Erosion Diff Audit]                        |
|     ├─ verify_iwyu_cstdint.py --strict                                        |
|     ├─ verify_function_lengths.py (< 30 chars)                                |
|     ├─ verify_type_conversions.py (INT31-C / STR37-C)                         |
|     ├─ verify_relative_paths.py --strict (all Markdown docs)                  |
|     └─ git diff audit (0 deleted/disabled/weakened tests, 0 leftover builds)  |
+-------------------------------------------------------------------------------+
```

### Mermaid Verification Flow

```mermaid
flowchart TD
    G1["Gate 1: Dual Build Matrix<br/>(Zero-Qt &amp; Qt6, -Werror, Hardening)"] --> G2["Gate 2: Full CTest Suite<br/>(257/257 tests, 0 failures)"]
    G2 --> G3["Gate 3: Dynamic Sanitizers<br/>(ASan + LSan + UBSan + TSan*)"]
    G3 --> G4["Gate 4: Static Compliance Scripts<br/>(IWYU, Lengths, Conversions, Docs)"]
    G4 --> G5["Gate 5: Anti-Erosion &amp; Hygiene Audit<br/>(Zero weakened tests, clean workspace)"]
    G5 --> PASS["Sign-Off Ready"]
```

---

## 2. Step-by-Step Verification Checklist

### Step 6.1 — Dual Build Matrix & Zero-Qt Enforcement
- Build **Zero-Qt** configuration (`-DTFM_ENABLE_QT=OFF -DWARNINGS_AS_ERRORS=ON -DENABLE_HARDENING=ON`) and verify `FileCore`, `MediaCore`, `ScraperCore`, `SyncCore`, `CliCore`, `TuiCore`, `tfm-cli`, and `tfm-tui` compile with zero warnings and `enforce_zero_qt`.
- Build **Qt6** configuration (`-DTFM_ENABLE_QT=ON -DWARNINGS_AS_ERRORS=ON -DENABLE_HARDENING=ON`) and verify `FileManagerQt`, `GuiQtCore`, `tfm-gui`, and `TestFileManagerQt` compile with zero warnings.
- **Verify:** Exit code `0`, `0` compiler warnings across both configurations.

### Step 6.2 — Full CTest Regression Run
- Run `QT_QPA_PLATFORM=offscreen ctest --test-dir <qt-build> --output-on-failure -j4`.
- Confirm all 257 tests pass:
  - `TestMediaCore` (including all 6 tests in [TestLibraryWorkspace.cpp](../tests/MediaCoreTests/TestLibraryWorkspace.cpp))
  - `TestCliTui` (`5` `TestCliParser`, `6` `TestCliApp`, `2` `TestVirtualScreen`, `10` `TestTuiApp`)
  - `TestFileManagerQt` (`13/13` Qt adapter & `MainWindow` tests in [TestFileManagerQt.cpp](../tests/FileManagerQtTests/TestFileManagerQt.cpp))
  - `TestFileCore`, `TestScraperCore`, `TestSyncCore`, `TestPhase0Smoke`, `TestFuzzRegression`.
- **Verify:** `100% tests passed, 0 tests failed out of 257`.

### Step 6.3 — Dynamic Sanitizers (ASan + LSan + UBSan + TSan)
- Build with `-DENABLE_ASAN=ON -DENABLE_UBSAN=ON -DWARNINGS_AS_ERRORS=ON -DTFM_ENABLE_QT=OFF`.
- Run with `ASAN_OPTIONS="detect_leaks=1:halt_on_error=1"` and `UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1"` against:
  - `TestMediaCore --gtest_filter="TestLibraryWorkspace.*"`
  - `TestCliTui` (all 23 CLI & TUI tests)
- Where kernel ASLR permits (or under Clang/CI runner `./scripts/ci_sanitize_runner.sh tsan`), run ThreadSanitizer on `TestLibraryWorkspace.*` and `TestTuiApp.*` to verify lock-free notifier dispatch and worker teardown.
- **Verify:** `0` leaks, `0` memory errors, `0` undefined behavior reports.

### Step 6.4 — Static Compliance Scripts
Run all four repository compliance verifiers:
```bash
python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files \
    libs/MediaCore/LibraryWorkspace.h libs/MediaCore/LibraryWorkspace.cpp \
    libs/FileManagerQt/FileManagerController.h libs/FileManagerQt/FileManagerController.cpp \
    apps/tui/TuiTypes.h apps/tui/TuiState.cpp apps/tui/TuiRenderer.cpp \
    apps/tui/TuiApp.h apps/tui/TuiApp.cpp apps/tui/main.cpp \
    apps/cli/CliTypes.h apps/cli/CliParser.cpp apps/cli/CliApp.h apps/cli/CliApp.cpp \
    tests/MediaCoreTests/TestLibraryWorkspace.cpp \
    tests/FileManagerQtTests/TestFileManagerQt.cpp \
    tests/CliTuiTests/TestCliParser.cpp tests/CliTuiTests/TestCliApp.cpp \
    tests/CliTuiTests/TestTuiApp.cpp --strict
python3 scripts/verify_function_lengths.py libs/MediaCore libs/FileManagerQt apps/cli apps/tui tests
python3 scripts/verify_type_conversions.py libs/MediaCore libs/FileManagerQt apps/cli apps/tui tests
python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict
```
- **Verify:** `0` errors and `0` warnings across every script.

### Step 6.5 — Anti-Erosion & Workspace Hygiene Audit
- Inspect `git diff tests/` to confirm zero existing tests were deleted, disabled (`DISABLED_`), or had assertions weakened.
- Confirm `grep -rn "TuiWorkspace" apps/ libs/ tests/` returns zero hits.
- Confirm no temporary build directories (`build-*`) remain untracked in `git status`.
- **Verify:** Clean diff, zero test erosion, zero orphaned files.

---

## 3. Final Exit Criteria (Completed)

- [x] Dual build matrix (Zero-Qt `256/256` + Qt6 `257/257`) compiles with zero warnings under `-Werror` and hardening flags.
- [x] Full CTest suite passes `100%` (`257/257`).
- [x] ASan + LSan + UBSan pass with `0` leaks and `0` errors across `TestLibraryWorkspace` (`6/6`) and `TestCliTui` (`23/23`).
- [x] All four static compliance scripts pass with `0` errors (`19` touched C++ files, `101` Markdown docs).
- [x] Anti-erosion and workspace hygiene audit passes cleanly (`0` `TuiWorkspace` orphans, `0` weakened tests, `0` leftover temp build dirs).
