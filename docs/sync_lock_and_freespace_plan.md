# Detailed Implementation Plan: Directory Lockfiles & Pre-Flight Free-Space Check

> Parent roadmap: [future_features.md](future_features.md) | Sync transports spec: [sync_transports_v1.md](protocols/sync_transports_v1.md)

## 1. Objective & Architectural Constraints

Prevent concurrent multi-host sync corruption on shared SMB/USB storage via atomic **`.tfm.lock` directory lockfiles** (with stale-lock recovery and RAII cleanup) and prevent mid-sync disk exhaustion via **pre-flight free-space verification** before copying any bytes.

### Non-Negotiable Invariants
- **Atomic Exclusive Lock Creation (No TOCTOU Race):** `.tfm.lock` acquisition uses OS-level atomic exclusive creation (`CreateFileW(..., CREATE_NEW, ...)` on Win32; `open(..., O_CREAT | O_EXCL | O_CLOEXEC)` on POSIX) behind `IFileSystem::createFileExclusive()`. Never check `exists()` then write.
- **RAII Lock Lifetime & Stale Recovery:** `DirectoryLock` is move-only and automatically releases `.tfm.lock` in its `noexcept` destructor on normal completion, error, or early return. Abandoned locks older than `lockStaleAfterMs` (relative to injected `nowEpochMs`) are safely broken and re-acquired.
- **Zero-Heap Pre-Flight Space Accounting (CERT ERR55-CPP):** `FreeSpaceChecker::computeRequiredBytes()` is `noexcept` with overflow-saturated `std::uint64_t` math and zero heap allocations (`ZeroHeapGuard` verified).
- **Scanner Isolation:** `.tfm.lock` is excluded from `SyncEngine::scanDir()` and `LocalFolderSyncChannel::scanRecursive()` so lockfiles are never synced, versioned, or deleted as user files.
- **Backward Compatibility:**
  - `IFileSystem::queryFreeSpace()`, `IFileSystem::createFileExclusive()`, and `ISyncChannel` lock/space hooks provide backward-compatible default implementations.
  - New `SyncError` enumerators (`Locked`, `InsufficientSpace`) and `SyncConfig` fields are appended at the end.

---

## 2. System Architecture

### ASCII Diagram: Sync Pre-Flight Lock & Free-Space Gate

```
+-------------------------------------------------------------------------------+
|              DIRECTORY LOCKFILES & PRE-FLIGHT FREE-SPACE CHECK                |
|                                                                               |
|  SyncEngine::syncOnce()                                                       |
|       │                                                                       |
|       ▼  1. Acquire Exclusive RAII Locks (if config.enableLockfiles)          |
|  [DirectoryLock]                                                              |
|   • Local:  localFs.createFileExclusive("<localRoot>/.tfm.lock", meta)        |
|   • Remote: channel.acquireRemoteLock(nodeId, nowEpochMs, lockStaleAfterMs)   |
|   • AlreadyExists? Check acquiredMs age >= lockStaleAfterMs -> break & retry  |
|   • Active lock held by peer -> return SyncError::Locked (no mutations!)      |
|       │                                                                       |
|       ▼  2. Scan & Compute Filtered 3-Way SyncPlan                            |
|  [SyncPlanner::planFiltered()]                                                |
|       │                                                                       |
|       ▼  3. Pre-Flight Free-Space Check (if config.enableFreeSpaceCheck)      |
|  [FreeSpaceChecker] (noexcept 0-heap saturated byte sum)                      |
|   • requiredLocal  = sum(PullFile + KeepBoth) - permanentOverwrites + margin  |
|   • requiredRemote = sum(PushFile)            - permanentOverwrites + margin  |
|   • localFree  < requiredLocal  OR remoteFree < requiredRemote                |
|       -> abort cleanly -> release RAII locks -> SyncError::InsufficientSpace  |
|       │                                                                       |
|       ▼  4. Execute SyncPlan (Inline or Chunked Streaming)                    |
|       │                                                                       |
|       ▼  5. RAII Destructors Release Local & Remote `.tfm.lock`               |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Lock Acquisition & Pre-Flight Decision Flow

```mermaid
flowchart TD
    START["SyncEngine::syncOnce()"] --> LOCK["Acquire Local & Remote .tfm.lock (O_EXCL / CREATE_NEW)"]
    LOCK -->|AlreadyExists & Fresh| ERR_LOCK["Abort -> SyncError::Locked"]
    LOCK -->|AlreadyExists & Stale| BREAK["Remove Stale .tfm.lock & Retry Once"]
    BREAK --> LOCK
    LOCK -->|Acquired| PLAN["Scan & SyncPlanner::planFiltered()"]
    PLAN --> SPACE["FreeSpaceChecker: Compare Required vs queryFreeSpace()"]
    SPACE -->|Insufficient| ERR_SPACE["Release RAII Locks -> SyncError::InsufficientSpace"]
    SPACE -->|Sufficient| EXEC["Execute SyncPlan Transfers"]
    EXEC --> UNLOCK["RAII ~DirectoryLock() & releaseRemoteLock()"]
