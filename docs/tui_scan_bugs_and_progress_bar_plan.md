# Issue Report & Implementation Plan: `tfm-tui` Scanning Defects & Live Progress Bar

## 1. Issue Summary

Users running `tfm-tui` interactively observe two tightly coupled problems:
1. **Scanning appears broken or hung:** Adding a source (especially by pasting a path or using `~/...`) and pressing `Enter`/`R` leaves the status bar stuck at `Scanning 1 source(s)...` with empty tabs.
2. **No live progress indicator:** While a scan, media probe, or duplicate scan is running, `tfm-tui` renders no progress bar or active subtask feedback on any tab other than manually switching to tab `6` (`Tasks`).

---

## 2. Root Cause Analysis

### Defect 1 — POSIX `NativeTerminal::pollKey()` Drops 2 of Every 3 Pasted Bytes
- **Location:** [apps/tui/NativeTerminal.cpp](../apps/tui/NativeTerminal.cpp)
- **Cause:** `NativeTerminal::pollKey()` reads up to 3 bytes (`::read(STDIN_FILENO, buf, 3)`). Whenever `buf[0]` is not an arrow escape sequence (`\x1B[A..D`), it emits only `buf[0]` and silently discards `buf[1]` and `buf[2]`.
- **Impact:** Pasting `/media/library/Videos` into the `Add Source` modal drops ~66% of characters, registering a mangled nonexistent path. Fast typing can also lose characters.

### Defect 2 — Failed Scans Never Notify UI (`Status` Stuck Forever)
- **Location:** [libs/MediaCore/LibraryWorkspace.cpp](../libs/MediaCore/LibraryWorkspace.cpp)
- **Cause:** When `FileScanner::scanWithSettings()` returns `err != FileError::Ok` (e.g., `NotFound` or `PermissionDenied`), the worker calls `taskTracker_.markFinished(jobId, TaskState::Failed)` and returns **without** pushing a failure record onto `completedScans_` or invoking `notifyEventReady()`.
- **Impact:** `drainCompleted()` returns an empty `statusText`, so `tfm-tui` remains stuck on `"Scanning 1 source(s)..."` indefinitely with no error feedback.

### Defect 3 — No Leading `~` Home-Directory Expansion on Source Paths
- **Location:** [libs/MediaCore/LibraryWorkspace.cpp](../libs/MediaCore/LibraryWorkspace.cpp)
- **Cause:** `LibraryWorkspace::addSource()` trims whitespace and validates non-empty/no-NUL/non-duplicate paths, but stores literal `"~/Videos"` without expanding leading `~` to the user's home directory.
- **Impact:** `LocalFileSystem` fails with `FileError::NotFound`, triggering Defect 2.

### Defect 4 — No Live Progress Bar in `TuiRenderer`
- **Location:** [apps/tui/TuiTypes.h](../apps/tui/TuiTypes.h), [apps/tui/TuiApp.cpp](../apps/tui/TuiApp.cpp), [apps/tui/TuiRenderer.cpp](../apps/tui/TuiRenderer.cpp)
- **Cause:** `TuiApp::syncWorkspace()` populates `TuiTab::Tasks` from `workspace_->tasksSnapshot()`, but `TuiState` has no active-task progress summary and `TuiRenderer::render()` draws no progress bar.
- **Impact:** Users see zero visual progress (`%`, bar, active task count, current folder/file) while scans or probes run on `Files`, `Movies`, `TV Shows`, `Music`, `Dups`, or `Map`.

### ASCII Defect & Fix Overview

```
+-------------------------------------------------------------------------------+
|                      tfm-tui SCAN & PROGRESS PIPELINE                         |
|                                                                               |
|  [User Input / Paste]                                                         |
|     BEFORE: read(fd, buf, 3) -> drops buf[1], buf[2]                          |
|     AFTER : read 1 byte; read escape tail only when byte == 0x1B              |
|         │                                                                     |
|         ▼                                                                     |
|  [LibraryWorkspace::addSource]                                                |
|     BEFORE: literal "~/Videos" -> NotFound                                    |
|     AFTER : expand leading "~" / "~/" via home directory helper               |
|         │                                                                     |
|         ▼                                                                     |
|  [LibraryWorkspace::scanAllSources Worker]                                    |
|     BEFORE: err != Ok -> markFinished(Failed) -> silent return (stuck UI!)    |
|     AFTER : err != Ok -> push FailedScan(root, err) + notifyEventReady()      |
|         │                                                                     |
|         ▼                                                                     |
|  [TuiApp::syncWorkspace -> TuiRenderer]                                       |
|     BEFORE: no progress bar; status stuck on "Scanning 1 source(s)..."        |
|     AFTER : live progress bar row above footer when activeTasks > 0:          |
|             "[######----] 60% (1 task) Probing: Dune.mkv"                     |
+-------------------------------------------------------------------------------+
```

