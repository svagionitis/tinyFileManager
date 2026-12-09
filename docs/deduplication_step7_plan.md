# Step 7: Full Verification, Sanitizer Gate & Sign-Off — Implementation Plan

> Parent plan: [deduplication_plan.md](deduplication_plan.md) (Step 7) | Prerequisites: [deduplication_step0_baseline.md](deduplication_step0_baseline.md), [deduplication_step1_plan.md](deduplication_step1_plan.md), [deduplication_step2_plan.md](deduplication_step2_plan.md), [deduplication_step3_plan.md](deduplication_step3_plan.md), [deduplication_step4_plan.md](deduplication_step4_plan.md), [deduplication_step5_plan.md](deduplication_step5_plan.md), [deduplication_step6_plan.md](deduplication_step6_plan.md)

## 1. Objective

Execute the final repository-wide verification, sanitizer, anti-erosion, and documentation sign-off gate across all deduplication deliverables from Steps 1–6 (`libs/FileCore`, `libs/MediaCore`, `libs/FileManagerQt`, `apps/cli`, `apps/tui`, `apps/gui-qt`, `tests/*`, and `docs/*`) before marking the deduplication roadmap complete in [future_features.md](future_features.md).

---

## 2. Verification Gate Architecture

### ASCII Diagram: Multi-Axis Final Verification Gate

```text
+-------------------------------------------------------------------------------+
|                   STEP 7: FINAL VERIFICATION & SIGN-OFF GATE                  |
|                                                                               |
|  [7.1 Full Build & CTest]                                                     |
|   • Clean build with -DWARNINGS_AS_ERRORS=ON -DENABLE_HARDENING=ON            |
|   • Run 100% of CTest suite (140+ tests: Core, Scraper, Sync, Fuzz,           |
|     CliTui, and FileManagerQt with Qt6 runtime in PATH)                       |
|        |                                                                      |
|        v                                                                      |
|  [7.2 Dynamic Sanitizers & Zero-Heap Verification]                            |
|   • Windows (MSVC): -DENABLE_ASAN=ON targeted run on TestFileCore,            |
|     TestMediaCore, TestCliTui (or record host toolchain capabilities)         |
|   • Linux (Clang): ./scripts/ci_sanitize_runner.sh all (ASan, UBSan, TSan)    |
|     + SQLite3 v2->v3 upgrade test + optional native FFmpeg/GStreamer build    |
|   • Confirm ZeroHeapGuard passes (0 allocs on PerceptualHash & QualityRanker) |
|        |                                                                      |
|        v                                                                      |
|  [7.3 Static Compliance & Anti-Erosion Audit]                                 |
|   • verify_iwyu_cstdint.py --strict on all deduplication files                |
|   • verify_function_lengths.py libs apps tests (all < 30 chars)               |
|   • verify_type_conversions.py libs apps tests (MISRA 7.0.6 / STR37-C)        |
|   • verify_relative_paths.py --strict (0 errors, 0 warnings)                  |
|   • Anti-erosion git diff audit: 0 DISABLED_ tests, 0 weakened assertions,    |
|     0 Qt includes in Tier 1 / CLI / TUI, 0 std::regex on untrusted inputs     |
|        |                                                                      |
|        v                                                                      |
|  [7.4 Roadmap & Documentation Sign-Off]                                       |
|   • Promote Duplicate Finder & Library Cleanup to *Done* in                   |
|     docs/future_features.md (linking deduplication_plan.md &                  |
|     docs/protocols/catalog_schema_v3.md)                                      |
|   • Re-run verify_relative_paths.py --strict -> 0 errors                      |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Gate Decision Flow

```mermaid
flowchart TD
    START["Step 7 Gate Start"] --> B1["7.1 Full Build & 100% CTest (Core + Qt6)"]
    B1 --> SAN["7.2 Sanitizers (ASan / UBSan / TSan) & ZeroHeapGuard"]
    SAN --> STAT["7.3 Static Compliance & Anti-Erosion Audit"]
    STAT --> PASS{"All Checks Green?"}
    PASS -->|No| FIX["Fix Root Cause & Re-Verify"]
    FIX --> B1
    PASS -->|Yes| DOCS["7.4 Promote Deduplication to Done in future_features.md"]
    DOCS --> FINAL["Re-run verify_relative_paths.py --strict -> Sign-Off"]
