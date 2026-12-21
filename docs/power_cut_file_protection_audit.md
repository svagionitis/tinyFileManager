# Power-Cut File Protection Gap Audit

> Related docs: [power_cut_file_protection_plan.md](power_cut_file_protection_plan.md) | [future_features.md](future_features.md) | [implementation_plan.md](implementation_plan.md)

## 1. Summary

Follow-up audit after commits `508b6e4` (`FileCore/MediaCore/Cli: add power-cut file protection`) and `a413bac` (`SyncCore: sync staged .tfm-part files before promotion`).

Core write barriers (`LocalFileSystem::writeAtomic`, `syncFile`, `syncDir`, `StreamingCopier`, `SyncEngine`, `LocalFolderSyncChannel`, `SqliteCatalogStore` `PRAGMA synchronous=FULL`) are in place, but **10 concrete gaps** remain between the primitives and full end-to-end power-cut protection.

### ASCII Diagram: Protected vs. Unprotected Paths

```
+-------------------------------------------------------------------------------+
|                   CURRENT FILE PROTECTION COVERAGE MAP                        |
|                                                                               |
|  [PROTECTED]                               [REMAINING GAPS]                   |
|  • writeAtomic() (fsync + dir sync)        • applyPlan() callers omit journal |
|  • StreamingCopier (syncFile + meta)       • Startup recovery/sweep unwired   |
|  • SyncEngine / LocalFolderSyncChannel     • Win32 renameFile() not WT        |
|    (.tfm-part syncFile before promote)     • POSIX createDirs() no syncDir    |
|  • SQLite WAL + synchronous=FULL           • Case-only .tfm-case-tmp recovery |
|  • tfm-cli doctor --recover/--clean-temp   • Flat-only TempFileCleaner        |
|                                            • Sync pull missing .tfm-part.meta |
|                                            • Raw WAL .sqlite backup copy      |
|                                            • createFileExclusive() partial rm |
|                                            • RenameJournal integrity sentinel |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Priority Remediation Map

```mermaid
flowchart TD
    AUDIT["Power-Cut Gap Audit"] --> HIGH["High Priority (1-4)"]
    AUDIT --> MED["Medium Priority (5-8)"]
    AUDIT --> LOW["Low Priority (9-10)"]

    HIGH --> H1["1. Wire journalPath in all applyPlan() callers"]
    HIGH --> H2["2. Wire startup recovery & TempFileCleaner in Workspace/GUI/TUI"]
    HIGH --> H3["3. Use MoveFileExW(WRITE_THROUGH) in Win32 renameFile()"]
    HIGH --> H4["4. Add POSIX syncDir() to createDirs()"]

    MED --> M5["5. Handle .tfm-case-tmp in RenameJournalStore::recover()"]
    MED --> M6["6. Recursive & multi-pattern TempFileCleaner"]
    MED --> M7["7. Check/write .tfm-part.meta in SyncCore"]
    MED --> M8["8. WAL checkpoint/online backup & quick_check"]

    LOW --> L9["9. Unlink partial file on createFileExclusive() failure"]
    LOW --> L10["10. Add checksum/END sentinel to RenameJournal"]