### Mermaid Fix Flow

```mermaid
flowchart TD
    IN["POSIX stdin (typing / paste)"] --> NT["NativeTerminal::pollKey()<br/>1-byte read + 0x1B sequence peek"]
    NT --> ADD["LibraryWorkspace::addSource()<br/>trim + expand leading ~"]
    ADD --> SCAN["LibraryWorkspace::scanAllSources()<br/>worker thread"]
    SCAN -->|"Ok"| OK["push CompletedScan -> notifyEventReady()"]
    SCAN -->|"Error"| FAIL["push FailedScan(path, err) -> notifyEventReady()"]
    SCAN -->|"Progress"| TT["TaskTracker snapshot"]
    OK & FAIL & TT --> SYNC["TuiApp::syncWorkspace() (50ms tick)"]
    SYNC --> REND["TuiRenderer::render()<br/>live progress bar row + error/done status"]
```

---

## 3. Detailed TDD Implementation Plan

### Step 1 — Baseline & RED Reproducer Tests
Write failing tests reproducing each defect before patching production code:
1. **Defect 1 (POSIX multi-byte paste):** Unit-test a pure byte-stream parser helper extracted from [NativeTerminal.cpp](../apps/tui/NativeTerminal.cpp) (so it runs deterministically offline without a real TTY) proving that feeding `"/media/library/Videos"` in a single read chunk yields every character without dropping bytes, while `"\x1B[A"`..`"\x1B[D"` still yield `Up`/`Down`/`Right`/`Left` and standalone `"\x1B"` yields `Escape`.
2. **Defect 2 (Failed scan notification):** In [TestLibraryWorkspace.cpp](../tests/MediaCoreTests/TestLibraryWorkspace.cpp), verify scanning `"/does_not_exist_root"` fires `eventNotifier` and `drainCompleted().statusText` contains `"Scan failed"` and `"/does_not_exist_root"`.
3. **Defect 3 (`~` expansion):** In [TestLibraryWorkspace.cpp](../tests/MediaCoreTests/TestLibraryWorkspace.cpp), verify `expandHomePath("~/Videos", "/mnt/alice")` -> `"/mnt/alice/Videos"`, `"~"` -> `"/mnt/alice"`, `"~bob/Videos"` -> unchanged, and empty home -> unchanged.
4. **Defect 4 (Live progress bar):** In [TestTuiApp.cpp](../tests/CliTuiTests/TestTuiApp.cpp), verify that when `TuiState` has active tasks (`activeTasks > 0U`), `TuiRenderer::render()` draws a `[######----] 60%` progress bar row above the footer and clips safely on narrow/short terminals (`60x10`, `20x6`).
- **Verify:** New tests fail (RED) before production edits.

