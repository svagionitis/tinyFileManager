# Power-Cut File Protection Implementation Plan

> Related roadmap: [future_features.md](future_features.md) | [implementation_plan.md](implementation_plan.md) | [security_audit.md](security_audit.md)

## 1. Objective & Design Stance

Upgrade `tinyFileManager` from **process-crash safety** to **strict power-cut durability** across Linux (POSIX) and Windows (Win32).

Because the project is in early development, **no backward-compatibility shims, legacy overloads, or silent no-op defaults are kept**:
- `IFileSystem` enforces durability barriers as **pure virtual (`= 0`)** methods so every implementation and test mock models barriers explicitly.
- `FileError` gains a dedicated `SyncFailed` enumerator to distinguish `fsync`/`FlushFileBuffers` failures from generic `IoError`.
- `RenamerEngine::applyPlan()` is updated **in place** to take `journalPath` directly instead of maintaining two parallel apply APIs.
- Every durable write path (`LocalFileSystem::writeAtomic`, `createFileExclusive`, `renameFile`, `removeFile`, `StreamingCopier`, `SqliteCatalogStore`) enforces disk barriers unconditionally.

### Current Durability Gaps

| Subsystem | Current Behavior | Power-Cut Vulnerability |
| :--- | :--- | :--- |
| [LocalFileSystem::writeAtomic()](../libs/FileCore/LocalFileSystem.cpp#L652-L699) | Writes `.tfm-tmp-<pid>-<seq>`, calls `std::ofstream::flush()`, swaps via `atomicReplace()` | `ofstream::flush()` flushes userspace buffers only — **no `fsync()` / `FlushFileBuffers()`**; power cut after rename can leave a 0-byte or corrupted file |
| [atomicReplace()](../libs/FileCore/LocalFileSystem.cpp#L92-L108), `renameFile()`, `removeFile()` | Calls `std::rename()` / `fs::remove()` on POSIX | **No parent-directory `fsync()`** on POSIX; directory entry updates can vanish after power loss |
| [StreamingCopier](../libs/FileCore/StreamingCopier.cpp) | Stages chunks into `.tfm-part`, verifies SHA-256, renames to destination | **No `syncFile(.tfm-part)`** before promotion; checkpoint write error is ignored (`(void)`) |
| [RenamerEngine::applyPlan()](../libs/FileCore/RenamerEngine.h#L115) | In-memory reverse rollback only | Power cut mid-batch leaves **half-renamed files** with no persistent journal for restart recovery |
| Orphaned temp files | No cleanup | Power cut leaves `.tfm-tmp-*` files on disk indefinitely |
| [SqliteCatalogStore](../libs/MediaCore/SqliteCatalogStore.cpp#L73) | `PRAGMA journal_mode=WAL; PRAGMA foreign_keys=ON;` | Relies on SQLite compile-time default instead of explicit `PRAGMA synchronous=FULL;` |

### Non-Negotiable Invariants
- **Tier 1 Pure C++17 (Zero Qt) & Cross-Platform:** All durability primitives live in `libs/FileCore` and compile/run cleanly on Linux (POSIX) and Windows (Win32).
- **RAII Descriptors & Strict Safety:** Raw OS descriptors/handles wrapped in `PosixFdGuard` / `WinHandleGuard` (zero raw `new`/`delete`), strict `<cstdint>` / `<cstddef>` IWYU, explicit `static_cast`, zero `std::regex`, function names `< 30` chars, bounded journal sizes (`<= 512 KiB`, `<= 4096` ops).
- **Deterministic Offline Verification:** `MockFileSystem` enforces and records exact barrier ordering (`CreateTmp -> Write -> SyncFile -> Rename -> SyncDir`) and simulates mid-operation power cuts via fault injection.

---

## 2. Architecture & Write-Barrier Protocol

### ASCII Diagram: Unconditional Power-Cut Durability Pipeline

```
+-------------------------------------------------------------------------------+
|                      POWER-CUT FILE PROTECTION PIPELINE                       |
|                                                                               |
|  [1. Durable Single-File Write (LocalFileSystem::writeAtomic)]                |
|     open(.tfm-tmp-<pid>-<seq>, O_CREAT|O_EXCL / CREATE_NEW)                   |
|       -> looped write() / WriteFile() (EINTR & short-write safe)              |
|       -> fsync(fd) / FlushFileBuffers(hFile)   [Barrier 1: file data+inode]   |
|       -> close(fd) / CloseHandle(hFile)                                       |
|       -> rename() / MoveFileExW(REPLACE_EXISTING | WRITE_THROUGH)             |
|       -> POSIX: syncDir(parent)                [Barrier 2: directory entry]   |
|                                                                               |
|  [2. Durable Staged Copy (StreamingCopier)]                                   |
|     writeRange(.tfm-part) -> checkpoint (checked!) -> SHA-256 verify          |
|       -> syncFile(.tfm-part) -> renameFile(.tfm-part -> dst) -> remove(.meta) |
|                                                                               |
|  [3. Transactional Batch Rename (RenamerEngine::applyPlan + RenameJournal)]   |
|     writeAtomic(rename_journal.json)                                          |
|       -> for each move: renameFile() (includes POSIX dir sync)                |
|       -> removeFile(rename_journal.json) (includes POSIX dir sync)            |
|     On startup if rename_journal.json exists:                                 |
|       -> RenameJournal::recover(fs, path, Rollback | Resume)                  |
|                                                                               |
|  [4. Startup Hygiene (TempFileCleaner + LibraryWorkspace)]                    |
|     sweep stale .tfm-tmp-<pid>-* (>= minAgeMs, live PID skipped)              |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Durability & Recovery State Machine

```mermaid
flowchart TD
    W1["1. Create .tfm-tmp-pid-seq (O_EXCL / CREATE_NEW)"] --> W2["2. Looped write() / WriteFile()"]
    W2 --> W3["3. Barrier 1: fsync(fd) / FlushFileBuffers()"]
    W3 -->|Fail| WE["Close + unlink temp -> FileError::SyncFailed"]
    W3 -->|Ok| W4["4. Close handle + rename() / MoveFileExW(WRITE_THROUGH)"]
    W4 --> W5["5. Barrier 2 (POSIX): syncDir(parent)"]

    J1["RenamerEngine::applyPlan(plan, fs, journalPath)"] --> J2["Durable writeAtomic(rename_journal.json)"]
    J2 --> J3["Execute Moves (renameFile + dir sync)"]
    J3 --> J4{"Power Cut?"}
    J4 -->|No| J5["removeFile(journalPath) + dir sync"]
    J4 -->|Yes, on Restart| J6["RenameJournal::recover(Rollback | Resume)"]
```

---

## 3. Detailed Component Design

### 3.1 `FileError` & Pure-Virtual `IFileSystem` (`libs/FileCore/FileTypes.h`, `IFileSystem.h`)

- Add `FileError::SyncFailed` in [FileTypes.h](../libs/FileCore/FileTypes.h) for `fsync()` / `FlushFileBuffers()` / directory-sync failures.
- Add two **pure virtual (`= 0`)** methods to [IFileSystem.h](../libs/FileCore/IFileSystem.h):
  - `[[nodiscard]] virtual FileError syncFile(std::string_view path) = 0;`
  - `[[nodiscard]] virtual FileError syncDir(std::string_view dirPath) = 0;`
- Update `MockFileSystem` (and any inline test `IFileSystem` subclasses) directly to implement `syncFile()` and `syncDir()`.

### 3.2 `LocalFileSystem` OS Write Barriers (`libs/FileCore/LocalFileSystem.{h,cpp}`)

1. **POSIX (`Linux`):**
   - `writeAtomic()`: replace `std::ofstream` with RAII `PosixFdGuard` around `::open(tmpPath, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644)`. Loop `::write()` handling `EINTR` and partial writes. Call `::fsync(fd)` (retrying `EINTR`) before closing; on failure, close + unlink `tmpPath` and return `FileError::SyncFailed`. Swap via `atomicReplace(tmpPath, dstPath)`, then call `syncDir(parent)`.
   - `syncFile(path)`: `::open(path, O_RDONLY | O_CLOEXEC)` (fallback `O_WRONLY` if required) -> `::fsync(fd)` -> `::close(fd)`.
   - `syncDir(dirPath)`: `::open(dirPath, O_RDONLY | O_DIRECTORY | O_CLOEXEC)` -> `::fsync(dirFd)` -> `::close(dirFd)`.
   - `createFileExclusive()`: call `::fsync(fd)` before closing, then `syncDir(parent)`.
   - `renameFile()` & `removeFile()`: call `syncDir()` on destination parent (and source parent when moving across directories).
2. **Win32 (`Windows`):**
   - `writeAtomic()`: replace `std::ofstream` with RAII `WinHandleGuard` around `::CreateFileW(tmpPath, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr)`. Loop `::WriteFile()` in `<= 16 MiB` chunks, call `::FlushFileBuffers(hFile)` (returning `FileError::SyncFailed` + deleting temp on failure), close handle, then `::MoveFileExW(..., MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`.
   - `syncFile(path)`: `CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)` -> `FlushFileBuffers()`.
   - `syncDir(dirPath)`: validate directory exists (NTFS flushes directory metadata via `MOVEFILE_WRITE_THROUGH`).
   - `createFileExclusive()`: call `::FlushFileBuffers(hFile)` before closing.

### 3.3 `StreamingCopier` Mandatory Barrier (`libs/FileCore/StreamingCopier.cpp`)

- Check return value of `saveCheckpoint()` (`FileError`); abort copy if checkpoint persistence fails.
- After final chunk write and SHA-256 verification of `<dst>.tfm-part`:
  1. Call `fs.syncFile(partPath)`; return `FileError::SyncFailed` without promoting on failure.
  2. Call `fs.renameFile(partPath, dstPath)` (includes POSIX parent dir sync).
  3. Remove `<dst>.tfm-part.meta`.

### 3.4 Transactional `RenamerEngine` & `RenameJournal` (`libs/FileCore/RenameJournal.{h,cpp}`, `RenamerEngine.{h,cpp}`)

- Create `libs/FileCore/RenameJournal.{h,cpp}`:
  - `enum class JournalRecoveryMode : std::uint8_t { Rollback = 0U, Resume };`
  - `struct RenameJournalEntry final { std::string fromPath{}; std::string toPath{}; };`
  - `struct RenameJournal final { std::uint32_t version{1U}; std::uint64_t createdEpochMs{0U}; std::vector<RenameJournalEntry> moves{}; };`
  - `struct RecoveryReport final { bool ok{false}; std::size_t reverted{0U}; std::size_t resumed{0U}; std::size_t conflicts{0U}; };`
  - Hand-written bounded parser/serializer (`<= 512 KiB`, `<= 4096` moves, zero `std::regex`, rejects `..` traversal and NUL bytes).
  - `RenameJournal::recover(IFileSystem& fs, std::string_view journalPath, JournalRecoveryMode mode)`:
    - `Rollback`: walks `moves` in reverse; if `!fs.exists(from) && fs.exists(to)`, moves `to -> from`.
    - `Resume`: walks `moves` forward; if `fs.exists(from) && !fs.exists(to)`, moves `from -> to`.
    - Removes `journalPath` only when `conflicts == 0U`.
- Update `RenamerEngine::applyPlan()` **in place**:
  - `[[nodiscard]] static RenameResult applyPlan(const RenamePlan& plan, IFileSystem& fs, std::string_view journalPath = {});`
  - When `journalPath` is non-empty: durably writes `RenameJournal` before move 0, executes moves, and deletes `journalPath` on clean completion or clean rollback.

### 3.5 Orphaned Temp-File Sweeper (`libs/FileCore/TempFileCleaner.{h,cpp}`)

- `TempFileCleaner::sweep(IFileSystem& fs, std::string_view dirPath, std::int64_t nowEpochMs, std::int64_t minAgeMs = 3600000)`
- Matches exact `.tfm-tmp-<digits>-<digits>` filenames (zero `std::regex`), skips current live PID and files newer than `minAgeMs`, deletes stale orphans, and returns `SweepReport { std::size_t removedFiles; std::uint64_t reclaimedBytes; }`.

### 3.6 SQLite Explicit Sync Pragma (`libs/MediaCore/SqliteCatalogStore.cpp`)

- Change [SqliteCatalogStore.cpp](../libs/MediaCore/SqliteCatalogStore.cpp#L73) to:
  ```cpp
  "PRAGMA journal_mode=WAL; PRAGMA synchronous=FULL; PRAGMA foreign_keys=ON;"
  ```

### 3.7 Client Integration (`LibraryWorkspace`, `FileManagerController`, `tfm-cli`, `tfm-tui`)

- `LibraryWorkspace`: expose `pendingRenameJournalPath()`, `recoverRenameJournal(JournalRecoveryMode)`, and run `TempFileCleaner::sweep()` on `dataDir` at initialization.
- `tfm-cli doctor`: report pending `rename_journal.json` and orphaned `.tfm-tmp-*` counts; add `--recover rollback|resume` and `--clean-temp`.
- `FileManagerController` / `MainWindow`: surface pending journal recovery status on startup and wire `recoverRenameJournal()`.

---

## 4. Verification, Fault-Injection & MC/DC Test Plan

### 4.1 Step-by-Step Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | `FileError::SyncFailed`, pure-virtual `IFileSystem::syncFile`/`syncDir`, `LocalFileSystem` POSIX/Win32 barriers, `MockFileSystem` barrier log + fault injection | `TestFileCore` compiles with 0 warnings and passes real `LocalFileSystem` + `MockFileSystem` barrier-order & fault tests |
| **2** | `StreamingCopier` mandatory `syncFile` + checked checkpoint + `SqliteCatalogStore` `PRAGMA synchronous=FULL` | `TestFileCore` & `TestMediaCore` pass |
| **3** | `RenameJournal.{h,cpp}`, updated `RenamerEngine::applyPlan()`, `TempFileCleaner.{h,cpp}` | New `TestPowerCutProtection.cpp` passes MC/DC + simulated mid-batch power-cut tests |
| **4** | `LibraryWorkspace`, `tfm-cli doctor --recover|--clean-temp`, `FileManagerController` | Full CTest suite, ASan/UBSan, and all 4 static compliance scripts pass |

### 4.2 Edge-Case & Fault-Injection Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestPowerCutProtection.cpp` (`FileCoreTests`) | 1. **Strict Barrier Order:** `MockFileSystem` asserts exact sequence `WriteTemp -> SyncFile -> Rename -> SyncDir`.<br>2. **`SyncFailed` Fault Injection:** failing `syncFile()` aborts before rename, deletes `.tfm-tmp-*`, returns `FileError::SyncFailed`, and preserves existing target bytes.<br>3. **`StreamingCopier` Barrier:** `syncFile(.tfm-part)` failure prevents promotion and leaves destination intact; retry succeeds.<br>4. **Mid-Batch Power-Cut Simulation:** `applyPlan()` fails/stops after move `k` of `N` with `rename_journal.json` persisted; `recover(..., Rollback)` restores all `k` files; `recover(..., Resume)` finishes remaining `N - k` moves; repeated recovery is idempotent.<br>5. **Corrupt / Adversarial Journal:** malformed JSON, `> 512 KiB`, `> 4096` entries, or `..`/NUL paths rejected cleanly.<br>6. **TempFileCleaner Boundaries:** sweeps stale `.tfm-tmp-<pid>-<seq>`, skips current PID, skips recent files, ignores unrelated dotfiles (`.tmmignore`, `.actors`). |
| `TestLocalFileSystem.cpp` (`FileCoreTests`) | Real OS `writeAtomic()`, `syncFile()`, `syncDir()`, `createFileExclusive()`, and `renameFile()` smoke tests on Linux POSIX and Windows Win32. |
| `TestCliApp.cpp` & `TestFileManagerQt.cpp` | `tfm-cli doctor --recover rollback --clean-temp --json` and `FileManagerController::recoverRenameJournal()` end-to-end tests. |
