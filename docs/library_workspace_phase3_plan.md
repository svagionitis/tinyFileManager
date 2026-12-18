# Phase 3 Implementation Plan: Repoint `tfm-tui` to `LibraryWorkspace` & Remove `TuiWorkspace`

Parent plan: [library_workspace_plan.md](library_workspace_plan.md)  
Previous phase: [library_workspace_phase2_plan.md](library_workspace_phase2_plan.md)

## Objective

Switch `apps/tui` (`TuiCore` and `tfm-tui`) and [TestTuiApp.cpp](../tests/CliTuiTests/TestTuiApp.cpp) from `tfm::tui::TuiWorkspace` to the shared Tier 1 [LibraryWorkspace.h](../libs/MediaCore/LibraryWorkspace.h) in `libs/MediaCore`, relocate TUI-specific source row formatting into Tier 3, and delete the superseded `apps/tui/TuiWorkspace.{h,cpp}` files with zero regressions.

---

## 1. Architecture Delta (Tier 3 Presentation vs. Tier 1 Core)

### ASCII Before & After

```
BEFORE (Phase 1):
  apps/tui (TuiCore)
    ├─ TuiApp / TuiState / TuiRenderer
    └─ TuiWorkspace  <-- duplicated MediaCore/FileManagerController orchestration

AFTER (Phase 3):
  apps/tui (TuiCore)                        libs/MediaCore (Tier 1)
    ├─ TuiApp (+ formatSourceLines helper) ──► LibraryWorkspace
    ├─ TuiState / TuiRenderer                    ├─ DataSourceRegistry & ModuleConfigStore
    └─ main.cpp ──────────────────────────────►  ├─ SqliteCatalogStore / CatalogSnapshotCodec
                                                 ├─ FileScanner + MediaLibraryIndexer
                                                 └─ DiskUsageTree + ExactDuplicateFinder
```

### Mermaid Wiring Flow

```mermaid
flowchart LR
    MAIN["apps/tui/main.cpp"] -->|"owns"| LW["libs/MediaCore :: LibraryWorkspace"]
    MAIN -->|"passes non-owning ptr"| APP["apps/tui/TuiApp"]
    APP -->|"formatSourceLines() in Tier 3"| RENDER["apps/tui/TuiRenderer"]
    APP -->|"drainCompleted() on 50ms tick"| LW
    APP -->|"add/remove/toggle/scan/dups/drill"| LW
```

---

## 2. File-by-File Changes

| File | Change | Invariant Preserved |
| :--- | :--- | :--- |
| [apps/tui/TuiApp.h](../apps/tui/TuiApp.h) | Forward-declare `tfm::media::LibraryWorkspace`; replace `TuiWorkspace*` parameter and member with `tfm::media::LibraryWorkspace*`. | Existing `TuiApp(ITerminal&, TuiState)` constructor remains unchanged. |
| [apps/tui/TuiApp.cpp](../apps/tui/TuiApp.cpp) | Replace `#include "TuiWorkspace.h"` with `#include "LibraryWorkspace.h"`; move `sourceKindTag()` and `formatSourceLines(const std::vector<tfm::media::ManagedDataSource>&)` into anonymous namespace; qualify `tfm::media::WorkspaceDrainResult`. | Tier 1 `LibraryWorkspace` stays free of VT100/TUI formatting strings. |
| [apps/tui/main.cpp](../apps/tui/main.cpp) | Instantiate `tfm::media::LibraryWorkspace` with `LocalFileSystem` and `PlatformPaths::configDir()`, load persisted catalog, register CLI positional args, and pass `&workspace` to `TuiApp`. | Zero Qt (`enforce_zero_qt(tfm-tui)`). |
| [apps/tui/CMakeLists.txt](../apps/tui/CMakeLists.txt) | Remove `TuiWorkspace.h` and `TuiWorkspace.cpp` from `TuiCore`. | `TuiCore` already links `MediaCore` publicly; zero new CMake deps. |
| `apps/tui/TuiWorkspace.{h,cpp}` | Delete both superseded files (`-888` lines of duplicated code). | Single source of truth in `libs/MediaCore`. |
| [tests/CliTuiTests/TestTuiApp.cpp](../tests/CliTuiTests/TestTuiApp.cpp) | Replace `#include "TuiWorkspace.h"` with `#include "LibraryWorkspace.h"` and swap `tfm::tui::TuiWorkspace` -> `tfm::media::LibraryWorkspace` (6 call sites). | Zero assertions removed or weakened across all 10 `TestTuiApp` tests. |

---

## 3. Step-by-Step Verification Checklist

### Step 3.1 — Repoint Headers & Sources
- Update [TuiApp.h](../apps/tui/TuiApp.h), [TuiApp.cpp](../apps/tui/TuiApp.cpp), [main.cpp](../apps/tui/main.cpp), and [apps/tui/CMakeLists.txt](../apps/tui/CMakeLists.txt).
- Delete `apps/tui/TuiWorkspace.h` and `apps/tui/TuiWorkspace.cpp`.
- **Verify:** `grep -rn "TuiWorkspace" apps/ libs/ tests/` returns zero hits.

### Step 3.2 — Repoint TUI Tests (Anti-Erosion Audit)
- Update [TestTuiApp.cpp](../tests/CliTuiTests/TestTuiApp.cpp) namespace/include only.
- **Verify:** All 10 tests in `TestTuiApp` (5 legacy + 5 multi-source/edge-case tests) pass unchanged.

### Step 3.3 — Full Build, Sanitizer & Static Audit Gate
- Build all zero-Qt targets with `-DWARNINGS_AS_ERRORS=ON -DENABLE_HARDENING=ON`.
- Run full CTest suite (`254/254`), ASan + LSan + UBSan on `TestTuiApp.*` (`10/10`), and static audits (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`).
- **Verify:** Zero warnings, zero leaks, zero broken relative links in `docs/`.

---

## 4. Exit Criteria (Completed)

- [x] `apps/tui/TuiWorkspace.{h,cpp}` deleted and removed from [apps/tui/CMakeLists.txt](../apps/tui/CMakeLists.txt).
- [x] `tfm-tui` and `TuiCore` compile cleanly with `-Werror` and `enforce_zero_qt`.
- [x] All 10 `TestTuiApp` tests pass under CTest and ASan + LSan + UBSan (`0` leaks, `0` errors).
- [x] Full CTest suite passes (`254/254`) and all static compliance checks pass with `0` errors.
