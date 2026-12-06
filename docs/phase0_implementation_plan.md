# Phase 0 Implementation Plan — Build System, Hardening & Test Infrastructure

> Parent roadmap: [implementation_plan.md](implementation_plan.md)

## 1. Objective & Exit Criteria

Phase 0 establishes a zero-warning, cross-platform (**Windows MSVC 2022** + **Linux GCC 13 / Clang 17**) CMake build system, compiler hardening, sanitizer support, vendored SQLite3, and offline mock test infrastructure before any domain logic is written.

**Phase 0 is complete only when all exit gates pass:**
1. Clean configure & build with `-DWARNINGS_AS_ERRORS=ON -DENABLE_HARDENING=ON -DTFM_ENABLE_QT=OFF -DTFM_BUILD_TESTS=ON` on Windows (MSVC) and Linux (GCC/Clang).
2. `ctest --test-dir build --output-on-failure` passes 100% (SQLite3 FTS5 smoke test + `ZeroHeapGuard` self-test + `MockFileSystem` smoke test).
3. Static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_relative_paths.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`) exit `0`.
4. `compile_commands.json` is generated on Ninja/Unix builds for `clang-tidy`.

---

## 2. Phase 0 Architecture

### ASCII Diagram: Build, Hardening & Test Harness Layout

```
+-------------------------------------------------------------------------------+
|                       PHASE 0 BUILD & VERIFICATION GRAPH                      |
|                                                                               |
|   CMakeLists.txt + CMakePresets.json                                          |
|         │                                                                     |
|         ├── cmake/CompilerFlags.cmake  (W4/WX, -Werror, -Wconversion, Hardening, ASan/UBSan/TSan)
|         ├── cmake/Dependencies.cmake   (third_party/sqlite3, GTest, opt Qt6/OpenSSL)
|         │                                                                     |
|         ├── third_party/sqlite3/       ──► target: tfm_sqlite3 (STATIC, FTS5) |
|         ├── libs/FileCore/             ──► target: FileCore (stub seam, 0 Qt) |
|         ├── tests/TestSupport/         ──► target: TestSupport                |
|         │       ├── MockFileSystem     (in-memory POSIX/Win32 tree)           |
|         │       ├── MockTransport      (fragmented byte stream)               |
|         │       ├── MockHttpClient     (recorded HTTP fixtures)               |
|         │       └── ZeroHeapGuard      (scoped operator new trap)             |
|         └── tests/SmokeTests/          ──► target: TestPhase0Smoke (CTest)    |
|                                                                               |
|   scripts/ (Build.ps1, build.sh, ci_sanitize_runner.sh, static audit scripts) |
|   sanitizers/ (lsan.supp, ubsan.supp, tsan.supp)                              |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Phase 0 Target Dependencies

```mermaid
flowchart TD
    ROOT["CMakeLists.txt"] --> FLAGS["cmake/CompilerFlags.cmake"]
    ROOT --> DEPS["cmake/Dependencies.cmake"]

    DEPS --> SQL["tfm_sqlite3<br/>(third_party/sqlite3)"]
    DEPS --> GTEST["GTest::gtest_main"]

    FLAGS --> FC["FileCore<br/>(libs/FileCore seam stub)"]
    FLAGS --> TS["TestSupport<br/>(tests/TestSupport)"]
    FLAGS --> SMOKE["TestPhase0Smoke<br/>(tests/SmokeTests)"]

    TS --> FC
    SMOKE --> FC
    SMOKE --> SQL
    SMOKE --> TS
    SMOKE --> GTEST
```

---

## 3. Deliverables & Exact File List

| Step | Files to Create | Purpose |
| :--- | :--- | :--- |
| **0.1** | `CMakeLists.txt`, `CMakePresets.json`, `vcpkg.json` | Root CMake project (`CXX` + `C`), options, Windows/Linux presets, vcpkg manifest |
| **0.2** | `cmake/CompilerFlags.cmake`, `cmake/Dependencies.cmake` | Strict warning flags, hardening, ASan/UBSan/TSan, fuzzing, zero-Qt check, dependency resolution |
| **0.3** | `third_party/sqlite3/sqlite3.h`, `third_party/sqlite3/sqlite3.c`, `third_party/sqlite3/CMakeLists.txt` | Vendored SQLite3 amalgamation (`tfm_sqlite3`, FTS5 enabled, extensions disabled) |
| **0.4** | `libs/FileCore/CMakeLists.txt`, `libs/FileCore/IFileSystem.h`, `libs/FileCore/FileTypes.h` | Minimal zero-Qt Core seam target to prove flags, headers, and IWYU |
| **0.5** | `tests/TestSupport/CMakeLists.txt`, `tests/TestSupport/MockFileSystem.{h,cpp}`, `tests/TestSupport/MockTransport.{h,cpp}`, `tests/TestSupport/MockHttpClient.{h,cpp}`, `tests/TestSupport/ZeroHeapGuard.{h,cpp}` | Deterministic offline mock seams and CERT ERR55-CPP heap-allocation trap |
| **0.6** | `tests/CMakeLists.txt`, `tests/SmokeTests/CMakeLists.txt`, `tests/SmokeTests/TestPhase0Smoke.cpp` | End-to-end verification of CTest, SQLite3 FTS5, `MockFileSystem`, `ZeroHeapGuard` |
| **0.7** | `scripts/Build.ps1`, `scripts/build.sh`, `scripts/ci_sanitize_runner.sh`, `scripts/verify_function_lengths.py`, `scripts/verify_type_conversions.py`, `sanitizers/{lsan,ubsan,tsan}.supp` | Local developer build helpers, sanitizer runner, and static compliance scripts |

