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

### 2.3 Win32 `renameFile()` Not Write-Through — *Resolved*

- **Location:** [libs/FileCore/LocalFileSystem.cpp](../libs/FileCore/LocalFileSystem.cpp#L866-L915)
- **Resolution:** Routed `_WIN32` `LocalFileSystem::renameFile()` through `::MoveFileExW()` with `MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH` for regular files and `MOVEFILE_WRITE_THROUGH` for directories, mapping errors via `mapWin32Error(::GetLastError())` (also extended for `ERROR_INVALID_NAME`/`ERROR_BAD_PATHNAME` and shared with `atomicReplace()`). Detailed plan: [win32_rename_writethrough_plan.md](win32_rename_writethrough_plan.md).

### 2.4 POSIX `createDirs()` Missing Directory Sync — *Resolved*

- **Location:** [libs/FileCore/LocalFileSystem.cpp](../libs/FileCore/LocalFileSystem.cpp#L1010-L1068)
- **Resolution:** Updated POSIX `LocalFileSystem::createDirs()` to normalize trailing separators, iteratively collect missing directory components (bounded `<= 256` levels) up to the pre-existing parent, create the chain via `std::filesystem::create_directories()`, and call `syncDir()` on the pre-existing parent followed by each newly created directory from shallowest to deepest. Detailed plan: [posix_createdirs_sync_plan.md](posix_createdirs_sync_plan.md).

---

## 3. Medium-Priority Gaps

> Detailed implementation plan for 3.1–3.4: [power_cut_medium_gaps_plan.md](power_cut_medium_gaps_plan.md)

### 3.1 Case-Only Rename Power-Cut Hole — *Resolved*

- **Locations:**
  - [libs/FileCore/RenamerEngine.cpp](../libs/FileCore/RenamerEngine.cpp#L380-L395)
  - [libs/FileCore/RenameJournal.cpp](../libs/FileCore/RenameJournal.cpp#L222-L265)
- **Resolution:** Shared `RenameJournalStore::kCaseTmpSuffix` (`.tfm-case-tmp`) between `RenamerEngine` and `RenameJournalStore::recover()`; recovery now detects stranded `<fromPath>.tfm-case-tmp` when neither `fromPath` nor `toPath` exists and restores it to `fromPath` (`Rollback`) or `toPath` (`Resume`), while flagging coexisting `caseTmp` + `fromPath`/`toPath` as a conflict.

### 3.2 Flat-Only & Single-Pattern `TempFileCleaner` — *Resolved*

- **Location:** [libs/FileCore/TempFileCleaner.h](../libs/FileCore/TempFileCleaner.h), [libs/FileCore/TempFileCleaner.cpp](../libs/FileCore/TempFileCleaner.cpp)
- **Resolution:** Added `SweepOptions`, zero-heap `noexcept` `isArtifactFileName()`, and iterative depth-bounded `sweepWithOptions()` supporting recursive traversal and age-gated cleanup of `.tfm-tmp-*`, `.tfm-part`, `.tfm-part.meta`, and `.tfm-case-tmp`, wired into `LibraryWorkspace::sweepOrphanTempFiles()` and `tfm-cli doctor --clean-temp`.

### 3.3 Sync Chunked-Transfer Checkpointing Gaps — *Resolved*

- **Locations:**
  - [libs/SyncCore/LocalFolderSyncChannel.cpp](../libs/SyncCore/LocalFolderSyncChannel.cpp#L346)
  - [libs/SyncCore/SyncEngine.cpp](../libs/SyncCore/SyncEngine.cpp#L286-L342)
- **Resolution:** Checked `writeAtomic(metaPath, ...)` return code in `LocalFolderSyncChannel::pushChunk()`, validated `.tfm-part.meta` contents (`size` + `sha256`) before resuming in `SyncEngine::execPull()`, and persisted checked `.tfm-part.meta` checkpoints inside the pull loop.

### 3.4 SQLite WAL Backup & Shutdown Integrity — *Resolved*

- **Locations:**
  - [libs/MediaCore/BackupRotator.cpp](../libs/MediaCore/BackupRotator.cpp#L84-L148)
  - [libs/MediaCore/SqliteCatalogStore.cpp](../libs/MediaCore/SqliteCatalogStore.cpp#L57-L120)
  - [apps/cli/CliApp.cpp](../apps/cli/CliApp.cpp#L1015-L1085)
- **Resolution:** Added `sqlite3_wal_checkpoint_v2(..., SQLITE_CHECKPOINT_TRUNCATE, ...)` in `SqliteCatalogStore::close()`, added `SqliteCatalogStore::backupTo()` (SQLite Online Backup API), `SqliteCatalogStore::quickCheck()` (`PRAGMA quick_check`), and `BackupRotator::rotateSqlite()`, and wired `catalogCheck` reporting into `tfm-cli doctor`.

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