```

---

## 3. Data Model & API Design

### 3.1 `libs/FileCore/IFileSystem.h`, `LocalFileSystem`, `MockFileSystem`

Add two backward-compatible virtual methods to `IFileSystem`:
```cpp
[[nodiscard]] virtual FileError createFileExclusive(std::string_view path,
                                                    const std::vector<std::uint8_t>& data);

[[nodiscard]] virtual FileError queryFreeSpace(std::string_view path,
                                               std::uint64_t& outFreeBytes) const;
```
- `LocalFileSystem::createFileExclusive()`: Win32 `CreateFileW(..., CREATE_NEW, ...)` / POSIX `open(..., O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644)` returning `FileError::AlreadyExists` on collision.
- `LocalFileSystem::queryFreeSpace()`: `std::filesystem::space(toFsPath(path), ec).available`.
- `MockFileSystem`: `setFreeSpaceBytes(prefix, bytes)` for deterministic offline space-exhaustion tests; atomic `createFileExclusive()` under `mutex_`.

### 3.2 `libs/SyncCore/DirectoryLock.{h,cpp}`

- Lockfile format (`<root>/.tfm.lock`, UTF-8 key=value, max 1 KiB):
  ```text
  nodeId=nodeA
  acquiredMs=1700000000000
  staleAfterMs=1800000
  ```
- `DirectoryLock::acquire(fs, rootDir, nodeId, nowEpochMs, staleAfterMs, outLock)`:
  - Calls `fs.createFileExclusive(lockPath, payload)`.
  - On `FileError::AlreadyExists`: parses `acquiredMs`; if `staleAfterMs > 0 && nowEpochMs > acquiredMs && (nowEpochMs - acquiredMs) >= staleAfterMs`, removes stale `.tfm.lock` and retries `createFileExclusive()` once.
  - Returns `SyncError::Locked` if still held.
- Move-only RAII destructor calls `release()` (`noexcept`).

### 3.3 `libs/SyncCore/FreeSpaceChecker.{h,cpp}`

```cpp
struct SpaceRequirement final {
    std::uint64_t localBytes{0U};
    std::uint64_t remoteBytes{0U};
};

class FreeSpaceChecker final {
public:
    [[nodiscard]] static SpaceRequirement computeRequired(
        const SyncPlan& plan,
        DeletionPolicy deletionPolicy,
        ConflictPolicy conflictPolicy,
        std::uint64_t safetyMarginBytes = 0U) noexcept;

