# Implementation Plan: Startup Recovery & Temp Sweep Wiring (§3.7)

> Related docs: [power_cut_file_protection_audit.md](power_cut_file_protection_audit.md) | [power_cut_file_protection_plan.md](power_cut_file_protection_plan.md) | [batch_rename_journal_wiring_plan.md](batch_rename_journal_wiring_plan.md)

## 1. Problem Statement

Gap **2.2** in [power_cut_file_protection_audit.md](power_cut_file_protection_audit.md) identifies that while `RenameJournalStore::recover()` and `TempFileCleaner::sweep()` exist in `libs/FileCore` and are wired in `tfm-cli doctor`, **workspace initialization and interactive clients (GUI & TUI) never invoke them**:

- [LibraryWorkspace.cpp](../libs/MediaCore/LibraryWorkspace.cpp) does not sweep orphaned `.tfm-tmp-<pid>-<seq>` files during `loadCatalog()` / `setDataDir()`, nor does it expose `pendingRenameJournalPath()`, `recoverRenameJournal()`, or `sweepOrphanTempFiles()`.
- [FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp) and [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) do not detect or surface a pending `rename_journal.json` on startup, and [DiagnosticsDialog.cpp](../apps/gui-qt/DiagnosticsDialog.cpp) only checks external binaries.
- [TuiApp.cpp](../apps/tui/TuiApp.cpp) and [TuiActions.cpp](../apps/tui/TuiActions.cpp) do not detect pending journals on startup or expose Rollback/Resume/Clean-Temp actions in the `Doctor` modal.

**Impact:** After a power cut or crash mid-rename, GUI and TUI users receive no startup recovery prompt (and subsequent renames are blocked by the pending-journal collision guard), and stale `.tfm-tmp-*` files accumulate in `dataDir` / `configDir` unless the user manually runs `tfm-cli doctor --recover` / `--clean-temp`.

---

## 2. Target Architecture

### ASCII Diagram: Startup Sweep & Recovery Flow

```
+-------------------------------------------------------------------------------+
|                STARTUP TEMP SWEEP & RENAME JOURNAL RECOVERY                   |
|                                                                               |
|  [Startup: LibraryWorkspace::loadCatalog() / setDataDir()]                    |
|        |                                                                      |
|        +--> 1. sweepOrphanTempFiles(nowMs, 3600000 ms)                        |
|        |       - Scans dataDir_ (and configDir_ if distinct)                  |
|        |       - Skips current live PID & files newer than 1h                 |
|        |       - Records sweptTempFiles / sweptTempBytes in DrainResult       |
|        |                                                                      |
|        +--> 2. pendingRenameJournalPath()                                     |
|                - Checks fs_.exists(RenameJournalStore::defaultPath(dataDir_)) |
|                - Populates WorkspaceDrainResult::pendingRenameJournal         |
|                                                                               |
|  [Client Surface]                                                             |
|   • GUI (FileManagerController -> MainWindow + DiagnosticsDialog):            |
|       - Emits pendingJournalDetected(path) & pendingJournalChanged(bool)      |
|       - Non-blocking inline recovery banner in MainWindow (Rollback/Resume)   |
|       - Action buttons in DiagnosticsDialog (Rollback / Resume / Clean Temp)  |
|   • TUI (TuiApp + TuiActions + TuiState):                                     |
|       - Sets state_.pendingRenameJournal & startup warning statusText         |
|       - Doctor modal ('D'): shows journal status + keys r/R/c                 |
|   • CLI (tfm-cli doctor):                                                     |
|       - Already supported via --recover rollback|resume and --clean-temp      |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Recovery Lifecycle

```mermaid
flowchart TD
    BOOT["Client Startup (GUI / TUI)"] --> LOAD["LibraryWorkspace::loadCatalog()"]
    LOAD --> SWEEP["TempFileCleaner::sweep(dataDir + configDir)"]
    SWEEP --> CHECK{"rename_journal.json exists?"}

    CHECK -->|No| READY["Normal Ready State"]
    CHECK -->|Yes| SURFACE["Populate WorkspaceDrainResult.pendingRenameJournal"]

    SURFACE --> GUI["GUI: Inline Banner in MainWindow + DiagnosticsDialog"]
    SURFACE --> TUI["TUI: Status Warning + Doctor Modal ('D': r/R/c)"]

    GUI --> RECOVER["LibraryWorkspace::recoverRenameJournal(Rollback | Resume)"]
    TUI --> RECOVER
    RECOVER --> CLEAN{"conflicts == 0?"}
    CLEAN -->|Yes| UNLINK["Journal removed -> Banner/Warning cleared"]
    CLEAN -->|No| KEEP["Journal preserved -> Conflict count reported"]
