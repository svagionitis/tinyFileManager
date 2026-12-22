# Implementation Plan: Power-Cut Medium-Priority Gaps (3.1–3.4)

> Related docs: [power_cut_file_protection_audit.md](power_cut_file_protection_audit.md) | [power_cut_file_protection_plan.md](power_cut_file_protection_plan.md)

## 1. Scope & Problem Summary

With all 4 High-Priority gaps (2.1–2.4) resolved, this plan addresses the **4 Medium-Priority gaps** from Section 3 of [power_cut_file_protection_audit.md](power_cut_file_protection_audit.md):

| Gap | Subsystem | Defect | Target Files |
| :-: | :--- | :--- | :--- |
| **3.1** | `FileCore` | Case-only `.tfm-case-tmp` stranded if power cuts mid-step | [RenamerEngine.cpp](../libs/FileCore/RenamerEngine.cpp), [RenameJournal.h](../libs/FileCore/RenameJournal.h), [RenameJournal.cpp](../libs/FileCore/RenameJournal.cpp) |
| **3.2** | `FileCore` / `MediaCore` / `Cli` | `TempFileCleaner` is flat-only and `.tfm-tmp-*`-only | [TempFileCleaner.h](../libs/FileCore/TempFileCleaner.h), [TempFileCleaner.cpp](../libs/FileCore/TempFileCleaner.cpp), [LibraryWorkspace.cpp](../libs/MediaCore/LibraryWorkspace.cpp), [CliApp.cpp](../apps/cli/CliApp.cpp) |
| **3.3** | `SyncCore` | `pushChunk()` ignores meta error; `execPull()` never writes or validates `.tfm-part.meta` | [LocalFolderSyncChannel.cpp](../libs/SyncCore/LocalFolderSyncChannel.cpp), [SyncEngine.cpp](../libs/SyncCore/SyncEngine.cpp) |
| **3.4** | `MediaCore` / `Cli` | Raw WAL `.sqlite` backup copy; no `wal_checkpoint(TRUNCATE)` on close; no `PRAGMA quick_check` in `doctor` | [SqliteCatalogStore.h](../libs/MediaCore/SqliteCatalogStore.h), [SqliteCatalogStore.cpp](../libs/MediaCore/SqliteCatalogStore.cpp), [BackupRotator.h](../libs/MediaCore/BackupRotator.h), [BackupRotator.cpp](../libs/MediaCore/BackupRotator.cpp), [CliApp.cpp](../apps/cli/CliApp.cpp) |

---

## 2. Architecture & Data Flow

### ASCII Diagram: Medium-Priority Hardening Map

```
+-------------------------------------------------------------------------------+
|               POWER-CUT MEDIUM-PRIORITY HARDENING (3.1 - 3.4)                 |
|                                                                               |
|  [3.1 Case-Only Recovery]                                                     |
|    fromPath -> fromPath.tfm-case-tmp -> toPath                                |
|    On crash at .tfm-case-tmp:                                                 |
|      Rollback: .tfm-case-tmp -> fromPath  |  Resume: .tfm-case-tmp -> toPath  |
|                                                                               |
|  [3.2 Recursive Multi-Pattern TempFileCleaner]                                |
|    Iterative BFS/DFS (depth <= maxDepth, zero recursion, zero regex)          |
|    Patterns: .tfm-tmp-<pid>-<seq> + optional *.tfm-part / *.tfm-part.meta     |
|              + optional *.tfm-case-tmp (all age-gated)                        |
|                                                                               |
|  [3.3 Sync Chunked Checkpointing]                                             |
|    Push: writeRange(.tfm-part) -> checked writeAtomic(.tfm-part.meta)         |
|    Pull: validate .tfm-part.meta (size+sha256) before resume;                 |
|          writeRange(.tfm-part) -> checked writeAtomic(.tfm-part.meta)         |
|                                                                               |
|  [3.4 SQLite WAL Backup & Integrity]                                          |
|    close()        -> sqlite3_wal_checkpoint_v2(TRUNCATE) before sqlite3_close |
|    rotateSqlite() -> sqlite3_backup_* -> syncFile -> atomic rename to .bak.1  |
|    doctor         -> PRAGMA quick_check -> report catalogCheck ok/corrupt     |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Subsystem Interaction

```mermaid
flowchart TD
    G31["3.1 RenameJournalStore::recover()"] --> C1["Detect <fromPath>.tfm-case-tmp"]
    C1 --> C2["Rollback -> fromPath / Resume -> toPath"]

    G32["3.2 TempFileCleaner::sweepWithOptions()"] --> T1["Iterative bounded dir traversal"]
    T1 --> T2["Age-gated .tfm-tmp-*, .tfm-part(.meta), .tfm-case-tmp"]

    G33["3.3 SyncCore Chunked Transfer"] --> S1["LocalFolderSyncChannel: check writeAtomic(meta)"]
    G33 --> S2["SyncEngine::execPull: validate + persist meta"]

    G34["3.4 SQLite WAL Integrity"] --> Q1["SqliteCatalogStore::close(): wal_checkpoint(TRUNCATE)"]
    G34 --> Q2["SqliteCatalogStore::backupTo() + BackupRotator::rotateSqlite()"]
    G34 --> Q3["SqliteCatalogStore::quickCheck() -> tfm-cli doctor"]
