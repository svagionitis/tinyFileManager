# Implementation Plan: Split `apps/cli/CliApp.cpp` per Command Group

> Related docs: [codebase_architecture_review.md](codebase_architecture_review.md), [qt_ui_controller_split_plan.md](qt_ui_controller_split_plan.md)

## 1. Problem Statement

[CliApp.cpp](../apps/cli/CliApp.cpp) is **`2,222` lines** containing all 25 subcommand handlers in a single translation unit. Any edit to one command forces recompiling the entire file.

---

## 2. Target Architecture

### ASCII Diagram: 6 Cohesive `CliApp` Translation Units

```
+-------------------------------------------------------------------------------+
|  apps/cli/  (CliCore — zero Qt, zero CliApp.h / public API changes)           |
|    CliApp.h               (unchanged contract)                                |
|    CliAppHelpers.h        (private co-located shared helpers: bytes/labels)   |
|    CliApp.cpp             (run, runInit, runScan, runWatch)                   |
|    CliAppMedia.cpp        (runDup, runUsage, runSubs, runProbe, runAspect,    |
|                            runStill)                                          |
|    CliAppCatalog.cpp      (runNfo, runRename, runFilter, runBatch, runExport, |
|                            runSets)                                           |
|    CliAppSync.cpp         (runSync, runDoctor, runSources)                    |
|    CliAppScrape.cpp       (runArtwork, runTrailer, runTrakt, runPostProcess)  |
|    CliAppApi.cpp          (runKodi, runServer, runServe + SIGINT/SIGTERM)     |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Translation Unit Split

```mermaid
flowchart TD
    HDR["CliApp.h (Unchanged Public API)"]
    HLP["CliAppHelpers.h (Private Shared Helpers)"]
    T0["CliApp.cpp (Dispatch/Init/Scan/Watch)"]
    T1["CliAppMedia.cpp (Dup/Usage/Subs/Probe/Aspect/Still)"]
    T2["CliAppCatalog.cpp (Nfo/Rename/Filter/Batch/Export/Sets)"]
    T3["CliAppSync.cpp (Sync/Doctor/Sources)"]
    T4["CliAppScrape.cpp (Artwork/Trailer/Trakt/PostProcess)"]
    T5["CliAppApi.cpp (Kodi/Server/Serve)"]

    HDR --> T0 & T1 & T2 & T3 & T4 & T5
    HLP --> T0 & T1 & T2 & T3 & T4 & T5
```

---

## 3. Exact Line-Range Partition (Zero Drops / Zero Overlaps)

| Translation Unit | Original Line Ranges | Responsibilities |
| :--- | :--- | :--- |
| `CliApp.cpp` | L134–346, L1721–1785 | `run()`, `runInit()`, `runScan()`, `runWatch()` |
| `CliAppMedia.cpp` | L623–1025, L1130–1196, L1492–1606 | `runDup()`, `runUsage()`, `runSubs()`, `runProbe()`, `runAspect()`, `runStill()` |
| `CliAppCatalog.cpp` | L347–556, L1329–1491, L2087–2163 | `runNfo()`, `runRename()`, `runFilter()`, `runBatch()`, `runExport()`, `runSets()` |
| `CliAppSync.cpp` | L557–622, L1026–1129, L1607–1720 | `runSync()`, `runDoctor()`, `runSources()` |
| `CliAppScrape.cpp` | L1197–1328, L1786–2014 | `runArtwork()`, `runTrailer()`, `runTrakt()`, `runPostProcess()` |
| `CliAppApi.cpp` | L2015–2086, L2164–2222 | `runKodi()`, `runServer()`, `runServe()` |

- **Shared internal helpers:** Move anonymous-namespace helpers used by >1 TU (`libraryKindLabel`, `strToBytes`, `bytesToStr`, etc.) into private `apps/cli/CliAppHelpers.h`.
- **CMake update:** Add the 5 new `.cpp` files and `CliAppHelpers.h` to `CliCore` in [apps/cli/CMakeLists.txt](../apps/cli/CMakeLists.txt).

---

## 4. Safety & Compliance Invariants

- **Zero Qt in `apps/cli`** (`enforce_zero_qt(CliCore)`).
- **Zero public API changes:** `CliApp.h` and `tfm-cli` behavior stay byte-for-byte identical.
- **Strict `<cstdint>`/`<cstddef>` IWYU**, `#pragma once`, co-located files, and function names `< 30` chars.
- **Signal safety preserved:** `gServeStop` (`volatile std::sig_atomic_t`) and `ServeSigGuard` stay isolated inside `CliAppApi.cpp`.

---

## 5. Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Create `CliAppHelpers.h` and split `CliApp.cpp` into 6 TUs | Every TU `< 650` lines; zero missing/duplicated lines |
| **2** | Update `apps/cli/CMakeLists.txt` | `CliCore`, `tfm-cli`, and `TestCliTui` build with `0` warnings |
| **3** | Run `TestCliTui.exe --gtest_brief=1` | **53/53 passed** |
| **4** | Static checks (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_relative_paths.py --strict`) | `0` errors, `0` warnings |
| **5** | Mark candidate done in [codebase_architecture_review.md](codebase_architecture_review.md) | `verify_relative_paths.py --strict` passes |