---

## 4. Detailed Step-by-Step Plan (Verifiable Goals)

### Step 0.1 — Root CMake, Options & Presets
- Create `CMakeLists.txt` (`cmake_minimum_required(VERSION 3.21)`):
  - `project(tinyFileManager VERSION 0.1.0 LANGUAGES CXX C)`
  - Enforce C++17 (`CMAKE_CXX_STANDARD 17`, `CMAKE_CXX_STANDARD_REQUIRED ON`, `CMAKE_CXX_EXTENSIONS OFF`).
  - Export `CMAKE_EXPORT_COMPILE_COMMANDS ON`.
  - Define options:
    - `TFM_ENABLE_QT` (`OFF`), `TFM_BUILD_CLI` (`ON`), `TFM_BUILD_TESTS` (`ON`), `TFM_ENABLE_SYNC` (`ON`), `TFM_ENABLE_FUZZING` (`OFF`).
    - `WARNINGS_AS_ERRORS` (`ON`), `ENABLE_HARDENING` (`ON`).
    - `ENABLE_ASAN` (`OFF`), `ENABLE_UBSAN` (`OFF`), `ENABLE_TSAN` (`OFF`).
  - Call `enable_testing()` when `TFM_BUILD_TESTS=ON`.
- Create `CMakePresets.json` with presets: `windows-msvc-debug`, `windows-msvc-release`, `linux-debug`, `linux-release`, `linux-asan-ubsan`, `linux-tsan`.
- Create `vcpkg.json` manifest (initially minimal: `gtest` optional or `FetchContent`, prepared for `openssl` in Phase 3/4).
- **Verify:** `cmake --list-presets` prints all presets cleanly.

### Step 0.2 — Compiler Flags, Hardening & Dependency Modules
- Create `cmake/CompilerFlags.cmake`:
  - `apply_compiler_flags(<target>)`:
    - **GCC / Clang:** `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Wnon-virtual-dtor -Wold-style-cast` + `-Werror` (if `WARNINGS_AS_ERRORS`).
    - **MSVC:** `/W4 /permissive- /utf-8 /Zc:__cplusplus /w14365 /we4365` + `/WX` (if `WARNINGS_AS_ERRORS`).
    - **Hardening (`ENABLE_HARDENING`):**
      - GCC/Clang: `-fstack-protector-strong`, `-D_FORTIFY_SOURCE=2` (Release/RelWithDebInfo), `-Wl,-z,relro,-z,now` on Linux.
      - MSVC: `/GS /guard:cf /DYNAMICBASE /NXCOMPAT /HIGHENTROPYVA`.
    - **Sanitizers:** Reject incompatible `ENABLE_ASAN` + `ENABLE_TSAN` at configure time with `FATAL_ERROR`. Apply `-fsanitize=... -fno-omit-frame-pointer` on GCC/Clang.
  - `enforce_zero_qt(<target>)`: Fails configure if target links any `Qt6::*` library.
- Create `cmake/Dependencies.cmake`:
  - Adds `third_party/sqlite3`.
  - Resolves GoogleTest via `find_package(GTest QUIET)` with `FetchContent` fallback (`v1.15.2`, `gtest_force_shared_crt=ON` on Windows).
  - Reserves `find_package(Qt6 ...)` strictly behind `if(TFM_ENABLE_QT)`.
- **Verify:** Misconfigured `-DENABLE_ASAN=ON -DENABLE_TSAN=ON` fails fast with a clear error message.

### Step 0.3 — Vendored SQLite3 Amalgamation
- Place public-domain SQLite3 amalgamation (`sqlite3.h`, `sqlite3.c`) under `third_party/sqlite3/`.
- Create `third_party/sqlite3/CMakeLists.txt`:
  - Build `STATIC` library `tfm_sqlite3`.
  - Compile definitions: `SQLITE_ENABLE_FTS5`, `SQLITE_THREADSAFE=1`, `SQLITE_OMIT_LOAD_EXTENSION`, `SQLITE_DQS=0`.
  - Suppress compiler warnings strictly on `sqlite3.c` (`-w` / `/W0`) while keeping strict warnings on all project targets.
  - Link `Threads::Threads` and `${CMAKE_DL_LIBS}` on Linux.
- **Verify:** `cmake --build build --target tfm_sqlite3` compiles cleanly on Windows and Linux.

