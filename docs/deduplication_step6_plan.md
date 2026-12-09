# Step 6: CLI, TUI & Qt6 GUI Integration — Implementation Plan

> Parent plan: [deduplication_plan.md](deduplication_plan.md) (Step 6) | Prerequisites: [deduplication_step0_baseline.md](deduplication_step0_baseline.md), [deduplication_step1_plan.md](deduplication_step1_plan.md), [deduplication_step2_plan.md](deduplication_step2_plan.md), [deduplication_step3_plan.md](deduplication_step3_plan.md), [deduplication_step4_plan.md](deduplication_step4_plan.md), [deduplication_step5_plan.md](deduplication_step5_plan.md)

## 1. Objective

Expose both Tier 1 deduplication engines (`ExactDuplicateFinder` in `libs/FileCore` and `MediaDuplicateFinder` / `QualityRanker` in `libs/MediaCore`) across all three user-facing presentation clients while strictly enforcing repository layer boundaries:

1. **CLI (`apps/cli`, zero Qt):**
   - Add `tfm-cli dup files <dirs...> [--verify byte|hash] [--min-size <bytes>] [--include-empty] [--include-hardlinks] [--json]`
   - Add `tfm-cli dup media <dirs...> [--kind all|video|audio] [--threshold <0.0-1.0>] [--decoder auto|ffmpeg|gstreamer|ffmpeg-cli|gstreamer-cli|none] [--ffmpeg <path>] [--gst-launch <path>] [--json]`
   - Emit deterministic human-readable tables (via `DisplayFormat::formatSize()`) and `--json` payloads; CLI `dup` is strictly read-only (never deletes files).
2. **TUI (`apps/tui`, zero Qt):**
   - Add a `Duplicates` tab (`TuiTab::Duplicates`, key `'7'`) in `TuiTypes.h`, `TuiState`, `TuiRenderer`, and `TuiApp` displaying grouped duplicate sets, `[KEEP]` badges, match reasons, confidence %, per-file size, and total reclaimable space.
3. **Qt6 Tier 2 Adapter (`libs/FileManagerQt`):**
   - Add `DuplicateTreeModel` (`QAbstractItemModel`, 2-level group -> copy tree) exposing group summaries, file paths, human-readable sizes, quality/codec/resolution info, confidence %, match reasons, `[KEEP]` recommendations, and user check-states for safe cleanup.
   - Extend `FileManagerController` with `duplicateModel()`, `startExactDupScan()`, `startMediaDupScan()`, and `removeSelectedDuplicates()` tracked through `TaskTracker` / `TaskListModel`.
4. **Qt6 Tier 3 GUI (`apps/gui-qt`):**
   - Add a **Duplicates** workspace page (rail index `5`) in `MainWindow` with mode selector (`Exact Byte-by-Byte Files` vs `Perceptual Media`), decoder selector (`Auto`, `FFmpeg`, `GStreamer`, `Metadata Only`), `QTreeView` bound to `DuplicateTreeModel`, `Select Non-Keep` helper, and `Delete Checked...` behind an explicit `QMessageBox` confirmation dialog.

---

## 2. Blast-Radius & Layer-Boundary Invariants

| Module / Seam | Tier | Compatibility Invariant |
| :--- | :--- | :--- |
| `apps/cli/CliTypes.h`, `CliParser.{h,cpp}`, `CliApp.{h,cpp}`, `CliOutput.{h,cpp}` | Tier 3 (Zero Qt) | Additive `CliCommandKind::Dup` and `DupMode`; all existing `init`/`scan`/`nfo`/`rename`/`sync` flags, exit codes (`CliExitCode`), and JSON schemas remain unchanged. |
| `apps/tui/TuiTypes.h`, `TuiState.{h,cpp}`, `TuiRenderer.{h,cpp}`, `TuiApp.{h,cpp}` | Tier 3 (Zero Qt) | Additive `TuiTab::Duplicates` appended after `TuiTab::Tasks` so keys `'1'..'6'` and existing tab indices stay identical. |
| `libs/FileManagerQt/FileManagerController.{h,cpp}` | Tier 2 (Qt6) | Additive model accessor, slots, and `duplicatesUpdated` signal; all existing models, signals, and `scanAllSources()` behavior remain unchanged. |
| `apps/gui-qt/MainWindow.{h,cpp}` | Tier 3 (Qt6) | Communicates **only** with `FileManagerController` (never directly with `ExactDuplicateFinder` or `MediaDuplicateFinder`). Appends `Duplicates` as page index `5` so existing `selectPage(0..4)` tests remain valid. |