```

---

## 3. Detailed Component Design

### 3.1 Tier 1 — `LibraryWorkspace` (`libs/MediaCore/LibraryWorkspace.{h,cpp}`)

1. **Extend `WorkspaceDrainResult`:**
   - `std::string pendingRenameJournal{};` — canonical `<dataDir>/rename_journal.json` path when present on disk; empty otherwise.
   - `std::size_t sweptTempFiles{0U};` — number of stale `.tfm-tmp-*` files removed during startup sweep.
   - `std::uint64_t sweptTempBytes{0U};` — total bytes reclaimed by startup sweep.
2. **Add public methods (all names `< 30` chars, `[[nodiscard]]`):**
   - `[[nodiscard]] std::string pendingRenameJournalPath() const;`
     - Computes `RenameJournalStore::defaultPath(dataDir_)`. Returns it if non-empty and `fs_.exists(path)`; otherwise returns `{}`.
   - `[[nodiscard]] tfm::file::RecoveryReport recoverRenameJournal(tfm::file::JournalRecoveryMode mode);`
     - Resolves `RenameJournalStore::defaultPath(dataDir_)`. If empty or not found, returns default `RecoveryReport{}` (`ok = false`, `foundJournal = false`). Otherwise returns `RenameJournalStore::recover(fs_, journalPath, mode)`.
   - `[[nodiscard]] tfm::file::SweepReport sweepOrphanTempFiles(std::int64_t nowEpochMs = 0, std::int64_t minAgeMs = tfm::file::TempFileCleaner::kDefaultMinAgeMs);`
     - If `nowEpochMs <= 0`, resolves current UTC epoch milliseconds via `std::chrono::system_clock::now()`.
     - Sweeps `dataDir_` (when non-empty and existing).
     - Sweeps `configDir_` as well when `!configDir_.empty() && (configDir_ != dataDir_) && fs_.exists(configDir_)` (covers atomic config writes `files.json`, `movies.json`, etc.).
     - Returns the summed `SweepReport`.
3. **Wire into `loadCatalog()`:**
   - Before loading configs/snapshots (when `!configDir_.empty()`):
     - Call `const tfm::file::SweepReport sweep{sweepOrphanTempFiles()};` and populate `res.sweptTempFiles` / `res.sweptTempBytes`.
     - Check `res.pendingRenameJournal = pendingRenameJournalPath();`.
   - Status text priority:
     - If `!res.pendingRenameJournal.empty()`, set `res.statusText` to indicate pending rename recovery (e.g., `"Pending rename journal detected - recover before renaming"`), unless corrupt configs were also recovered (in which case include both notices).

### 3.2 Tier 2 — `FileManagerController` (`libs/FileManagerQt/FileManagerController.{h,cpp}`)

1. **Add public `Q_INVOKABLE` methods (all names `< 30` chars):**
   - `[[nodiscard]] Q_INVOKABLE bool hasPendingRenameJournal() const;`
   - `[[nodiscard]] Q_INVOKABLE QString pendingRenameJournalPath() const;`
   - `[[nodiscard]] Q_INVOKABLE QString recoverRenameJournal(tfm::file::JournalRecoveryMode mode);`
     - Calls `workspace_.recoverRenameJournal(mode)`.
     - Emits `pendingJournalChanged(hasPendingRenameJournal())`.
     - Formats a concise status summary (`reverted`, `resumed`, `conflicts`) and emits `statusChanged(summary)`.
   - `[[nodiscard]] Q_INVOKABLE int cleanOrphanTempFiles();`
     - Calls `workspace_.sweepOrphanTempFiles(0, 0)` (explicit user-triggered cleanup sweeps all non-live-PID temp files regardless of age, matching `tfm-cli doctor --clean-temp`), emits `statusChanged(...)`, and returns `static_cast<int>(report.removedFiles)`.
2. **Add signals:**
   - `void pendingJournalDetected(const QString& journalPath);`
   - `void pendingJournalChanged(bool pending);`
3. **Update `applyDrainResult()`:**
   - Emit `pendingJournalChanged(!res.pendingRenameJournal.empty())`.
   - When `!res.pendingRenameJournal.empty()`, emit `pendingJournalDetected(QString::fromUtf8(...))` and surface the recovery notice via `statusChanged(...)`.
4. **Update `checkExternalTools()`:**
   - Append a `Rename Journal` diagnostic line (`PENDING (<path>)` or `OK (none)`) so `DiagnosticsDialog` mirrors `tfm-cli doctor`.

### 3.3 Tier 3 — Qt GUI (`apps/gui-qt/MainWindow.{h,cpp}`, `DiagnosticsDialog.{h,cpp}`)

1. **`MainWindow` non-blocking inline recovery banner:**
   - Add a `QFrame* recoveryBanner_` (hidden by default) at the top of `centralWidget` above `filterEdit_` containing:
     - `QLabel* recoveryLabel_`
     - `"Rollback"` button (`JournalRecoveryMode::Rollback`)
     - `"Resume"` button (`JournalRecoveryMode::Resume`)
     - `"Dismiss"` button (`recoveryBanner_->setVisible(false)`)
   - Connect `controller_.pendingJournalChanged` -> `updateRecoveryBanner(bool pending)`.
   - Call `updateRecoveryBanner(controller_.hasPendingRenameJournal())` at the end of `MainWindow` constructor (handles journals detected during `FileManagerController` construction before `MainWindow` connects signals).
   - **Design rationale:** An inline banner never blocks `MainWindow` construction or offscreen Qt unit tests with a modal `QMessageBox::exec()`, while giving interactive users immediate one-click Rollback/Resume.
2. **`DiagnosticsDialog` recovery controls:**
   - Add `"Rollback Journal"`, `"Resume Journal"`, and `"Clean Temp Files"` buttons.
   - Enable the journal buttons only when `controller_.hasPendingRenameJournal()` is true.
   - Refresh the report text automatically after any recovery or cleanup action.

### 3.4 Tier 3 — TUI (`apps/tui/TuiTypes.h`, `TuiState.cpp`, `TuiActions.{h,cpp}`, `TuiApp.cpp`)

1. **`TuiTypes.h`:**
   - Add `bool pendingRenameJournal{false};` to `TuiState`.
   - Add `RecoverRollback`, `RecoverResume`, `CleanTempFiles` to `TuiPendingAction`.
2. **`TuiApp.cpp`:**
   - In `TuiApp(terminal, initialState, workspace)`:
     - Check `!workspace_->pendingRenameJournalPath().empty()`.
     - If true, set `state_.pendingRenameJournal = true` and set `state_.statusText` to `"Pending rename journal - press 'D' to Rollback/Resume"`.
   - Route `RecoverRollback`, `RecoverResume`, and `CleanTempFiles` in `executePendingAction()` / `executeParityAction()`.
3. **`TuiState.cpp` (`TuiModalKind::Doctor`):**
   - Handle `'r'` -> `TuiPendingAction::RecoverRollback`
   - Handle `'R'` -> `TuiPendingAction::RecoverResume`
   - Handle `'c'` -> `TuiPendingAction::CleanTempFiles`
   - Keep `Enter` / `Esc` closing the modal.
4. **`TuiActions.{h,cpp}`:**
   - Update `runDoctor()`: display `Rename Journal : PENDING (<path>)` or `OK (none)` and footer `"r=Rollback  R=Resume  c=CleanTemp  Enter/Esc=Close"`.
   - Add `recoverRenameJournal(TuiState& state, TuiActionContext& ctx, tfm::file::JournalRecoveryMode mode)` and `cleanTempFiles(TuiState& state, TuiActionContext& ctx)`.

---

## 4. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | `LibraryWorkspace.{h,cpp}` (`WorkspaceDrainResult`, `pendingRenameJournalPath`, `recoverRenameJournal`, `sweepOrphanTempFiles`, `loadCatalog` wiring) | `TestMediaCore` compiles with 0 warnings and passes new startup sweep & recovery tests |
| **2** | `FileManagerController.{h,cpp}`, `MainWindow.{h,cpp}`, `DiagnosticsDialog.{h,cpp}` | `TestFileManagerQt` & `tfm-gui` compile with 0 warnings and pass startup banner + recovery tests |
| **3** | `TuiTypes.h`, `TuiState.cpp`, `TuiActions.{h,cpp}`, `TuiApp.cpp` | `TestCliTui` & `tfm-tui` compile with 0 warnings and pass TUI startup detection + `Doctor` recovery tests |
| **4** | Full regression, compliance, and audit doc update | Full CTest suite, `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict` pass; Section 2.2 marked *Resolved* in [power_cut_file_protection_audit.md](power_cut_file_protection_audit.md) |

---

## 5. Edge-Case, Fault-Injection & MC/DC Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `tests/MediaCoreTests/TestLibraryWorkspace.cpp` | 1. **Startup Temp Sweep:** `loadCatalog()` removes stale `.tfm-tmp-99999-1` in both `dataDir` and `configDir`, reports `sweptTempFiles == 2`, skips recent temp files (`< 1h`) and unrelated dotfiles (`.tmmignore`, `.actors`).<br>2. **Startup Pending Journal Detection:** `loadCatalog()` sets `pendingRenameJournal` and `pendingRenameJournalPath()` returns the canonical path.<br>3. **Rollback & Resume via Workspace:** `recoverRenameJournal(Rollback)` restores moved files and removes journal; `recoverRenameJournal(Resume)` completes remaining moves; calling when no journal exists returns `{ok=false, foundJournal=false}` cleanly.<br>4. **Conflict Preservation:** When destination already exists during `Resume`, `conflicts > 0` preserves the journal on disk.<br>5. **Empty `configDir`:** Persistence-disabled workspace returns empty `pendingRenameJournalPath()` and zero-op `sweepOrphanTempFiles()`. |
| `tests/FileManagerQtTests/TestFileManagerQt.cpp` | 1. **Startup Banner Visibility:** `MainWindow` shows `recoveryBanner` immediately when `setDataDir()` loads a directory with `rename_journal.json`, and hides it after `recoverRenameJournal(Rollback)`.<br>2. **Signals & `DiagnosticsDialog`:** `pendingJournalDetected` and `pendingJournalChanged` fire with expected arguments; `DiagnosticsDialog::reportText()` reports `PENDING` before recovery and `OK` after; `cleanOrphanTempFiles()` sweeps stale temp files. |
| `tests/CliTuiTests/TestTuiParity.cpp` | 1. **TUI Startup Detection:** Constructing `TuiApp` with a workspace containing `rename_journal.json` sets `state().pendingRenameJournal == true` and warning `statusText`.<br>2. **Doctor Modal Interactive Recovery:** Pressing `'D'` shows `PENDING` in `modalLines`; pressing `'r'` rolls back the journal and clears `pendingRenameJournal`; pressing `'c'` sweeps orphan temp files and reports count. |