### Step 2 — Fix Defect 1 in `NativeTerminal.cpp`
- File: [apps/tui/NativeTerminal.cpp](../apps/tui/NativeTerminal.cpp)
- On POSIX:
  - Read **1 byte** (`char ch{0}; ::read(STDIN_FILENO, &ch, 1U)`).
  - Only when `ch == '\x1B'`, poll `STDIN_FILENO` for `5` ms; if follow-up bytes are ready, read `[` + direction byte (`A`/`B`/`C`/`D`) to emit `Up`/`Down`/`Right`/`Left` (and drain any remaining CSI tail bytes safely so unknown escape sequences don't inject garbage characters into `inputPath`).
  - Handle `\t`, `\r`/`\n`, `127`/`\b`, and printable ASCII identically.
- **Verify:** Pasted multi-character strings preserve 100% of characters; arrow keys and standalone `Esc` remain responsive.

### Step 3 — Fix Defects 2 & 3 in `LibraryWorkspace.{h,cpp}`
- Files: [libs/MediaCore/LibraryWorkspace.h](../libs/MediaCore/LibraryWorkspace.h), [libs/MediaCore/LibraryWorkspace.cpp](../libs/MediaCore/LibraryWorkspace.cpp).
- **Defect 2:**
  - Add `tfm::file::FileError error{tfm::file::FileError::Ok}` and `std::string rootPath{}` to `CompletedScan`.
  - On `err != tfm::file::FileError::Ok` in `scanAllSources()`:
    - Push a `CompletedScan` with `error = err` and `rootPath = rootStd` onto `completedScans_`.
    - Call `taskTracker_.markFinished(jobId, TaskState::Failed)` and `notifyEventReady()`.
  - In `drainCompleted()`:
    - When `done.error != FileError::Ok`, format a clear failure status (`"Scan failed (" + done.rootPath + "): " + fileErrorLabel(done.error)`) without overwriting valid prior catalog entries for that source.
- **Defect 3:**
  - Add a cross-platform `expandLeadingTilde(std::string_view path)` helper (using `HOME` on POSIX and `USERPROFILE` on Windows) called in `addSource()` after trimming:
    - `"~"` -> `<home>`
    - `"~/foo"` or `"~\\foo"` -> `<home>/foo`
    - `"~other/foo"` -> untouched
- **Verify:** `TestLibraryWorkspace` RED tests turn GREEN; `TestFileManagerQt` remains 100% green (failed scans in GUI now also surface a clear status message!).

### Step 4 — Fix Defect 4 (Live Progress Bar) in `TuiTypes.h`, `TuiApp.cpp`, `TuiRenderer.cpp`
- [apps/tui/TuiTypes.h](../apps/tui/TuiTypes.h):
  - Add lightweight `TuiTaskProgress` fields to `TuiState` (zero breaking changes, `{}` defaults):
    - `std::size_t activeTaskCount{0U};`
    - `int activeTaskPercent{-1};` (`-1` = indeterminate, `0..100` = determinate)
    - `std::string activeTaskLabel{};` (e.g. `"Scan /movies"` or `"Probing: Dune.mkv"`)
- [apps/tui/TuiApp.cpp](../apps/tui/TuiApp.cpp):
  - In `syncWorkspace()`, compute `activeTaskCount`, `activeTaskPercent` (same determinate/indeterminate aggregation as `TaskTracker::aggregatePercent()`), and `activeTaskLabel` from `workspace_->tasksSnapshot()` on every 50 ms tick.
- [apps/tui/TuiRenderer.cpp](../apps/tui/TuiRenderer.cpp):
  - When `(state.activeTaskCount > 0U) && (rows >= 7U)`:
    - Reserve row `rows - 2U` as the live progress bar row (reducing `bodyHeight` by 1 so the split panes shrink cleanly without overlapping).
    - Render an ASCII proportional bar `[######----] 60% (1 task) <activeTaskLabel>` (or `[<===>     ] ... (1 task) <activeTaskLabel>` when indeterminate `percent < 0`), clipped safely to `cols`.
  - When `state.activeTaskCount == 0U`, the layout is 100% identical to before (preserves all existing `VirtualScreen` layout tests!).
- **Verify:** All 10 existing `TestTuiApp` tests pass unchanged, plus new progress-bar rendering and narrow-terminal clipping tests pass.

### Step 5 — Full Regression & Compliance Verification Gate
- Run dual build matrix (Zero-Qt + Qt6, `-Werror`, hardening) and full CTest (`257+` tests, 100% pass).
- Run ASan + LSan + UBSan on `TestLibraryWorkspace` and `TestCliTui`.
- Run all static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`).

---

## 4. Edge-Case Test Matrix

| Defect | Edge Cases Covered |
| :--- | :--- |
| **1. POSIX Input** | Multi-byte paste (`"/media/a/b/c"`), arrow keys (`\x1B[A..D`), standalone `Esc`, unknown CSI sequence (`\x1B[200~`), `Backspace` (`0x7F` & `\b`), `\r` & `\n`. |
| **2. Failed Scan** | Nonexistent root sets `"Scan failed (...): NotFound"` and fires `eventNotifier`; mixed valid + invalid roots populates valid source while reporting error on invalid source. |
| **3. Tilde Expand** | `"~"`, `"~/Videos"`, `"~user/Videos"` (unchanged), `"/abs/path"` (unchanged), empty `$HOME` (unchanged). |
| **4. Progress Bar** | `0%`, `50%`, `100%`, indeterminate (`-1`), multiple active tasks `(2 tasks)`, narrow terminal (`40x8`), very short terminal (`20x6` skips progress row safely), `activeTaskCount == 0U` leaves layout unchanged. |