    [[nodiscard]] static SyncError verify(
        const tfm::file::IFileSystem& localFs,
        std::string_view localRoot,
        const ISyncChannel& channel,
        const SyncPlan& plan,
        const SyncConfig& config);
};
```
- Uses saturated addition (`addSat`) to eliminate `uint64_t` overflow on adversarial manifest sizes.
- When `required.localBytes == 0U`, skips local `queryFreeSpace()` (no writes needed locally); same for remote.

### 3.4 `SyncTypes.h`, `ISyncChannel.h`, `LocalFolderSyncChannel`, `SyncEngine`
- Append `Locked` and `InsufficientSpace` to `SyncError`.
- Append `enableLockfiles{true}`, `lockStaleAfterMs{1800000}`, `enableFreeSpaceCheck{true}`, `freeSpaceMarginBytes{0U}` to `SyncConfig`.
- Add `acquireRemoteLock()`, `releaseRemoteLock()`, `queryRemoteFreeSpace()` to `ISyncChannel`, implemented by `LocalFolderSyncChannel` using `DirectoryLock` and `fs_.queryFreeSpace()`.
- In `SyncEngine::syncOnce()`: acquire local & remote locks via RAII guards before scanning, run `FreeSpaceChecker::verify()` after planning and before executing any transfer.

---

## 4. Step-by-Step Implementation Plan

### Step 1: Implement `IFileSystem` Extensions (`createFileExclusive`, `queryFreeSpace`), `DirectoryLock`, and `FreeSpaceChecker`
- **Files:**
  - `libs/FileCore/FileTypes.h` (verify `FileError::AlreadyExists` exists; add if absent)
  - `libs/FileCore/IFileSystem.h`, `LocalFileSystem.{h,cpp}`, `tests/TestSupport/MockFileSystem.{h,cpp}`
  - `libs/SyncCore/SyncTypes.h`, `DirectoryLock.{h,cpp}`, `FreeSpaceChecker.{h,cpp}` (registered in `libs/SyncCore/CMakeLists.txt`)
  - `tests/SyncCoreTests/TestSyncLockAndSpace.cpp` (registered in `tests/SyncCoreTests/CMakeLists.txt`)
- **Verify:**
  - `ZeroHeapGuard` verifies 0 heap allocations in `FreeSpaceChecker::computeRequired()`.
  - Unit tests cover exclusive lock acquisition, double-acquire returning `SyncError::Locked`, RAII release on scope exit, stale lock breaking after `staleAfterMs`, fresh lock preservation, `uint64_t` overflow saturation, and pre-flight space rejection on both local and remote destinations.

### Step 2: Integrate Locks & Pre-Flight Free-Space Check into `ISyncChannel`, `LocalFolderSyncChannel`, `SyncEngine`, and Protocol Spec
- **Files:**
  - `libs/SyncCore/ISyncChannel.h`, `LocalFolderSyncChannel.{h,cpp}`, `SyncEngine.cpp`
  - `docs/protocols/sync_transports_v1.md` (document `.tfm.lock` format & stale recovery)
- **Verify:**
  - Extend `tests/SyncCoreTests/TestSyncEngine.cpp`:
    - Pre-existing fresh `.tfm.lock` on `/remote` aborts `syncOnce()` with `SyncError::Locked` and zero mutations.
    - Stale `.tfm.lock` on `/remote` is broken, sync succeeds, and `.tfm.lock` is removed on completion.
    - Insufficient free space on `/remote` (`fs.setFreeSpaceBytes("/remote", 4U)`) aborts `syncOnce()` with `SyncError::InsufficientSpace` before copying any files and releases both locks cleanly.

### Step 3: CLI (`tfm-cli sync once`) & Qt6 GUI (`FileManagerController` & `SyncFilterDialog`) Integration
- **Files:**
  - `apps/cli/CliTypes.h`, `CliParser.cpp`, `CliApp.cpp`: add `--no-lock`, `--lock-stale-sec <N>`, `--no-space-check`, `--space-margin-mb <N>` flags and clear diagnostics for `Locked` / `InsufficientSpace`.
  - `libs/FileManagerQt/FileManagerController.{h,cpp}` & `apps/gui-qt/SyncFilterDialog.{h,cpp}`: expose lockfile and pre-flight free-space checkboxes forwarded into `SyncConfig`.
- **Verify:**
  - Extend `tests/CliTuiTests/TestCliParser.cpp`, `TestCliApp.cpp`, and `tests/FileManagerQtTests/TestFileManagerQt.cpp`.

### Step 4: Full Verification & Compliance Gate
- **Checks:**
  - Full `RelWithDebInfo` build with `/W4` + `/WX` (zero warnings).
  - Full CTest suite (100% pass, including `TestFileManagerQt`).
  - All 4 static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`).
  - Mark **Directory Lockfiles & Pre-Flight Free-Space Check** as *Done* in [future_features.md](future_features.md).

---

## 5. Risk & Edge-Case Matrix

| Edge Case | Mitigation | Test Coverage |
| :--- | :--- | :--- |
| Two hosts acquire `.tfm.lock` simultaneously | Atomic OS `O_EXCL` / `CREATE_NEW` via `createFileExclusive()` | `TestSyncLockAndSpace` double-acquire test |
| Crashed process leaves orphaned `.tfm.lock` | Stale age check (`nowEpochMs - acquiredMs >= lockStaleAfterMs`) breaks & retries | `TestSyncLockAndSpace` + `TestSyncEngine` stale-lock test |
| Malformed / truncated `.tfm.lock` file | Treated as unbreakable unless `staleAfterMs == 0` (safe conservative default) | `TestSyncLockAndSpace` malformed-lock test |
| `.tfm.lock` picked up by sync directory scanner | Added to `isSyncMetaDir()` and `isInternalSyncDir()` | `TestSyncEngine` active-sync test |
| `SyncPlan` has huge sizes summing past `UINT64_MAX` | Saturated addition `addSat()` in `FreeSpaceChecker::computeRequired()` | `TestSyncLockAndSpace` overflow saturation test |
| Destination disk full before copy starts | `FreeSpaceChecker::verify()` aborts before any transfer & releases RAII locks | `TestSyncEngine` insufficient-space test |
| Lock released on error / early return | RAII `DirectoryLock` destructor + remote `RemoteLockGuard` | `TestSyncEngine` error-path cleanup test |