---

## 3. Architecture & Data Flow

### ASCII Diagram: Tier 2 & Tier 3 Deduplication Integration

```text
+-------------------------------------------------------------------------------+
|               TIER 3 PRESENTATION & TIER 2 ADAPTER INTEGRATION                |
|                                                                               |
|  [apps/cli (Zero Qt)]                 [apps/tui (Zero Qt)]                    |
|   CliParser: dup files / dup media     TuiTab::Duplicates (key '7')           |
|       |                                    |                                  |
|       v                                    v                                  |
|   CliApp::runDup()                     TuiApp::loadExact/MediaDuplicates()    |
|   • ExactDuplicateFinder::find()       • Grouped items + [KEEP] + reasons     |
|   • MediaDuplicateFinder::find()       • Total reclaimable space in footer    |
|   • Table / --json (read-only)                                                |
|                                                                               |
|  [apps/gui-qt (Tier 3 Qt6)]                                                   |
|   MainWindow -> Duplicates Page (index 5)                                     |
|   • Mode: Exact Files / Perceptual Media                                      |
|   • Decoder: Auto / FFmpeg / GStreamer / Metadata Only                        |
|   • QTreeView (DuplicateTreeModel) + Select Non-Keep + Delete Checked         |
|   • Mandatory QMessageBox confirmation before any file deletion               |
|       | (strictly via Tier 2 facade)                                          |
|       v                                                                       |
|  [libs/FileManagerQt (Tier 2 Qt6)]                                            |
|   FileManagerController                                                       |
|   • startExactDupScan()  --+--> TaskScheduler + TaskTracker (cancelable)      |
|   • startMediaDupScan()  --+--> invokes Tier 1 Exact/MediaDuplicateFinder     |
|   • removeSelectedDuplicates() -> deletes ONLY checked rows via IFileSystem   |
|   • DuplicateTreeModel (2-level QAbstractItemModel: Group -> Copy items)      |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Safe Cleanup & Scan Lifecycle Across Clients

```mermaid
flowchart TD
    USER["User Action"] --> CLIENT{"Client"}

    CLIENT -->|tfm-cli dup| CLI1["CliParser::parse()"]
    CLI1 --> CLI2{"Mode?"}
    CLI2 -->|files| EX1["FileScanner -> ExactDuplicateFinder::find()"]
    CLI2 -->|media| MD1["FileScanner + BuiltinMediaProbe -> MediaDuplicateFinder::find()"]
    EX1 --> CLIOUT["Format Table or JSON (Read-Only)"]
    MD1 --> CLIOUT

    CLIENT -->|tfm-tui| TUI1["Switch to TuiTab::Duplicates ('7')"]
    TUI1 --> TUI2["Render Grouped Duplicates + Reclaimable Total"]

    CLIENT -->|tfm-gui| GUI1["FileManagerController::startExactDupScan / startMediaDupScan"]
    GUI1 --> BG["TaskScheduler Worker + TaskTracker Progress/Cancel"]
    BG --> MODEL["Populate DuplicateTreeModel on GUI Thread"]
    MODEL --> CHECK["User Checks Copies (or clicks Select Non-Keep)"]
    CHECK --> CONFIRM{"QMessageBox Confirmation?"}
    CONFIRM -->|Yes| DEL["FileManagerController::removeSelectedDuplicates() -> IFileSystem::removeFile()"]
    CONFIRM -->|No| CANCEL["No Files Modified"]
