# Phase 1 Implementation Plan — `libs/FileCore` (Core File Engine & Renamer)

> Parent roadmap: [implementation_plan.md](implementation_plan.md) | Previous phase: [phase0_implementation_plan.md](phase0_implementation_plan.md)

## 1. Objective & Exit Criteria

Phase 1 delivers the complete, zero-Qt, cross-platform (**Windows + Linux**) `libs/FileCore` library covering value objects, ASCII helpers, local filesystem I/O, zero-heap file classification, streaming SHA-256 hashing, iterative directory scanning with sidecar grouping, safe token-based renaming with rollback, and a bounded background task scheduler.

**Phase 1 is complete only when all exit gates pass:**
1. Clean build with `-DWARNINGS_AS_ERRORS=ON -DENABLE_HARDENING=ON -DTFM_ENABLE_QT=OFF` on Windows MSVC 2022 and Linux GCC/Clang.
2. Full CTest suite (`TestPhase0Smoke` + all `FileCoreTests`) passes 100% with 0 failures.
3. `TestFileClassifierZeroHeap` and `TestContentHasher` verify **zero dynamic heap allocations** on `noexcept` fast paths (`ZeroHeapGuard`, CERT ERR55-CPP).
4. Static audits pass with exit code `0`:
   - `verify_iwyu_cstdint.py --strict libs/FileCore tests/FileCoreTests`
   - `verify_function_lengths.py libs/FileCore tests/FileCoreTests`
   - `verify_type_conversions.py libs/FileCore tests/FileCoreTests`
   - `verify_relative_paths.py --strict`
5. Zero regressions in Phase 0 tests and zero `#include <Q...>` anywhere in `libs/FileCore`.

---

## 2. `libs/FileCore` Architecture

### ASCII Diagram: Component & Data Flow

```
+-------------------------------------------------------------------------------+
|                         libs/FileCore (tfm::file)                             |
|                                                                               |
|   [Value Objects & Helpers]                                                   |
|     AsciiUtils (STR37-C, 0-heap)   RelativePath (no '..'/NUL)   ContentHash   |
|               │                                                               |
|               ▼                                                               |
|   [Filesystem Seam]                                                           |
|     IFileSystem ◄── LocalFileSystem (POSIX / Win32 UTF-8 + atomic replace)    |
|                 ◄── MockFileSystem  (tests/TestSupport, offline)              |
|               │                                                               |
|               ├──► FileClassifier   (noexcept, 0-heap, extension & sidecars)  |
|               ├──► ContentHasher    (FIPS 180-4 SHA-256, 0-heap core)         |
|               ├──► FileScanner      (iterative stack, max depth, sidecars)    |
|               └──► RenamerEngine    (token FSM -> RenamePlan -> apply/undo)   |
|                                                                               |
|   [Concurrency]                                                               |
|     CancelToken + TaskScheduler (bounded worker pool, RAII join shutdown)     |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Subsystem Dependencies

```mermaid
flowchart TD
    VO["FileValueObjects &amp; AsciiUtils"]
    FT["FileTypes &amp; IFileSystem"]
    LFS["LocalFileSystem &amp; PlatformPaths"]
    FC["FileClassifier (0-heap noexcept)"]
    CH["ContentHasher (SHA-256)"]
    FS["FileScanner (Iterative + Sidecars)"]
    RE["RenamerEngine (Dry-Run + Rollback)"]
    TS["TaskScheduler &amp; CancelToken"]

    FT --> VO
    LFS --> FT
    FC --> VO
    CH --> FT & VO & TS
    FS --> FT & VO & FC & TS
    RE --> FT & VO & FC