```

---

## 2. High-Priority Gaps

### 2.1 Batch Rename Journal Never Passed by Callers — *Resolved*

- **Locations:**
  - [apps/cli/CliApp.cpp](../apps/cli/CliApp.cpp#L486)
  - [apps/tui/TuiActions.cpp](../apps/tui/TuiActions.cpp#L142)
  - [libs/FileManagerQt/FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp#L1663)
  - [libs/MediaCore/BatchMediaRunner.cpp](../libs/MediaCore/BatchMediaRunner.cpp#L200)
- **Resolution:** Added `RenameJournalStore::defaultPath(dataDir)` (`<dataDir>/rename_journal.json`), auto-creation of missing parent directories in `RenameJournalStore::save()`, an unrecovered-journal collision guard (`RenameError::Collision`) in `RenamerEngine::applyPlan()`, and wired `journalPath` across `BatchMediaRunner::renameMovies()`, `FileManagerController::applyRename()` / `enqueueBatchRename()`, `CliApp::runRename()` (aligned with `runDoctor()`), and `TuiActions::applyRenamePlan()`. Detailed plan: [batch_rename_journal_wiring_plan.md](batch_rename_journal_wiring_plan.md).

### 2.2 Startup Recovery & Temp Sweep Not Wired (`§3.7` of Plan) — *Resolved*

- **Locations:**
  - [libs/MediaCore/LibraryWorkspace.cpp](../libs/MediaCore/LibraryWorkspace.cpp)
  - [libs/FileManagerQt/FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp)
  - [apps/gui-qt/MainWindow.cpp](../apps/gui-qt/MainWindow.cpp)
  - [apps/gui-qt/DiagnosticsDialog.cpp](../apps/gui-qt/DiagnosticsDialog.cpp)
  - [apps/tui/TuiApp.cpp](../apps/tui/TuiApp.cpp)
  - [apps/tui/TuiActions.cpp](../apps/tui/TuiActions.cpp)
- **Resolution:** Added `LibraryWorkspace::pendingRenameJournalPath()`, `recoverRenameJournal()`, and `sweepOrphanTempFiles()` wired into `loadCatalog()` (sweeping both `dataDir_` and distinct `configDir_` and populating `WorkspaceDrainResult`). Wired `FileManagerController` recovery APIs/signals, `MainWindow` non-blocking inline recovery banner, `DiagnosticsDialog` Rollback/Resume/Clean-Temp buttons, and `TuiApp` startup warning + `Doctor` modal (`r`/`R`/`c`) recovery controls. Detailed plan: [startup_recovery_temp_sweep_plan.md](startup_recovery_temp_sweep_plan.md).

### 2.3 Win32 `renameFile()` Not Write-Through

- **Location:** [libs/FileCore/LocalFileSystem.cpp](../libs/FileCore/LocalFileSystem.cpp#L878)
- **Defect:** `LocalFileSystem::renameFile()` calls `std::filesystem::rename()` on Windows instead of `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)` (unlike `atomicReplace()` at [LocalFileSystem.cpp](../libs/FileCore/LocalFileSystem.cpp#L94)).
- **Impact:** On Windows, file promotions and renames in `StreamingCopier`, `SyncEngine`, `LocalFolderSyncChannel`, and `RenamerEngine` bypass write-through durability.
- **Remediation:** Route Win32 `renameFile()` through `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`.

### 2.4 POSIX `createDirs()` Missing Directory Sync

- **Location:** [libs/FileCore/LocalFileSystem.cpp](../libs/FileCore/LocalFileSystem.cpp#L1002)
- **Defect:** `LocalFileSystem::createDirs()` calls `fs::create_directories()` without calling `syncDir()` on newly created directories and their parent.
- **Impact:** After power loss on POSIX filesystems, a newly created directory entry can disappear even when files created inside it were `fsync()`ed.
- **Remediation:** On POSIX, `syncDir()` each newly created directory component and its parent.

---

## 3. Medium-Priority Gaps

### 3.1 Case-Only Rename Power-Cut Hole

- **Locations:**
  - [libs/FileCore/RenamerEngine.cpp](../libs/FileCore/RenamerEngine.cpp#L380-L390)
  - [libs/FileCore/RenameJournal.cpp](../libs/FileCore/RenameJournal.cpp#L204-L234)
- **Defect:** Case-only renames stage through `<fromPath>.tfm-case-tmp`. If power cuts while the file sits at `.tfm-case-tmp`, neither `fromPath` nor `toPath` exists on restart. `RenameJournalStore::recover()` treats `!hasFrom && !hasTo` as a no-op and removes the journal.
- **Impact:** The file remains stranded at `<fromPath>.tfm-case-tmp`.
- **Remediation:** In `RenameJournalStore::recover()`, check for `<fromPath>.tfm-case-tmp` when neither `fromPath` nor `toPath` exists, and move it back to `fromPath` (`Rollback`) or forward to `toPath` (`Resume`).

### 3.2 Flat-Only & Single-Pattern `TempFileCleaner`

- **Location:** [libs/FileCore/TempFileCleaner.cpp](../libs/FileCore/TempFileCleaner.cpp#L89)
- **Defect:** `TempFileCleaner::sweep()` scans only a single flat directory and matches only `.tfm-tmp-<pid>-<seq>`.
- **Impact:** Orphaned `.tfm-tmp-*` files in media subdirectories (from NFO, artwork, or subtitle writes), abandoned `.tfm-part` / `.tfm-part.meta` files, and stale `.tfm-case-tmp` files are never cleaned.
- **Remediation:** Support optional bounded recursive sweeping and age-gated cleanup of stale `.tfm-part` / `.tfm-part.meta` / `.tfm-case-tmp` artifacts.

### 3.3 Sync Chunked-Transfer Checkpointing Gaps

- **Locations:**
  - [libs/SyncCore/LocalFolderSyncChannel.cpp](../libs/SyncCore/LocalFolderSyncChannel.cpp#L346)
  - [libs/SyncCore/SyncEngine.cpp](../libs/SyncCore/SyncEngine.cpp#L283-L325)
- **Defect:**
  - `LocalFolderSyncChannel::pushChunk()` ignores the return value of `fs_.writeAtomic(metaPath, metaBytes)`.
  - `SyncEngine::execPull()` checks `localFs_.exists(metaPath)` to resume chunked pulls, but never writes `metaPath` inside the pull loop.
- **Impact:** Failed checkpoint writes go undetected on push, and interrupted chunked pulls restart from byte 0 instead of resuming.
- **Remediation:** Check `writeAtomic(metaPath, ...)` in `pushChunk()` and persist `metaPath` checkpoints (with error checking) in `execPull()`.

### 3.4 SQLite WAL Backup & Shutdown Integrity

- **Locations:**
  - [libs/MediaCore/BackupRotator.cpp](../libs/MediaCore/BackupRotator.cpp#L57)
  - [libs/MediaCore/SqliteCatalogStore.cpp](../libs/MediaCore/SqliteCatalogStore.cpp#L56-L78)
- **Defect:**
  - `BackupRotator::rotate()` copies the raw `.sqlite` file via `readBytes()`. Under `PRAGMA journal_mode=WAL`, copying the main DB file without checkpointing or using the SQLite Online Backup API (`sqlite3_backup_*`) can capture a stale or inconsistent snapshot.
  - `SqliteCatalogStore::close()` does not execute `PRAGMA wal_checkpoint(TRUNCATE)`, and `tfm-cli doctor` does not run `PRAGMA quick_check`.
- **Impact:** Rotated catalog backups may omit committed WAL frames or become corrupt; silent DB corruption is not detected by `doctor`.
- **Remediation:** Use `sqlite3_backup_*` (or checkpoint before copy) for SQLite backups, checkpoint on clean close, and add `PRAGMA quick_check` reporting to `doctor`.

---

## 4. Low-Priority Hardening

### 4.1 `createFileExclusive()` Partial-File Cleanup

- **Location:** [libs/FileCore/LocalFileSystem.cpp](../libs/FileCore/LocalFileSystem.cpp#L789-L838)
- **Defect:** If `WriteFile()`/`write()` or `FlushFileBuffers()`/`fsync()` fails inside `createFileExclusive()`, the partially created file is left on disk (unlike `writeAtomic()`, which unlinks its temp file on failure).
- **Remediation:** Close the handle/fd and unlink `fpath` before returning the error.

### 4.2 `RenameJournal` Integrity Sentinel / Checksum

- **Location:** [libs/FileCore/RenameJournal.cpp](../libs/FileCore/RenameJournal.cpp#L65-L140)
- **Defect:** `RenameJournalStore` validates line syntax and path safety, but has no trailing `END` marker or checksum (e.g., CRC32/SHA-256).
- **Impact:** Truncated or bit-flipped journal payloads that remain syntactically valid ASCII could be accepted.
- **Remediation:** Append an integrity footer (`CHECKSUM=` or `END` + count/checksum) and reject journals that fail verification.

---

## 5. Summary Matrix

| # | Priority | Subsystem | Gap | Target Files |
| :-: | :--- | :--- | :--- | :--- |
| 1 | High | `Cli` / `Tui` / `Qt` / `MediaCore` | `applyPlan()` callers omit `journalPath` | [CliApp.cpp](../apps/cli/CliApp.cpp), [TuiActions.cpp](../apps/tui/TuiActions.cpp), [FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp), [BatchMediaRunner.cpp](../libs/MediaCore/BatchMediaRunner.cpp) |
| 2 | High | `MediaCore` / `Qt` / `Tui` | Startup recovery & temp sweep unwired | [LibraryWorkspace.cpp](../libs/MediaCore/LibraryWorkspace.cpp), [FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp), [TuiApp.cpp](../apps/tui/TuiApp.cpp) |
| 3 | High | `FileCore` (Win32) | `renameFile()` lacks `MOVEFILE_WRITE_THROUGH` | [LocalFileSystem.cpp](../libs/FileCore/LocalFileSystem.cpp) |
| 4 | High | `FileCore` (POSIX) | `createDirs()` does not `syncDir()` | [LocalFileSystem.cpp](../libs/FileCore/LocalFileSystem.cpp) |
| 5 | Medium | `FileCore` | Case-only `.tfm-case-tmp` not recovered | [RenamerEngine.cpp](../libs/FileCore/RenamerEngine.cpp), [RenameJournal.cpp](../libs/FileCore/RenameJournal.cpp) |
| 6 | Medium | `FileCore` | `TempFileCleaner` flat-only & `.tfm-tmp-*` only | [TempFileCleaner.cpp](../libs/FileCore/TempFileCleaner.cpp) |
| 7 | Medium | `SyncCore` | Push ignores meta error; pull never writes meta | [LocalFolderSyncChannel.cpp](../libs/SyncCore/LocalFolderSyncChannel.cpp), [SyncEngine.cpp](../libs/SyncCore/SyncEngine.cpp) |
| 8 | Medium | `MediaCore` | Raw WAL `.sqlite` backup; no checkpoint/quick_check | [BackupRotator.cpp](../libs/MediaCore/BackupRotator.cpp), [SqliteCatalogStore.cpp](../libs/MediaCore/SqliteCatalogStore.cpp) |
| 9 | Low | `FileCore` | `createFileExclusive()` leaves partial file on error | [LocalFileSystem.cpp](../libs/FileCore/LocalFileSystem.cpp) |
| 10 | Low | `FileCore` | `RenameJournal` lacks checksum/`END` sentinel | [RenameJournal.cpp](../libs/FileCore/RenameJournal.cpp) |
