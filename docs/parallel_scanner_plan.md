# FreeFileSync-Style Parallel Scanning & Client-Side Settings — Implementation Plan

> Parent roadmap: [implementation_plan.md](implementation_plan.md) | Enhancements: [future_features.md](future_features.md)

## 1. Objective

Bring FreeFileSync's core scanning and comparison algorithms into `tinyFileManager` while preserving strict Tier 1 zero-Qt isolation, deterministic offline testability (`MockFileSystem`), and MISRA/CERT compliance:

1. **Physical Device-Root Grouping & Per-Device Concurrency Budgeting:** Group scan roots by underlying physical volume or network share (local volume, POSIX `st_dev`, SMB/NAS share) and throttle parallel I/O per device (low on HDDs to prevent head thrashing; higher on SSDs and high-latency SMB/NAS mounts).
2. **Intra-Tree Parallel Directory Traversal:** Traverse directory trees concurrently using a bounded per-device work queue and worker pool with thread-local result sharding, strict `maxDepth` caps, symlink-loop protection, and cooperative `CancelToken` wakeups.
3. **Native OS Fast Enumeration:** Replace per-entry `std::filesystem` stat overhead in `LocalFileSystem` with Win32 `FindFirstFileExW` (`FindExInfoBasic | FIND_FIRST_EX_LARGE_FETCH`) and POSIX `opendir`/`readdir` + `fstatat`.
4. **Comparison Variants:** Support FreeFileSync's 3 comparison modes (`FileTimeAndSize` with configurable timestamp tolerance, `FileSize`, and `FileContent` with parallel SHA-256 hashing gated by per-device limits).
5. **Client-Side Configurable Settings & Sensible Defaults:** Persist `ScanSettings` atomically in Tier 1 and expose live configuration across `tfm-gui` (Settings dialog), `tfm-cli` (flags), and `tfm-tui`.