### Step 0.4 — Core Seam Stub (`libs/FileCore`)
- Create `libs/FileCore/FileTypes.h` and `libs/FileCore/IFileSystem.h` (pure C++17, `#pragma once`, `<cstdint>`, `<cstddef>`, zero Qt, Doxygen comments, `< 30` char function names):
  - `FileError` (`enum class : std::uint8_t`): `Ok`, `NotFound`, `PermissionDenied`, `AlreadyExists`, `InvalidPath`, `IoError`.
  - `FileStat` struct (largest-alignment-first: `std::uint64_t sizeBytes{0}`, `std::int64_t mtimeMs{0}`, `bool isDirectory{false}`).
  - `IFileSystem` pure virtual interface (`exists`, `stat`, `readBytes`, `writeAtomic`, `renameFile`, `removeFile`, `createDirs`, `listDir`).
- Create `libs/FileCore/CMakeLists.txt` (`STATIC` or `INTERFACE` -> `STATIC` with a minimal `FileTypes.cpp` so compiler/hardening flags are exercised immediately), calling `apply_compiler_flags(FileCore)` and `enforce_zero_qt(FileCore)`.
- **Verify:**
  - `python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --strict libs/FileCore` exits `0`.
  - `cmake --build build --target FileCore` builds with 0 warnings.

### Step 0.5 — Offline Mock Seams & Zero-Heap Guard (`tests/TestSupport`)
- `MockFileSystem.{h,cpp}`: implements `IFileSystem` in memory with normalized POSIX paths, directory hierarchy, atomic write/rename, and injectable `FileError` faults.
- `MockTransport.{h,cpp}`: in-memory byte queue seam supporting arbitrary chunked/fragmented read sizes and forced disconnect injection (for Phase 4 `SyncCore`).
- `MockHttpClient.{h,cpp}`: canned URL -> `(statusCode, headers, body)` map with latency/error injection (for Phase 3 `ScraperCore`).
- `ZeroHeapGuard.{h,cpp}`: thread-local RAII guard (`ScopedNoHeap`) + global `operator new` counter that records any heap allocation inside a guarded scope without aborting, allowing GTest assertions (`EXPECT_EQ(guard.allocCount(), 0u)`).
- **Verify:** `cmake --build build --target TestSupport` builds with 0 warnings under `/W4 /WX` and `-Wall -Wextra -pedantic -Werror`.

### Step 0.6 — Phase 0 Smoke Test Suite (`tests/SmokeTests`)
- Create `tests/CMakeLists.txt`, `tests/SmokeTests/CMakeLists.txt`, `tests/SmokeTests/TestPhase0Smoke.cpp`.
- Test cases:
  1. `SqliteFts5InMemory`: opens `:memory:`, creates an FTS5 virtual table, inserts a movie title, queries with `MATCH`, and verifies result.
  2. `MockFileSystemAtomicWriteAndRename`: writes, stats, renames, and verifies missing-path `FileError::NotFound`.
  3. `ZeroHeapGuardDetectsAndAllows`: confirms stack-only code reports `0` allocations and `std::vector` heap push increments `allocCount() > 0`.
- Register via `gtest_discover_tests(TestPhase0Smoke)`.
- **Verify:** `ctest --test-dir build --output-on-failure` executes all 3 tests and reports 100% pass.

### Step 0.7 — Developer Scripts, Sanitizers & Static Compliance Audits
- Create `scripts/Build.ps1` (Windows configure/build/test wrapper).
- Create `scripts/build.sh` (Linux Ninja configure/build/test wrapper).
- Create `scripts/ci_sanitize_runner.sh` (`asan`, `ubsan`, `tsan`, `all` using `sanitizers/*.supp`).
- Create `sanitizers/lsan.supp`, `sanitizers/ubsan.supp`, `sanitizers/tsan.supp`.
- Create `scripts/verify_function_lengths.py` (< 30 char function names) and `scripts/verify_type_conversions.py` (basic static guard for C-style casts and implicit sign conversions).
- **Verify:**
  - `.\scripts\Build.ps1 -Config RelWithDebInfo -RunTests` succeeds on Windows.
  - `python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --strict libs tests` exits `0`.
  - `python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict` exits `0`.

---

## 5. Risks & Guardrails

- **Windows MSVC `FetchContent` / Offline Builds:** `gtest_force_shared_crt` must be `ON` before `FetchContent_MakeAvailable(googletest)` to prevent `/MD` vs `/MT` linker mismatches.
- **SQLite3 Warning Noise:** Never weaken project warning flags for `sqlite3.c`; isolate suppression exclusively to the `tfm_sqlite3` target.
- **`ZeroHeapGuard` vs ASan:** Under AddressSanitizer (`__SANITIZE_ADDRESS__`), overriding global `operator new` conflicts with ASan's interceptor; guard the override with `#if !defined(__SANITIZE_ADDRESS__)` and gracefully skip the heap-count check under ASan builds.
- **Zero-Qt Enforcement:** Phase 0 must build and pass completely with `-DTFM_ENABLE_QT=OFF` so headless CI and CLI developers never require Qt6.