```

---

## 3. Detailed Component Design

### 3.1 Case-Only Rename Recovery (`libs/FileCore/RenameJournal.{h,cpp}`, `RenamerEngine.cpp`)

1. Expose `static constexpr std::string_view kCaseTmpSuffix{".tfm-case-tmp"};` on `RenameJournalStore` and reuse it in `RenamerEngine::applyPlan()` so the staging suffix has a single source of truth.
2. In `RenameJournalStore::recover()`:
   - For each `RenameJournalEntry e`, compute `const std::string caseTmp{e.fromPath + std::string{kCaseTmpSuffix}};` and `const bool hasCaseTmp{fs.exists(caseTmp)};`.
   - **Rollback:**
     - If `!hasFrom && hasTo && !hasCaseTmp`: rename `to -> from` (`++reverted`).
     - Else if `!hasFrom && !hasTo && hasCaseTmp`: rename `caseTmp -> from` (`++reverted`).
     - Else if `(hasFrom && hasTo) || hasCaseTmp`: `++conflicts` (ambiguous state; keep journal).
   - **Resume:**
     - If `hasFrom && !hasTo && !hasCaseTmp`: rename `from -> to` (`++resumed`).
     - Else if `!hasFrom && !hasTo && hasCaseTmp`: rename `caseTmp -> to` (`++resumed`).
     - Else if `(hasFrom && hasTo) || hasCaseTmp`: `++conflicts`.

### 3.2 Recursive & Multi-Pattern `TempFileCleaner` (`libs/FileCore/TempFileCleaner.{h,cpp}`)

1. Add `struct SweepOptions final` to [TempFileCleaner.h](../libs/FileCore/TempFileCleaner.h):
   ```cpp
   struct SweepOptions final {
       std::int64_t minAgeMs{3600000};
       std::uint64_t livePid{0U};
       bool recursive{false};
       std::size_t maxDepth{32U};
       bool includePartFiles{false};
       bool includeCaseTmp{false};
   };
   ```
2. Add zero-heap, `noexcept` helper `TempFileCleaner::isArtifactFileName(std::string_view name, bool includePart, bool includeCaseTmp) noexcept`:
   - Checks suffix `".tfm-part"` or `".tfm-part.meta"` when `includePart == true` (requiring non-empty stem before suffix).
   - Checks suffix `".tfm-case-tmp"` when `includeCaseTmp == true` (requiring non-empty stem).
   - Zero `std::regex`, zero heap allocations (CERT ERR55-CPP).
3. Add `TempFileCleaner::sweepWithOptions(IFileSystem& fs, std::string_view dirPath, std::int64_t nowEpochMs, const SweepOptions& opts)`:
   - Uses an iterative worklist (`std::vector<DirFrame>` with `depth <= opts.maxDepth` and a hard cap `kMaxDirsVisited = 4096U` to prevent runaway scans).
   - For `.tfm-tmp-<pid>-<seq>`: protects `livePid` and files with `ageMs < safeMinAge`.
   - For `.tfm-part` / `.tfm-part.meta` / `.tfm-case-tmp`: protects files with `ageMs < safeMinAge`.
   - Preserves existing `TempFileCleaner::sweep(...)` overload unchanged (delegates to `sweepWithOptions` with flat `.tfm-tmp-*` defaults).
4. Wire `SweepOptions` with `recursive = true`, `includePartFiles = true`, `includeCaseTmp = true` into:
   - `LibraryWorkspace::sweepOrphanTempFiles()` (sweeps `dataDir_` subdirectories such as `scans/` and `backup/`).
   - `CliApp::runDoctor()` (`--clean-temp`).

### 3.3 Sync Chunked-Transfer Checkpointing (`libs/SyncCore/LocalFolderSyncChannel.cpp`, `SyncEngine.cpp`)

1. **`LocalFolderSyncChannel::pushChunk()`:**
   - Replace `static_cast<void>(fs_.writeAtomic(metaPath, metaBytes));` with:
     ```cpp
     if (fs_.writeAtomic(metaPath, metaBytes) != tfm::file::FileError::Ok) {
         return SyncError::IoError;
     }
     ```
2. **`SyncEngine::execPull()`:**
   - Before resuming from an existing `partPath` + `metaPath`, read and validate `metaPath` (`size=<totalSize>` and, if `!entry.hash.isZero()`, `sha256=<entry.hash.toHexString()>`). If `metaPath` does not match the current remote `entry`, reset `offset = 0U` so stale `.tfm-part` bytes from an older revision are overwritten rather than appended.
   - Inside the chunk pull loop, immediately after `localFs_.writeRange(partPath, offset, chunk, offset == 0U)`:
     - Persist `metaPath` via `localFs_.writeAtomic(metaPath, metaBytes)` and return `SyncError::IoError` on failure.

### 3.4 SQLite WAL Backup & Shutdown Integrity (`libs/MediaCore/SqliteCatalogStore.{h,cpp}`, `BackupRotator.{h,cpp}`, `apps/cli/CliApp.cpp`)

1. **`SqliteCatalogStore::close() noexcept`:**
   - When `db_ != nullptr`, invoke `static_cast<void>(sqlite3_wal_checkpoint_v2(db_, nullptr, SQLITE_CHECKPOINT_TRUNCATE, nullptr, nullptr));` before `sqlite3_close(db_)` (best-effort, `noexcept`, zero heap allocation).
2. **`SqliteCatalogStore::backupTo(std::string_view destPath) const`:**
   - Reject empty or NUL-containing `destPath` (`CatalogError::InvalidArgument`); return `CatalogError::IoError` if `!isOpen()`.
   - Open destination SQLite handle via `sqlite3_open()`, run `sqlite3_backup_init(dstDb, "main", db_, "main")` -> `sqlite3_backup_step(bk, -1)` -> `sqlite3_backup_finish(bk)` with RAII guards, returning `CatalogError::Ok` iff `SQLITE_DONE` and `sqlite3_backup_finish() == SQLITE_OK`.
3. **`SqliteCatalogStore::quickCheck(std::string& outDetail) const`:**
   - Runs `PRAGMA quick_check;` via RAII `StmtGuard`.
   - Returns `CatalogError::Ok` and sets `outDetail = "ok"` when the result row is `"ok"`; otherwise sets `outDetail` to the first reported error string and returns `CatalogError::IoError`.
4. **`BackupRotator::rotateSqlite()`:**
   - Signature:
     ```cpp
     [[nodiscard]] static tfm::file::FileError rotateSqlite(
         tfm::file::IFileSystem& fs,
         const SqliteCatalogStore& store,
         std::string_view dbPath,
         std::string_view backupDir,
         std::size_t maxBackups = kDefaultMaxBackups);
     ```
   - Creates `backupDir`, writes online backup via `store.backupTo(tmpPath)`, calls `fs.syncFile(tmpPath)`, shifts `.bak.(N-1)` -> `.bak.N` down to `.bak.1` -> `.bak.2`, and atomically promotes `tmpPath` -> `<base>.bak.1` via `fs.renameFile()`. Unlinks `tmpPath` on any failure.
5. **`tfm-cli doctor` (`apps/cli/CliApp.cpp`):**
   - When `!doctorDataDir.empty()` and `<doctorDataDir>/catalog.sqlite` exists, open via `SqliteCatalogStore`, run `quickCheck(dbDetail)`, and emit `"catalogCheck":"ok"|"corrupt"|"missing"` in JSON output (and a `Catalog Integrity` line in human-readable output).

---

## 4. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | 3.1 Case-only `.tfm-case-tmp` recovery + 3.2 Recursive/multi-pattern `TempFileCleaner` | `TestFileCore` builds with 0 warnings and passes new `TestPowerCutProtection` tests |
| **2** | 3.3 Sync chunked-transfer checkpointing (`LocalFolderSyncChannel` + `SyncEngine`) | `TestSyncCore` builds with 0 warnings and passes new checkpoint fault & resume tests |
| **3** | 3.4 SQLite WAL checkpoint, online `backupTo()`, `quickCheck()`, `BackupRotator::rotateSqlite()`, and `tfm-cli doctor` | `TestMediaCore` & `TestCliTui` build with 0 warnings and pass new SQLite WAL/backup/doctor tests |
| **4** | Full CTest regression suite, all 4 static compliance checks, and mark Section 3 (3.1–3.4) *Resolved* in [power_cut_file_protection_audit.md](power_cut_file_protection_audit.md) | Full CTest + compliance scripts pass |

---

## 5. Edge-Case, Fault-Injection & MC/DC Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `tests/FileCoreTests/TestPowerCutProtection.cpp` | 1. **Case-Only Crash Recovery:** stranded `<fromPath>.tfm-case-tmp` recovered to `fromPath` under `Rollback` and to `toPath` under `Resume`; journal removed cleanly; ambiguous `caseTmp + fromPath` reported as conflict and journal preserved.<br>2. **Multi-Pattern & Recursive `TempFileCleaner`:** `isArtifactFileName()` is `noexcept` + zero-heap; `sweepWithOptions(recursive=true, includePartFiles=true, includeCaseTmp=true)` cleans nested stale `.tfm-tmp-*`, `.tfm-part`, `.tfm-part.meta`, `.tfm-case-tmp`, respects `minAgeMs` and `maxDepth`, and never deletes `.tmmignore` or normal files. |
| `tests/SyncCoreTests/TestSyncEngine.cpp` | 1. **Push Meta Failure Fault Injection:** failing `writeAtomic(metaPath)` in `LocalFolderSyncChannel::pushChunk()` returns `SyncError::IoError` instead of silently succeeding.<br>2. **Pull Checkpoint Write & Resume:** interrupted chunked pull leaves valid `.tfm-part` + `.tfm-part.meta`; second `execPull()` resumes from `offset > 0` (`resumedFiles == 1`); mismatched `metaPath` hash/size resets to offset `0` cleanly. |
| `tests/MediaCoreTests/TestSqliteCatalogStore.cpp` | 1. **WAL Checkpoint on Close:** inserting rows in WAL mode and calling `close()` leaves a self-contained main `.sqlite` file.<br>2. **`quickCheck()`:** returns `Ok` (`"ok"`) on healthy DB and fails on corrupted DB.<br>3. **`backupTo()` & `BackupRotator::rotateSqlite()`:** live WAL database backed up via SQLite Online Backup API rotates `.bak.1`..`.bak.N` and opens cleanly with all committed rows intact. |
| `tests/CliTuiTests/TestCliApp.cpp` | `tfm-cli doctor --data-dir <dir> --json` reports `"catalogCheck":"ok"` for a valid `catalog.sqlite` and `"catalogCheck":"missing"` when absent. |