```

---

## 4. Detailed File-by-File Design

### 4.1 CLI (`apps/cli/`)
- **`CliTypes.h`:**
  - Add `CliCommandKind::Dup`.
  - Add `enum class DupMode : std::uint8_t { ExactFiles = 0U, PerceptualMedia };`.
  - Extend `CliRequest` with:
    - `DupMode dupMode{DupMode::ExactFiles};`
    - `tfm::file::ExactCompareStrategy dupVerify{tfm::file::ExactCompareStrategy::DirectByteByByte};`
    - `tfm::file::EmptyFilePolicy dupEmptyPolicy{tfm::file::EmptyFilePolicy::SkipEmpty};`
    - `tfm::file::HardlinkPolicy dupHardlinkPolicy{tfm::file::HardlinkPolicy::SkipSameInode};`
    - `std::uint64_t dupMinBytes{1U};`
    - `tfm::media::MediaDupFilter dupMediaFilter{tfm::media::MediaDupFilter::All};`
    - `tfm::media::MediaDecoderBackend dupDecoder{tfm::media::MediaDecoderBackend::Auto};`
    - `float dupThreshold{0.75F};`
    - `std::string ffmpegPath{};`
    - `std::string gstLaunchPath{};`
- **`CliParser.cpp`:**
  - Add `parseDup()` (zero `std::regex`, strict flag validation, finite range check `threshold in [0.10, 1.0]`, explicit `parseDecoderBackend()` for `--decoder`, `UsageError` on unknown flag or missing dir).
  - Update `usageText()` with concise `dup files` and `dup media` usage lines.
- **`CliApp.{h,cpp}` & `CliOutput.{h,cpp}`:**
  - Add `runDup(const CliRequest& req)`:
    - `DupMode::ExactFiles`: scans `req.scanDirs` via `FileScanner::scanMulti()`, calls `ExactDuplicateFinder::fromScanResults()` and `ExactDuplicateFinder::find()`, formats report via `CliOutput::writeExactDup()`.
    - `DupMode::PerceptualMedia`: scans `req.scanDirs`, classifies Video/Audio entries, probes `TechInfo` with `BuiltinMediaProbe`, builds `MediaDupCandidate`s (populating title/year from filename stem via `MediaScanSettings::cleanTitle()`), creates decoder via `MediaFingerprinter::createDecoder(req.dupDecoder, req.ffmpegPath, req.gstLaunchPath)`, runs `MediaDuplicateFinder::find()`, and formats report via `CliOutput::writeMediaDup()`.
  - JSON output escapes all strings cleanly and includes: `mode`, `groupCount`, `reclaimableBytes`, and `groups[]` (`id`, `kind`, `confidence`, `reasons`, `reclaimableBytes`, `items[]` with `path`, `sizeBytes`, `recommendedKeep`, `qualityScore`).

### 4.2 TUI (`apps/tui/`)
- **`TuiTypes.h`:**
  - Append `Duplicates` to `TuiTab`.
  - Add `std::string dupSummary{};` to `TuiState` (e.g. `"2 groups | Reclaimable: 1.50 GiB"`).
- **`TuiState.cpp` & `TuiRenderer.cpp`:**
  - Map key `'7'` to `TuiTab::Duplicates` and include `7:Dups` in the top tab strip.
  - Render `TuiTab::Duplicates` items cleanly with `[KEEP]` prefix, confidence %, match reasons, and `dupSummary` in the status/inspector header.
- **`TuiApp.{h,cpp}`:**
  - Add `loadExactDuplicates(const tfm::file::ExactDupReport& report)` and `loadMediaDuplicates(const tfm::media::MediaDupReport& report)` populating `TuiTab::Duplicates` items and `state_.dupSummary` using `tfm::file::DisplayFormat::formatSize()`.

### 4.3 Qt6 Tier 2 Adapter (`libs/FileManagerQt/`)
- **`DuplicateTreeModel.{h,cpp}`** (new co-located files registered in `libs/FileManagerQt/CMakeLists.txt`):
  - 2-level `QAbstractItemModel` (top-level group nodes -> child copy nodes) with 6 columns:
    `0: Path / Group`, `1: Size`, `2: Quality / Details`, `3: Confidence`, `4: Reason`, `5: Keep`.
  - Child rows support `Qt::ItemIsUserCheckable` (`Qt::CheckStateRole`).
  - Methods (all `< 30` chars):
    - `setExactReport(const tfm::file::ExactDupReport& report)`
    - `setMediaReport(const tfm::media::MediaDupReport& report)`
    - `clear()`
    - `selectNonKeep()` *(checks all copies where `!recommendedKeep`, unchecks `recommendedKeep`)*
    - `checkedPaths() const`
    - `checkedBytes() const noexcept`
    - `groupCount() const noexcept`
    - `totalReclaimableBytes() const noexcept`
    - `removePaths(const std::vector<std::string>& removed)` *(prunes deleted children and collapses singleton groups)*
- **`FileManagerController.{h,cpp}`:**
  - Own `DuplicateTreeModel duplicateModel_{this};` and expose `duplicateModel()`.
  - `Q_INVOKABLE void startExactDupScan(tfm::file::ExactCompareStrategy strategy = tfm::file::ExactCompareStrategy::DirectByteByByte);`
  - `Q_INVOKABLE void startMediaDupScan(tfm::media::MediaDupFilter filter = tfm::media::MediaDupFilter::All, tfm::media::MediaDecoderBackend backend = tfm::media::MediaDecoderBackend::Auto, float minConfidence = 0.75F);`
  - `[[nodiscard]] Q_INVOKABLE int removeSelectedDuplicates();` *(iterates `duplicateModel_.checkedPaths()`, deletes each via `fs_.removeFile()`, prunes successfully removed paths from `duplicateModel_`, emits `duplicatesUpdated` and `statusChanged`)*.
  - Signal: `void duplicatesUpdated(int groupCount, qint64 reclaimableBytes);`

### 4.4 Qt6 Tier 3 GUI (`apps/gui-qt/`)
- **`MainWindow.{h,cpp}`:**
  - Append `"Duplicates"` to `navRail_` and a dedicated `QWidget` page to `centerStack_` (index `5`).
  - Top bar on the Duplicates page:
    - Mode combo (`Exact Byte-by-Byte Files`, `Perceptual Media`).
    - Decoder combo (`Auto`, `FFmpeg`, `GStreamer`, `Metadata Only`) toggled by mode.
    - Buttons: `Scan Duplicates`, `Select Non-Keep`, `Delete Checked...`.
  - `QTreeView* duplicateView_` bound to `controller_.duplicateModel()`.
  - `Delete Checked...` handler: if `checkedPaths().empty()`, updates status bar; otherwise opens `QMessageBox::warning` showing exact file count and formatted reclaimable bytes (`DisplayFormat::formatSize()`) with `Yes`/`No` (default `No`), calling `controller_.removeSelectedDuplicates()` **only** on explicit `QMessageBox::Yes`.

---

## 5. Test Matrix

| Test Suite | Test Cases Added | Coverage Focus |
| :--- | :--- | :--- |
| `tests/CliTuiTests/TestCliParser.cpp` | `ParsesDupFilesAndMediaFlagsAndRejectsInvalidValues` | All `dup files` and `dup media` flags, `--decoder` variants, invalid `--threshold` / `--verify` / `--kind` / missing dirs -> `CliExitCode::UsageError`. |
| `tests/CliTuiTests/TestCliApp.cpp` | `DupFilesAndDupMediaProduceDeterministicTableAndJson` | End-to-end `tfm-cli dup files --json` and `tfm-cli dup media --decoder none --json` over `MockFileSystem`; verifies exact group counts, reclaimable bytes, and zero file modification. |
| `tests/CliTuiTests/TestTuiApp.cpp` | `NavigatesToDuplicatesTabAndRendersReclaimableSummary` | Loads exact & media duplicate reports into `TuiApp`, switches to `'7'` (`TuiTab::Duplicates`), verifies `[KEEP]` badge and reclaimable summary rendered to `VirtualScreen`. |
| `tests/FileManagerQtTests/TestFileManagerQt.cpp` | `DuplicateTreeModelAndControllerScanSelectAndSafeDelete` | Exercises `startExactDupScan`, `startMediaDupScan`, `DuplicateTreeModel` 2-level hierarchy & `selectNonKeep()`, verifies `removeSelectedDuplicates()` deletes only checked non-keep files via `MockFileSystem` and preserves the kept copy. |

---

## 6. Verifiable Execution Steps (`Step -> verify: [check]`)

| Substep | Action | Verification Check |
| :--- | :--- | :--- |
| **6.1** | Implement `tfm-cli dup files` and `tfm-cli dup media` in `apps/cli/CliTypes.h`, `CliParser.{h,cpp}`, `CliApp.{h,cpp}`, `CliOutput.{h,cpp}`; add unit tests in `TestCliParser.cpp` and `TestCliApp.cpp`. | `TestCliTui` compiles with zero warnings and passes all CLI parser/app tests; `enforce_zero_qt` passes. |
| **6.2** | Implement `TuiTab::Duplicates` view and duplicate loaders in `apps/tui/TuiTypes.h`, `TuiState.{h,cpp}`, `TuiRenderer.{h,cpp}`, `TuiApp.{h,cpp}`; add test in `TestTuiApp.cpp`. | `TestCliTui` passes all TUI tests; zero Qt dependencies. |
| **6.3** | Implement `libs/FileManagerQt/DuplicateTreeModel.{h,cpp}` and `FileManagerController` dup scan / safe removal hooks; add `Duplicates` page in `apps/gui-qt/MainWindow.{h,cpp}`; add tests in `TestFileManagerQt.cpp`. | `FileManagerQt`, `tfm-gui`, and `TestFileManagerQt` compile with zero warnings and pass 100%. |
| **6.4** | Run full CTest suite (`build`), static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`), and verify zero regressions across all 137+ tests. | 100% green across full CTest and all static compliance checks. |