```

---

## 3. Scope of Files Audited in Static Compliance Gate

- **Tier 1 (`libs/FileCore`):** `IFileSystem.h`, `FileTypes.h`, `LocalFileSystem.{h,cpp}`, `ContentHasher.{h,cpp}`, `ExactDuplicateFinder.{h,cpp}`
- **Tier 1 (`libs/MediaCore`):** `PerceptualHash.{h,cpp}`, `IMediaDecoder.h`, `ProcessPipe.{h,cpp}`, `BuiltinWavDecoder.{h,cpp}`, `ExternalFfmpegDecoder.{h,cpp}`, `ExternalGStreamerDecoder.{h,cpp}`, `NativeFfmpegDecoder.{h,cpp}`, `NativeGStreamerDecoder.{h,cpp}`, `MediaFingerprinter.{h,cpp}`, `ICatalogStore.h`, `SqliteCatalogStore.{h,cpp}`, `MemoryCatalogStore.{h,cpp}`, `MediaDuplicateFinder.{h,cpp}`
- **Tier 2 (`libs/FileManagerQt`):** `DuplicateTreeModel.{h,cpp}`, `FileManagerController.{h,cpp}`
- **Tier 3 (`apps/cli`, `apps/tui`, `apps/gui-qt`):** `CliTypes.h`, `CliParser.cpp`, `CliApp.{h,cpp}`, `TuiTypes.h`, `TuiState.cpp`, `TuiRenderer.cpp`, `TuiApp.{h,cpp}`, `MainWindow.{h,cpp}`
- **Tests:** `TestLocalFileSystem.cpp`, `TestContentHasher.cpp`, `TestExactDuplicateFinder.cpp`, `TestPerceptualHashZeroHeap.cpp`, `TestMediaFingerprinter.cpp`, `TestCatalogStore.cpp`, `TestMediaDuplicateFinder.cpp`, `TestCliParser.cpp`, `TestCliApp.cpp`, `TestTuiApp.cpp`, `TestFileManagerQt.cpp`
- **Docs:** `docs/deduplication_plan.md`, `docs/deduplication_step0_baseline.md`..`deduplication_step7_plan.md`, `docs/protocols/catalog_schema_v3.md`, `docs/future_features.md`

---

## 4. Verifiable Execution Steps (`Step -> verify: [check]`)

| Substep | Action | Command / Check | Pass Criterion |
| :--- | :--- | :--- | :--- |
| **7.1 Full Build & CTest** | Rebuild all targets (`RelWithDebInfo`, `-DWARNINGS_AS_ERRORS=ON`, `-DENABLE_HARDENING=ON`) and execute the full CTest suite (including `TestFileManagerQt` with `Qt6_DIR` runtime `bin` in `PATH`). | `cmake --build build --config RelWithDebInfo --parallel`<br>`ctest --test-dir build -C RelWithDebInfo --output-on-failure` | Exit code `0`; 0 compiler warnings; 100% of CTest targets pass (`140/140`). |
| **7.2 Sanitizer Gate** | Run available sanitizers on the current host: on Linux run `./scripts/ci_sanitize_runner.sh all` (ASan/UBSan/TSan); on Windows run MSVC ASan (`build-asan`, `-DENABLE_ASAN=ON -DTFM_ENABLE_QT=OFF`) on `TestFileCore`, `TestMediaCore`, `TestCliTui`, and `TestFuzzRegression`. | `cmake -B build-asan ... -DENABLE_ASAN=ON` & `ctest --test-dir build-asan -C RelWithDebInfo --output-on-failure` (or `./scripts/ci_sanitize_runner.sh all` on Linux) | Zero ASan/UBSan/TSan findings; 100% test pass. |
| **7.3 Static Compliance & Anti-Erosion Audit** | Run all 4 static compliance scripts across the full repository and audit deduplication files for zero `DISABLED_` tests, zero `std::regex`, and zero Qt includes in Tier 1 / CLI / TUI. | `python .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files <all dedup files> --strict`<br>`python scripts/verify_function_lengths.py libs apps tests`<br>`python scripts/verify_type_conversions.py libs apps tests`<br>`python .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict` | All 4 scripts exit `0` with 0 errors and 0 warnings; zero test erosion or layer violations. |
| **7.4 Documentation & Roadmap Sign-Off** | Promote **Exact File & Perceptual Media Deduplication** from the backlog in `docs/future_features.md` to a completed `*Done*` section referencing [deduplication_plan.md](deduplication_plan.md) and [catalog_schema_v3.md](protocols/catalog_schema_v3.md), then re-run `verify_relative_paths.py --strict`. | `python .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict` | Exit code `0`; `docs/future_features.md` and `docs/deduplication_plan.md` reflect completed status cleanly. |