```

---

## 3. Deliverables & Exact File List

All headers (`.h`) and implementations (`.cpp`) are co-located directly inside `libs/FileCore/` (no `include/` or `src/` split).

| Step | Production Files (`libs/FileCore/`) | Companion Tests (`tests/FileCoreTests/`) |
| :--- | :--- | :--- |
| **1.1** | `AsciiUtils.{h,cpp}`, `FileValueObjects.{h,cpp}` | `TestFileValueObjects.cpp` |
| **1.2** | `LocalFileSystem.{h,cpp}`, `PlatformPaths.{h,cpp}` | `TestLocalFileSystem.cpp` |
| **1.3** | `FileClassifier.{h,cpp}` | `TestFileClassifierZeroHeap.cpp` |
| **1.4** | `ContentHasher.{h,cpp}` | `TestContentHasher.cpp` |
| **1.5** | `CancelToken.{h,cpp}`, `TaskScheduler.{h,cpp}` | `TestTaskSchedulerConcurrency.cpp` |
| **1.6** | `FileScanner.{h,cpp}` | `TestFileScanner.cpp` |
| **1.7** | `RenamerEngine.{h,cpp}` | `TestRenamerEngine.cpp` |
| **1.8** | `libs/FileCore/CMakeLists.txt` (updated) | `tests/FileCoreTests/CMakeLists.txt` + `tests/CMakeLists.txt` |

---

## 4. Detailed Step-by-Step Plan (Verifiable Goals)

### Step 1.1 — ASCII Helpers & Strongly-Typed Value Objects
- **`AsciiUtils.{h,cpp}`** (CERT STR37-C):
  - `toLowerAscii(char) noexcept`, `toUpperAscii(char) noexcept`, `isAsciiDigit(char) noexcept`, `equalsIgnoreCaseAscii(std::string_view, std::string_view) noexcept`, `endsWithIgnoreCaseAscii(std::string_view, std::string_view) noexcept`.
  - Never calls `<cctype>` on `char`; handles negative signed `char` values deterministically with zero heap allocation.
- **`FileValueObjects.{h,cpp}`** (Domain Modeling):
  - `RelativePath`: validated via `RelativePath::create(std::string_view) -> std::optional<RelativePath>`. Normalizes `\` to `/`, collapses duplicate `/`, rejects empty strings, NUL bytes, leading `/`, Windows drive prefixes (`C:`), and any `..` segment.
  - `ContentHash`: 32-byte `std::array<std::uint8_t, 32>` with `isZero()`, equality/ordering operators, `toHex(char out[64]) const noexcept`, and `fromHex(std::string_view) noexcept -> std::optional<ContentHash>`.
  - `FileSize` (`std::uint64_t`), `FileTimestamp` (`std::int64_t`), and `MediaFileKind` (`enum class : std::uint8_t`: `Video`, `Audio`, `Subtitle`, `Artwork`, `Nfo`, `Trailer`, `Sample`, `Document`, `Archive`, `Other`).
- **Verify:** `TestFileValueObjects` passes traversal/NUL/drive-letter rejection, negative-`char` ASCII tests, and `ContentHash` hex round-trips.

### Step 1.2 — Cross-Platform `LocalFileSystem` & `PlatformPaths`
- **`LocalFileSystem.{h,cpp}`**:
  - Implements `IFileSystem` using C++17 `<filesystem>` with explicit UTF-8 handling (`std::filesystem::u8path` / `u8string`) and non-throwing `std::error_code` overloads.
  - `writeAtomic`: writes to sibling temp file `.tfm-tmp-<pid>-<counter>`, flushes, and replaces target atomically (`MoveFileExW` with `MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH` on Windows; `rename()` on POSIX).
  - Enforces a configurable `maxReadBytes` cap in `readBytes` (default 64 MiB) to guard against OOM on untrusted files.
- **`PlatformPaths.{h,cpp}`**:
  - Resolves user config and cache roots: `$XDG_CONFIG_HOME/tfm` / `$XDG_CACHE_HOME/tfm` (fallback `$HOME/.config/tfm`) on Linux; `%APPDATA%/tfm` / `%LOCALAPPDATA%/tfm` on Windows.
- **Verify:** `TestLocalFileSystem` creates a unique temp directory, tests UTF-8 filenames, `writeAtomic`, `renameFile`, `listDir`, `removeFile`, and cleans up cleanly on Windows and Linux.

### Step 1.3 — Zero-Heap `FileClassifier`
- **`FileClassifier.{h,cpp}`**:
  - Pure `noexcept` classification operating solely on `std::string_view` and `AsciiUtils` (**0 heap allocations**, zero `std::regex`):
    - `classify(std::string_view fileName) noexcept -> MediaFileKind`
    - `parseEpisodeTag(std::string_view fileName, EpisodeTag& outTag) noexcept -> bool` (hand-written ASCII scan for `S01E02` and `1x02` patterns).
    - `isTrailerName(std::string_view stem) noexcept -> bool` (`-trailer`, `.trailer`)
    - `isSampleName(std::string_view stem) noexcept -> bool` (`-sample`, `.sample`)
    - `extractLangTag(std::string_view fileName) noexcept -> std::string_view` (e.g., `movie.en.srt` -> `"en"`).
- **Verify:** `TestFileClassifierZeroHeap` validates all file kinds, sidecar heuristics, and episode tags inside `ZeroHeapGuard` (`EXPECT_EQ(guard.allocCount(), 0U)`).

### Step 1.4 — Streaming SHA-256 `ContentHasher`
- **`ContentHasher.{h,cpp}`**:
  - Self-contained FIPS 180-4 SHA-256 state machine (`reset()`, `update(const std::uint8_t*, std::size_t) noexcept`, `finalize() noexcept -> ContentHash`) with zero external dependencies and zero heap allocation.
  - Explicit `static_cast` for all bit-shifts and length conversions (MISRA 7.0.6 / INT31-C).
  - `hashFile(const IFileSystem&, std::string_view path, const CancelToken&, ContentHash& outHash)` using fixed 64 KiB buffer.
- **Verify:** `TestContentHasher` passes NIST FIPS 180-4 vectors (`""`, `"abc"`, 448-bit boundary, multi-block), confirms `0` allocations in `update`/`finalize` via `ZeroHeapGuard`, and verifies cooperative cancellation.

### Step 1.5 — Cooperative `CancelToken` & Bounded `TaskScheduler`
- **`CancelToken.{h,cpp}`**:
  - `CancelSource` + `CancelToken` backed by `std::shared_ptr<std::atomic<bool>>` (`cancel() noexcept`, `isCanceled() const noexcept`).
- **`TaskScheduler.{h,cpp}`**:
  - Bounded worker pool (`workerCount`, `maxPendingTasks`) with FIFO task queue, `TaskProgress` callback (`completed`, `total`), and `SubmitStatus` (`enum class : std::uint8_t`: `Accepted`, `QueueFull`, `ShuttingDown`).
  - Destructor signals shutdown, wakes all workers, and joins every thread deterministically (RAII; zero detached threads).
- **Verify:** `TestTaskSchedulerConcurrency` exercises concurrent submissions, queue-full backpressure, mid-flight cancellation, and clean shutdown (TSan-ready).

### Step 1.6 — Iterative `FileScanner` & Sidecar Grouping
- **`FileScanner.{h,cpp}`**:
  - Iterative BFS/DFS directory traversal via `IFileSystem::listDir` with an explicit depth bound (`ScanOptions::maxDepth`, default `32`) — no recursion.
  - Supports simple wildcard ignore patterns (`*.tmp`, `.git`, `@eaDir`) matched via bounded iterative glob matcher (zero `std::regex`).
  - Emits `ScannedEntry` (`RelativePath`, `FileStat`, `MediaFileKind`) and groups co-located sidecars (`.nfo`, subtitles, artwork, trailers) with their primary video file into `MediaGroup` structs.
  - `diffSnapshots(oldEntries, newEntries)` computes `Added`, `Modified`, `Removed` deltas deterministically.
- **Verify:** `TestFileScanner` runs against `MockFileSystem` covering nested trees, max-depth cutoff, ignore globs, sidecar grouping, cancellation, and snapshot diffing.

### Step 1.7 — Safe Token-Based `RenamerEngine`
- **`RenamerEngine.{h,cpp}`**:
  - Hand-written token parser (zero `std::regex`, max template length `512`, max tokens `64`):
    - Tokens: `${title}`, `${year}`, `${season}`, `${season:02}`, `${episode}`, `${episode:02}`, `${resolution}`, `${codec}`, `${ext}`.
    - Rejects unclosed `${...`, unknown tokens, and empty outputs cleanly with `RenameError`.
  - `sanitizeSegment(std::string_view)`: strips control chars, replaces `<>:"/\|?*`, trims trailing dots/spaces, and neutralizes Windows reserved device names (`CON`, `PRN`, `AUX`, `NUL`, `COM1`–`COM9`, `LPT1`–`LPT9`) for cross-OS sync safety.
  - `buildPlan(const RenameRequest&, const IFileSystem&) -> RenamePlan`:
    - Pure dry-run computation; performs **zero** filesystem mutations.
    - Couples primary file + all associated sidecars (`movie.nfo`, `movie.en.srt`, `movie-poster.jpg`).
    - Detects destination collisions using **ASCII case-insensitive** comparison so Linux->Windows sync never collides.
  - `applyPlan(const RenamePlan&, IFileSystem&) -> RenameResult`:
    - Creates missing destination directories, handles case-only renames via intermediate temp name, and rolls back all completed moves in reverse order if any step fails.
- **Verify:** `TestRenamerEngine` tests token formatting, malformed templates, Windows reserved names, dry-run zero-mutation guarantee, case-insensitive collision rejection, sidecar coupling, and rollback on injected `MockFileSystem::setNextError(FileError::IoError)`.

### Step 1.8 — Integration, CMake Wiring & Full Verification Gate
- Update `libs/FileCore/CMakeLists.txt`, create `tests/FileCoreTests/CMakeLists.txt`, and wire `add_subdirectory(FileCoreTests)` in `tests/CMakeLists.txt`.
- **Verify:**
  - `cmake --build build --config RelWithDebInfo --parallel` -> 0 warnings, 0 errors.
  - `ctest --test-dir build -C RelWithDebInfo --output-on-failure` -> 100% pass (Phase 0 + all Phase 1 suites).
  - `python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --strict libs tests` -> exit `0`.
  - `python3 scripts/verify_function_lengths.py libs tests` -> exit `0`.
  - `python3 scripts/verify_type_conversions.py libs tests` -> exit `0`.

---

## 5. Key Risks & Guardrails

- **No `std::regex` Anywhere in `FileCore`:** Glob matching, episode tag detection (`S01E02`), and renamer token parsing must use hand-written bounded scans to guarantee linear time and zero stack overflow risk on untrusted filenames.
- **Function Name Length (< 30 chars):** Keep all method and free function names strictly under 30 characters (verified by `scripts/verify_function_lengths.py`).
- **Windows Case-Only Rename:** Renaming `matrix.mkv` -> `Matrix.mkv` on NTFS can fail or overwrite if not routed through a temporary sibling name; `RenamerEngine::applyPlan` must handle this explicitly.
- **Cross-Platform Atomicity:** `LocalFileSystem::writeAtomic` must never leave half-written target files on crash or power loss.