**Exit Criteria:**
1. Clean build under MSVC 2022 (`/W4 /WX /we4365`, Qt 6) and Linux GCC/Clang (`-Wall -Wextra -pedantic -Werror`) with zero warnings.
2. Tier 1 Core (`FileCore`) and `tfm-cli`/`tfm-tui` remain **strictly zero Qt** (`enforce_zero_qt`).
3. Full CTest suite passes 100%, including new unit, MC/DC, fault-injection, concurrency, and offscreen GUI tests.
4. Static audits (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`) exit `0`.

---

## 2. Architecture

### ASCII Diagram: Device-Grouped Parallel Scanner & Client Settings

```text
+-------------------------------------------------------------------------------+
|               FREEFILESYNC-STYLE PARALLEL SCANNING ARCHITECTURE               |
|                                                                               |
|  [Tier 3: Clients — Configurable Settings]                                    |
|    tfm-gui (ScanSettingsDialog) | tfm-cli (--threads, --compare) | tfm-tui    |
|                                      |                                        |
|                                      v                                        |
|  [Tier 2: libs/FileManagerQt]                                                 |
|    FileManagerController (owns ScanSettings, persists to configDir,           |
|                           exposes detected devices & per-device overrides)    |
|                                      |                                        |
|                                      v                                        |
|  [Tier 1: libs/FileCore — Strictly Zero Qt]                                   |
|    ScanSettings (defaults + per-device overrides + atomic load/save)          |
|         |                                                                     |
|         v                                                                     |
|    FileScanner::scanMulti(fs, roots, settings, cancel, progress)              |
|         |                                                                     |
|         +--> 1. Resolve each root -> DeviceRootInfo (id, StorageKind)         |
|         +--> 2. Group roots by DeviceRootId                                   |
|         +--> 3. Spawn/dispatch per-device bounded DirWorkQueue:               |
|         |        [Device A: LocalHdd  (cap=1)] -> Worker(s) -> Shard A        |
|         |        [Device B: LocalSsd  (cap=4)] -> Workers   -> Shard B        |
|         |        [Device C: Network   (cap=8)] -> Workers   -> Shard C        |
|         +--> 4. Merge shards + deterministic sort by RelativePath             |
|         +--> 5. diffSnapshots(old, new, CompareOptions)                       |
|                   (FileTimeAndSize | FileSize | FileContent w/ parallel hash) |
|                                      |                                        |
|                                      v                                        |
|    IFileSystem::listDirFast() / resolveDeviceRoot()                           |
|      Win32: FindFirstFileExW + GetVolumePathNameW / GetDriveTypeW             |
|      POSIX: opendir/readdir/fstatat + stat(st_dev) / statfs                   |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Parallel Traversal & Comparison Flow

```mermaid
flowchart TD
    CFG["ScanSettings (Defaults + Client Overrides)"] --> RES["Resolve DeviceRootInfo per Root"]
    RES --> GRP["Group Roots by DeviceRootId"]
    GRP --> DEV1["Device Group 1 (Per-Device Cap)"]
    GRP --> DEV2["Device Group 2 (Per-Device Cap)"]

    subgraph Traverse["Parallel Intra-Tree Worker Loop"]
        Q["Bounded DirWorkQueue"] --> W["Worker Thread"]
        W --> FS["IFileSystem::listDirFast"]
        FS -->|Subdir and depth < maxDepth| Q
        FS -->|File| SHARD["Thread-Local Entry Shard"]
    end

    DEV1 --> Traverse
    DEV2 --> Traverse
    SHARD --> MERGE["Merge & Sort by RelativePath"]
    MERGE --> DIFF{"CompareVariant"}
    DIFF -->|FileTimeAndSize| TS["Compare size + abs(mtime diff) <= toleranceMs"]
    DIFF -->|FileSize| SZ["Compare size only"]
    DIFF -->|FileContent| HASH["Short-circuit size mismatch -> Parallel SHA-256"]
```

---

## 3. Default Settings & Client-Side Overrides

All defaults live in `tfm::file::ScanSettings` (`libs/FileCore/ScanSettings.h`) and are overridable at runtime and persisted to `scan_settings.cfg` inside the platform config directory:

| Setting | Type / Enum | Default Value | Allowed Range / Notes |
| :--- | :--- | :--- | :--- |
| `concurrencyMode` | `ConcurrencyMode` | `AutoByDevice` | `AutoByDevice`, `Fixed` |
| `fixedParallelOps` | `std::uint32_t` | `4U` | `[1, 64]` (used when `Fixed`) |
| `ssdParallelOps` | `std::uint32_t` | `4U` | `[1, 64]` |
| `hddParallelOps` | `std::uint32_t` | `1U` | `[1, 64]` (avoids seek thrashing) |
| `networkParallelOps` | `std::uint32_t` | `8U` | `[1, 64]` (hides SMB/NAS RTT) |
| `unknownParallelOps` | `std::uint32_t` | `2U` | `[1, 64]` |
| `deviceOverrides` | `std::map<std::string, std::uint32_t>` | `{}` | Key = `DeviceRootId`, value `[1, 64]` |
| `compareVariant` | `CompareVariant` | `FileTimeAndSize` | `FileTimeAndSize`, `FileSize`, `FileContent` |
| `mtimeToleranceMs` | `std::int64_t` | `2000` | `[0, 60000]` ms (FAT32/SMB 2s granularity) |
| `symlinkPolicy` | `SymlinkPolicy` | `Skip` | `Skip`, `FollowDirect` (never follows cycles) |
| `maxDepth` | `std::size_t` | `32U` | `[0, 256]` |
| `includeHidden` | `bool` | `false` | `false` / `true` |
| `ignoreGlobs` | `std::vector<std::string>` | `{}` | Non-regex `*` / `?` patterns |

**Resolution Precedence for a Root's Concurrency Cap:**
1. Explicit per-device override in `deviceOverrides[deviceRootId]` (if present)
2. If `concurrencyMode == Fixed`: `fixedParallelOps`
3. Otherwise (`AutoByDevice`): lookup by `StorageKind` (`LocalSsd`, `LocalHdd`, `NetworkShare`, `Unknown`)
4. Always clamped to `[1U, 64U]`.

---

## 4. Deliverables & Exact File List

| Step | Production Files | Companion Tests |
| :--- | :--- | :--- |
| **1** | `libs/FileCore/FileTypes.{h,cpp}`, `libs/FileCore/IFileSystem.h`, `libs/FileCore/ScanSettings.{h,cpp}`, `libs/FileCore/CMakeLists.txt` | `tests/FileCoreTests/TestScanSettings.cpp`, `tests/TestSupport/MockFileSystem.{h,cpp}` |
| **2** | `libs/FileCore/LocalFileSystem.{h,cpp}` (Win32 `FindFirstFileExW` / POSIX `readdir`+`fstatat` + `resolveDeviceRoot`) | `tests/FileCoreTests/TestLocalFileSystem.cpp` |
| **3** | `libs/FileCore/FileScanner.{h,cpp}` (parallel intra-tree traversal, device grouping, `CompareVariant` + parallel content hashing) | `tests/FileCoreTests/TestFileScanner.cpp`, `tests/FileCoreTests/TestParallelScannerConcurrency.cpp` |
| **4** | `libs/FileManagerQt/FileManagerController.{h,cpp}` (settings ownership, persistence, `scanMulti` integration) | `tests/FileManagerQtTests/TestFileManagerQt.cpp` |
| **5** | `apps/gui-qt/ScanSettingsDialog.{h,cpp}`, `apps/gui-qt/MainWindow.{h,cpp}`, `apps/gui-qt/CMakeLists.txt` | `tests/FileManagerQtTests/TestFileManagerQt.cpp` |
| **6** | `apps/cli/CliTypes.h`, `apps/cli/CliParser.{h,cpp}`, `apps/cli/CliApp.{h,cpp}`, `apps/tui/TuiState.{h,cpp}`, `apps/tui/TuiApp.{h,cpp}` | `tests/CliTuiTests/TestCliApp.cpp`, `tests/CliTuiTests/TestTuiApp.cpp` |
| **7** | `docs/future_features.md` (mark section complete) | Full CTest + static verification scripts + sanitizers |

---

## 5. Step-by-Step Implementation Plan (Verifiable Goals)

### Step 0 — Baseline & Characterization Lock
- Run full CTest suite (`scripts/Build.ps1 -Config RelWithDebInfo -RunTests`) to confirm a 100% green baseline before editing.
- Audit existing `TestFileScanner.cpp` to ensure sequential `FileScanner::scan()` and 2-arg `diffSnapshots()` contracts are locked and never weakened.
- **Verify:** `ctest --test-dir build --output-on-failure` passes 100%.

### Step 1 — Core Domain Types, `IFileSystem` Extensions & `ScanSettings` (`libs/FileCore`)
- **`FileTypes.h`:** Add `StorageKind` (`Unknown`, `LocalSsd`, `LocalHdd`, `NetworkShare`), `DeviceRootInfo` (`std::string deviceId`, `StorageKind storageKind`), `ListOrder` (`Sorted`, `Unsorted`), `SymlinkPolicy` (`Skip`, `FollowDirect`), `CompareVariant` (`FileTimeAndSize`, `FileSize`, `FileContent`).
- **`IFileSystem.h`:** Add two backward-compatible virtual methods with safe default implementations (zero breakage for existing mocks):
  - `resolveDeviceRoot(std::string_view path, DeviceRootInfo& outInfo) const` (default returns `{"default", StorageKind::Unknown}`).
  - `listDirFast(std::string_view dirPath, ListOrder order, SymlinkPolicy symlinks, std::vector<DirEntry>& outEntries) const` (default delegates to `listDir`).
- **`ScanSettings.{h,cpp}`:**
  - Define `ConcurrencyMode`, `ScanSettings`, `clampParallelOps()`, `resolveOpsForDevice(const DeviceRootInfo&)`, `toScanOptions()`.
  - Implement atomic `load(fs, path)` / `save(fs, path)` using `IFileSystem::writeAtomic` (strict line-by-line key=value parser, zero `std::regex`, bounds-clamped values, rejects invalid keys/malformed integers safely).
- **`MockFileSystem.{h,cpp}`:** Add `setDeviceRoot(prefix, DeviceRootInfo)`, thread-safety (`mutable std::mutex`) for concurrent `listDir`/`readBytes` tests, and per-path error/delay injection for fault-injection & concurrency tests.
- **Verify:** `TestScanSettings` passes MC/DC vectors for `resolveOpsForDevice` precedence, clamping `[1, 64]`, and save/load round-trip + malformed-config resilience.

### Step 2 — Native OS Fast Enumeration & Device Detection (`LocalFileSystem`)
- **Windows (`_WIN32`):**
  - `listDirFast`: Implement using `FindFirstFileExW(pattern, FindExInfoBasic, &data, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH)` wrapped in an RAII handle guard (no raw `HANDLE` leaks). Skip `.` and `..`; skip reparse points when `SymlinkPolicy::Skip`; convert `FILETIME` directly to UTC epoch ms without extra `stat` calls.
  - `resolveDeviceRoot`: Detect UNC prefix -> `StorageKind::NetworkShare`; otherwise `GetVolumePathNameW` + `GetDriveTypeW` (`DRIVE_REMOTE` -> `NetworkShare`; local fixed volume -> `DeviceIoControl` `IOCTL_STORAGE_QUERY_PROPERTY` `StorageDeviceSeekPenaltyProperty` with safe fallback to `Unknown`).
- **Linux / POSIX (`!_WIN32`):**
  - `listDirFast`: Implement using `opendir` / `readdir` (RAII `DIR*` guard) + `fstatat(dirfd(dir), name, &st, AT_SYMLINK_NOFOLLOW)`. Respect `SymlinkPolicy::Skip` via `S_ISLNK`.
  - `resolveDeviceRoot`: Call `stat(path, &st)` for `st_dev` (`"dev:" + std::to_string(st.st_dev)`) and `statfs` (`NFS_SUPER_MAGIC`, `SMB_SUPER_MAGIC`, `CIFS_MAGIC_NUMBER`, `FUSE_SUPER_MAGIC` -> `NetworkShare`; otherwise fallback `Unknown`).
- Only sort `outEntries` when `ListOrder::Sorted` is requested. Keep `LocalFileSystem::listDir` calling `listDirFast(..., ListOrder::Sorted, SymlinkPolicy::Skip, ...)`.
- **Verify:** `TestLocalFileSystem` validates native listing matches `std::filesystem`, respects `ListOrder::Unsorted` vs `Sorted`, skips symlinks when `SymlinkPolicy::Skip`, and resolves a non-empty `DeviceRootInfo` on the host OS.

### Step 3 — Parallel Intra-Tree Scanner & Comparison Variants (`FileScanner`)
- **Backward Compatibility:** Keep existing `FileScanner::scan(fs, rootDir, options, cancel, outEntries)` intact.
- **Additive Parallel APIs (`FileScanner.h` / `FileScanner.cpp`):**
  - `struct ScanRootResult { std::string rootDir; DeviceRootInfo device; FileError error; std::vector<ScannedEntry> entries; };`
  - `struct ScanProgress { std::uint64_t dirsVisited; std::uint64_t filesFound; std::string currentDir; };`
  - `using ScanProgressFn = std::function<void(const ScanProgress&)>;`
  - `FileScanner::scanWithSettings(fs, rootDir, settings, cancel, outEntries, progressFn = {})`: single-root parallel scan using the resolved device cap.
  - `FileScanner::scanMulti(fs, rootDirs, settings, cancel, outResults, progressFn = {})`:
    1. Resolves `DeviceRootInfo` for every root and groups roots by `deviceId`.
    2. Launches one device-group coordinator per distinct `DeviceRootId` (concurrently across devices).
    3. Within each device group, runs `N = settings.resolveOpsForDevice(device)` worker threads (or runs inline on caller thread when `N == 1` to avoid thread spawn overhead) sharing a bounded `std::deque<DirWorkItem>` (`kMaxQueuedDirs = 65536U`; if full, worker processes subdirs inline to prevent deadlock).
    4. Tracks `inFlightCount`; terminates cleanly when `queue.empty() && inFlightCount == 0U` or `cancel.isCanceled()`.
    5. Each worker writes to its own `std::vector<ScannedEntry>` shard (zero lock contention), merged and sorted deterministically by `RelativePath` at the end.
    6. Subdirectory `listDirFast` errors (`PermissionDenied`, `IoError`) skip only that unreadable subtree without aborting or hanging sibling workers.
  - **Comparison Variants (`CompareOptions` + `diffSnapshots` overload):**
    - `CompareVariant::FileTimeAndSize`: flags `Modified` if `sizeBytes` differs OR `abs(oldMtime - newMtime) > toleranceMs` (using safe overflow-free subtraction).
    - `CompareVariant::FileSize`: flags `Modified` only if `sizeBytes` differs.
    - `CompareVariant::FileContent`: short-circuits to `Modified` if `sizeBytes` differs; for equal-sized pairs, computes SHA-256 via `ContentHasher::hashFile` in parallel respecting per-device concurrency caps and `CancelToken`.
- **Verify:**
  - `TestFileScanner`: characterization tests pass unchanged; new tests verify `FileTimeAndSize` (tolerance boundary MC/DC: `diff == tolerance`, `diff == tolerance + 1`), `FileSize`, and `FileContent` (same size/different bytes, same size/same bytes, size short-circuit).
  - `TestParallelScannerConcurrency`: multi-device concurrency test (verifies HDD device never exceeds cap=1 active `listDir` while Network device runs >1 concurrently), mid-scan cancellation wakeup, subdirectory fault injection (zero hangs), and deterministic sorted output identical to sequential scan.

### Step 4 — Tier 2 Controller Integration (`libs/FileManagerQt`)
- Update `FileManagerController`:
  - Add `tfm::file::ScanSettings scanSettings_{};` loaded from `PlatformPaths::configDir() + "/scan_settings.cfg"` on init (if present) and saved atomically on update.
  - Expose `scanSettings()`, `updateScanSettings(const tfm::file::ScanSettings&)`, and `detectedDevices()`.
  - Update `scanAllSources()` and `scanDirectory()` to call `FileScanner::scanMulti` / `FileScanner::scanWithSettings` with `scanSettings_` and stream throttled `ScanProgress` updates into `TaskTracker::updateProgress(...)`.
- **Verify:** `TestFileManagerQt` updates `ScanSettings`, runs `scanAllSources()` across 2 mock roots on different simulated devices, and verifies settings persist and apply cleanly.

### Step 5 — Tier 3 GUI Settings Dialog (`apps/gui-qt`)
- **`ScanSettingsDialog.{h,cpp}`:**
  - **Performance Group:** Concurrency mode (`Auto by Device` / `Fixed`), `QSpinBox` (`1..64`) for Fixed, SSD, HDD, Network, Unknown defaults, and per-device override table populated from `controller_.detectedDevices()`.
  - **Comparison & Traversal Group:** Compare variant combo (`File Time & Size`, `File Size`, `File Content`), mtime tolerance spinbox (`0..60000 ms`), symlink policy combo (`Skip`, `Follow Direct`), max depth spinbox (`0..256`), include hidden checkbox, and ignore globs text edit.
  - **Buttons:** `Reset to Defaults`, `Cancel`, `OK`.
- **`MainWindow.{h,cpp}`:** Add `Scan Settings...` toolbar action opening `ScanSettingsDialog`.
- **Verify:** Offscreen `TestFileManagerQt` test instantiates `ScanSettingsDialog`, modifies settings, accepts the dialog, and verifies `FileManagerController::scanSettings()` reflects the new values.

### Step 6 — Tier 3 CLI & TUI Parity (`apps/cli`, `apps/tui`)
- **`apps/cli` (`CliTypes.h`, `CliParser.{h,cpp}`, `CliApp.{h,cpp}`):**
  - Add `scan` flags: `--threads <auto|1..64>`, `--device-threads <root=N>` (repeatable), `--compare <time-size|size|content>`, `--mtime-tolerance <ms>`, `--max-depth <N>`, `--include-hidden`, `--ignore <glob>` (repeatable).
  - Use `FileScanner::scanMulti` in `CliApp::runScan` so multi-directory CLI scans get full device-grouped parallel traversal.
- **`apps/tui` (`TuiState.{h,cpp}`, `TuiApp.{h,cpp}`):**
  - Surface active `ScanSettings` summary (concurrency mode, compare variant) and support toggling compare mode / thread cap cleanly.
- **Verify:** `TestCliApp` tests all new flags (valid + invalid range -> `UsageError`) and multi-dir parallel scan; `TestTuiApp` verifies settings state updates.

### Step 7 — Full Verification Gate & Documentation
- Update [future_features.md](future_features.md) status to *Done*.
- Run full verification gate:
  - `scripts/Build.ps1 -Config RelWithDebInfo -RunTests` (0 warnings under `/W4 /WX`, 100% CTest pass)
  - `python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files <changed_files> --strict`
  - `python3 scripts/verify_function_lengths.py libs tests`
  - `python3 scripts/verify_type_conversions.py libs tests`
  - `python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict`

---

## 6. Key Safety & Regression Guardrails

- **No Deadlocks:** Lock acquisition order is strictly `queueMutex` only (never hold `queueMutex` while calling `IFileSystem`, `progressFn`, or `TaskTracker`). Bounded queue overflow falls back to inline traversal.
- **Zero Qt in Tier 1:** `ScanSettings`, `DeviceRootInfo`, `FileScanner`, and `LocalFileSystem` remain pure C++17 (`enforce_zero_qt`).
- **Deterministic Output:** Thread-local shards are merged and sorted by `RelativePath` before returning, guaranteeing identical output regardless of thread count or OS scheduling order.
- **Zero Test Erosion:** All existing `FileScanner`, `LocalFileSystem`, `FileManagerQt`, and `CliApp` tests must pass unmodified.
