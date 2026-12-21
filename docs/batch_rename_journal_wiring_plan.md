# Batch Rename Journal Caller Wiring Implementation Plan

> Detailed engineering plan for **Section 2.1 (Batch Rename Journal Never Passed by Callers)** of [power_cut_file_protection_audit.md](power_cut_file_protection_audit.md).

## 1. Objective

Close High-Priority Gap **2.1** from [power_cut_file_protection_audit.md](power_cut_file_protection_audit.md) so every production rename caller persists a durable `<dataDir>/rename_journal.json` before mutating files and removes it cleanly on completion, matching `tfm-cli doctor --recover`:

1. **Canonical Journal Path & Save Resilience (`libs/FileCore`):**
   - Provide a single canonical helper `RenameJournalStore::defaultPath(dataDir)` (`<dataDir>/rename_journal.json`).
   - Ensure `RenameJournalStore::save()` creates the journal's parent directory via `IFileSystem::createDirs()` before `writeAtomic()` so first-run renames never fail with `FileError::NotFound`.
   - Guard against clobbering an existing unrecovered crash journal in `RenamerEngine::applyPlan()` (`if (useJournal && fs.exists(journalPath))` -> `RenameError::Collision`).
2. **Wire All 4 Production Callers (plus `enqueueBatchRename`):**
   - [BatchMediaRunner.cpp](../libs/MediaCore/BatchMediaRunner.cpp): accept optional `std::string_view journalPath = {}` in `renameMovies()` and forward it to `RenamerEngine::applyPlan()`.
   - [FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp): pass `<dataDir>/rename_journal.json` in both `applyRename()` and `enqueueBatchRename()`.
   - [CliApp.cpp](../apps/cli/CliApp.cpp): pass `<dataDir>/rename_journal.json` (`req.dataDir`, falling back to `PlatformPaths::configDir()`) in `runRename()` and align `runDoctor()` default resolution.
   - [TuiActions.cpp](../apps/tui/TuiActions.cpp): pass `RenameJournalStore::defaultPath(ctx.workspace->dataDir())` in `applyRenamePlan()`.

---

## 2. Architecture & Data Flow

### ASCII Diagram

```
+-------------------------------------------------------------------------------+
|                 DURABLE RENAME JOURNAL WIRING (ALL CALLERS)                   |
|                                                                               |
|  [CliApp::runRename]      [TuiActions::applyRenamePlan]                       |
|  [FileManagerController]  [BatchMediaRunner::renameMovies]                    |
|          │                                                                    |
|          ▼  journalPath = RenameJournalStore::defaultPath(dataDir)            |
|  [RenamerEngine::applyPlan(plan, fs, journalPath)]                            |
|          │                                                                    |
|          ├── 1. If fs.exists(journalPath) -> REFUSE (RenameError::Collision)  |
|          ├── 2. RenameJournalStore::save() -> createDirs + writeAtomic()      |
|          ├── 3. Execute ordered renameFile() moves                            |
|          ├── 4a. All OK -> removeFile(journalPath)                            |
|          └── 4b. Failure -> reverse rollback; keep journal if rollback fails  |
|                                    │                                          |
|                                    ▼  (after power cut / partial failure)     |
|                    [tfm-cli doctor --recover <rollback|resume>]               |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    C1["CliApp::runRename"] --> JP["RenameJournalStore::defaultPath(dataDir)"]
    C2["TuiActions::applyRenamePlan"] --> JP
    C3["FileManagerController::applyRename / enqueueBatchRename"] --> JP
    C4["BatchMediaRunner::renameMovies"] --> JP

    JP --> APPLY["RenamerEngine::applyPlan(plan, fs, journalPath)"]
    APPLY --> EXIST{"fs.exists(journalPath)?"}
    EXIST -->|Yes| REFUSE["Return RenameError::Collision (do not overwrite crash journal)"]
    EXIST -->|No| SAVE["RenameJournalStore::save() (createDirs + writeAtomic)"]
    SAVE --> MOVES["Execute ordered renameFile() moves"]
    MOVES -->|All OK| CLEAN["removeFile(journalPath) -> RenameError::Ok"]
    MOVES -->|Mid-batch I/O Fault| RB["Reverse rollback completed moves"]
    RB -->|All Reverted| CLEAN2["removeFile(journalPath) -> rolledBack=true"]
    RB -->|Rollback Partial / Power Cut| KEEP["Keep rename_journal.json for doctor --recover"]
```

---

## 3. Detailed Component Changes

### 3.1 Tier 1 — `RenameJournal` & `RenamerEngine` (`libs/FileCore`)

1. **`libs/FileCore/RenameJournal.{h,cpp}`:**
   - Add `static constexpr std::string_view kDefaultFileName{"rename_journal.json"};`.
   - Add `[[nodiscard]] static std::string defaultPath(std::string_view dataDir);` returning `""` when `dataDir` is empty, otherwise `<trimmedDataDir>/rename_journal.json` (normalized POSIX `/`).
   - In `RenameJournalStore::save()`: before `fs.writeAtomic(journalPath, bytes)`, extract the parent directory and call `(void)fs.createDirs(parent)` when non-empty.
2. **`libs/FileCore/RenamerEngine.cpp`:**
   - Inside `applyPlan()`, when `useJournal` is true:
     - If `fs.exists(journalPath)`, return `RenameResult{RenameError::Collision, 0U, false}` immediately without mutating any files or overwriting the unrecovered journal.
     - Persist the journal via `RenameJournalStore::save(fs, journalPath, journal)` before executing any `renameFile()` move.

### 3.2 Tier 1 — `BatchMediaRunner` (`libs/MediaCore`)

- **`libs/MediaCore/BatchMediaRunner.{h,cpp}`:**
  - Extend `renameMovies()` with an additive default parameter `std::string_view journalPath = {}`.
  - Forward `journalPath` into `tfm::file::RenamerEngine::applyPlan(plan, fs, journalPath)`.
  - If `app.error == RenameError::Collision` while `journalPath` is non-empty and `fs.exists(journalPath)`, abort the batch loop rather than retrying against a blocked journal.

### 3.3 Tier 2 — `FileManagerController` (`libs/FileManagerQt`)

- **`libs/FileManagerQt/FileManagerController.{h,cpp}`:**
  - Add private helper `[[nodiscard]] std::string renameJournalPath() const;` returning `tfm::file::RenameJournalStore::defaultPath(workspace_.dataDir())`.
  - Pass `renameJournalPath()` in `FileManagerController::applyRename()` and `FileManagerController::enqueueBatchRename()`.
  - Emit a distinct status message when `res.error == RenameError::Collision` due to an existing unrecovered journal (`"Rename blocked: pending recovery journal exists"`).

### 3.4 Tier 3 — `tfm-cli` & `tfm-tui`

- **`apps/cli/CliApp.cpp`:**
  - In `runRename()`: resolve `const std::string dataDir{req.dataDir.empty() ? tfm::file::PlatformPaths::configDir() : req.dataDir};` and `const std::string journalPath{tfm::file::RenameJournalStore::defaultPath(dataDir)};` and pass `journalPath` to `RenamerEngine::applyPlan(plan, fs_, journalPath)`.
  - If `res.error == RenameError::Collision` and `fs_.exists(journalPath)`, print an explicit error directing the user to `tfm-cli doctor --recover`.
  - In `runDoctor()`: when `req.dataDir` is empty and `(req.doctorRecover || req.doctorCleanTemp)` is set, resolve `PlatformPaths::configDir()` so `rename` and `doctor` share the exact same default journal path.
- **`apps/tui/TuiActions.cpp`:**
  - In `applyRenamePlan()`: resolve `const std::string journalPath{(ctx.workspace != nullptr) ? tfm::file::RenameJournalStore::defaultPath(ctx.workspace->dataDir()) : std::string{}};` and pass `journalPath` to `RenamerEngine::applyPlan(ctx.renamePlan, *ctx.fs, journalPath)`.
  - Surface a clear status message if blocked by an existing unrecovered journal.

---

## 4. Verification & Edge-Case Test Plan

### 4.1 Step-by-Step Verification Gates

1. **Step 1 — `FileCore` & `MediaCore` (`RenameJournal`, `RenamerEngine`, `BatchMediaRunner`):**
   - Implement `defaultPath()`, parent-dir creation in `save()`, collision guard in `applyPlan()`, and `journalPath` forwarding in `BatchMediaRunner::renameMovies()`.
   - *Verify:* `TestFileCore` and `TestMediaCore` compile with zero warnings and pass existing + new tests.
2. **Step 2 — `FileManagerController`, `CliApp`, and `TuiActions`:**
   - Wire `journalPath` into all 4 production callers + `enqueueBatchRename`.
   - *Verify:* `TestCliTui`, `TestFileManagerQt`, `tfm-cli`, `tfm-tui`, and `tfm-gui` compile cleanly and pass.
3. **Step 3 — Full Regression & Compliance Gate:**
   - Run full CTest suite + all 4 static compliance checks (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`).
   - Mark Section 2.1 in [power_cut_file_protection_audit.md](power_cut_file_protection_audit.md) as *Resolved*.

### 4.2 Edge-Case & Fault-Injection Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestPowerCutProtection.cpp` (`FileCoreTests`) | 1. `RenameJournalStore::defaultPath()` handles empty dir, trailing `/` or `\`, and normal dir.<br>2. `RenameJournalStore::save()` auto-creates missing parent directory.<br>3. **Unrecovered Journal Collision Guard:** pre-existing `rename_journal.json` causes `RenamerEngine::applyPlan()` to return `RenameError::Collision`, leave the existing journal intact, and move 0 files.<br>4. **Fault-Injection Mid-Batch Crash + Rollback Failure:** injecting `renameFile()` failure on move 2 and rollback leaves `rename_journal.json` on disk; subsequent `RenameJournalStore::recover()` recovers cleanly and removes the journal. |
| `TestBulkEditorAndBatch.cpp` (`MediaCoreTests`) | 1. `BatchMediaRunner::renameMovies()` with `journalPath` writes & cleans up journal on success, and refuses to run when an unrecovered journal exists. |
| `TestCliApp.cpp` & `TestTuiParity.cpp` (`CliTuiTests`) | 1. `tfm-cli rename <dir> --apply --data-dir <cfg>` persists journal during move, cleans up on success, and is blocked with `RuntimeError` if an unrecovered `<cfg>/rename_journal.json` exists.<br>2. `TuiActions::applyRenamePlan()` forwards `<workspace.dataDir()>/rename_journal.json` and surfaces pending-journal block cleanly. |
| `TestFileManagerQt.cpp` (`FileManagerQtTests`) | 1. `FileManagerController::applyRename()` forwards `<dataDir>/rename_journal.json`, succeeds cleanly when absent, and blocks when an unrecovered journal exists. |
