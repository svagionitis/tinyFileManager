# Automatic Scan-Time Media Probing & Bottom Progress Bar Reporting — Implementation Plan

> Related docs: [media_probe_ui_presentation_plan.md](media_probe_ui_presentation_plan.md) | [full_container_disc_probing_plan.md](full_container_disc_probing_plan.md) | [multi_source_and_task_bar_plan.md](multi_source_and_task_bar_plan.md) | [parallel_scanner_plan.md](parallel_scanner_plan.md)

---

## 1. Problem Statement & Root-Cause Audit

Currently, technical media probing (`CompositeMediaProbe`) only runs when the user manually clicks **Re-probe Media** (or during duplicate scans). During normal library scans (`Scan All Sources`), probing is skipped and the bottom progress bar (`TaskProgressBarWidget`) never reports probing progress:

1. **Disabled by Default:** `probeMediaOnScan` defaults to `false` in [MediaScanSettings.h](../libs/MediaCore/MediaScanSettings.h#L47) and in all three module configs (`MoviesConfig`, `TvShowsConfig`, `MusicConfig`) in [ModuleConfigs.h](../libs/MediaCore/ModuleConfigs.h#L82).
2. **No Progress or Cancellation Seam in `MediaLibraryIndexer`:** [MediaLibraryIndexer.h](../libs/MediaCore/MediaLibraryIndexer.h) does not accept a `CancelToken` or a progress callback, so `FileManagerController::scanAllSources()` cannot drive `TaskTracker::updateProgress()` while probing Movies, TV Shows, or Songs, nor interrupt a long probing pass when the user clicks Cancel in `TaskPopupDialog`.
3. **No Unchanged-File Probe Cache Before Indexing:** `CatalogSnapshotCodec::mergeMovies` / `mergeShows` / `mergeSongs` runs *after* `MediaLibraryIndexer` completes, so enabling auto-probing without pre-seeding prior `TechInfo` would redundantly re-probe unchanged files on every re-scan.
4. **No UI Toggle in `ScanSettingsDialog`:** [ScanSettingsDialog.h](../apps/gui-qt/ScanSettingsDialog.h) does not expose a checkbox to toggle `probeMediaOnScan`, and `FileManagerController::updateMediaScanSettings()` does not sync `probeMediaOnScan` into `moduleConfigs_`.

---

## 2. Architecture & Progress Flow

### ASCII Architecture Diagram

```text
+-------------------------------------------------------------------------------+
|          AUTOMATIC SCAN + PROBE PIPELINE WITH BOTTOM PROGRESS BAR             |
|                                                                               |
|  [FileManagerController::scanAllSources()]                                    |
|    1. Build priorFiles map {relPath -> MediaFile(size, mtime, tech)}          |
|    2. Create TrackedHandle job in TaskTracker ("Scan <root>")                 |
|    3. Submit worker to TaskScheduler:                                         |
|         |                                                                     |
|         +--> Phase A: FileScanner::scanWithSettings(...)                      |
|         |      • TaskTracker::updateProgress(jobId, done, total, "Scanning")  |
|         |      • Checks CancelToken                                           |
|         |                                                                     |
|         +--> Phase B: MediaLibraryIndexer::index{Movies|TvShows|Music|Auto}() |
|         |      • Receives IndexProbeOptions{probe, cancel, onProgress,        |
|         |                                   priorFiles}                       |
|         |      • For each Video/Audio file:                                   |
|         |          - If priorFiles matches (relPath, size, mtime) & hasTech:  |
|         |              reuse cached TechInfo (0 disk/FFmpeg I/O)              |
|         |          - Else:                                                    |
|         |              CompositeMediaProbe::probe()                           |
|         |          - Emit onProgress(completed, total, "Probing: <file>")     |
|         |              -> TaskTracker::updateProgress(jobId, ...)             |
|         |              -> Qt::QueuedConnection -> TaskProgressBarWidget       |
|         |          - Check CancelToken before each file                       |
|         |                                                                     |
|         +--> Phase C: GUI Thread Commit                                       |
|                • Merge user edits (watched/tags/ratings)                      |
|                • Rebuild models & save snapshot (full TechInfo)               |
|                • Refresh Inspector if selected Movie/Show/Song updated        |
|                • TaskTracker::markFinished(jobId, Completed / Cancelled)      |
+-------------------------------------------------------------------------------+
```

### Mermaid Sequence Diagram

```mermaid
sequenceDiagram
    participant UI as MainWindow / TaskProgressBarWidget
    participant CTRL as FileManagerController
    participant TT as TaskTracker
    participant SCAN as FileScanner
    participant IDX as MediaLibraryIndexer + CompositeMediaProbe

    UI->>CTRL: scanAllSources()
    CTRL->>TT: createTask("Scan <root>")
    CTRL->>SCAN: scanWithSettings(cancel, onScanProgress)
    SCAN-->>TT: updateProgress(done, total, currentPath)
    TT-->>UI: tasksChanged(remaining, pct, headline)

    CTRL->>IDX: indexMovies/Music/Auto(entries, settings, probeOpts)
    loop Each uncached Video/Audio file
        IDX->>IDX: check cancel.isCanceled()
        IDX->>IDX: reuse priorTech or probe(fs, path)
        IDX-->>TT: updateProgress(k, N, "Probing: " + fileName)
        TT-->>UI: tasksChanged(remaining, pct, "Probing: ...")
    end

    IDX-->>CTRL: indexed Movies / Shows / Songs (with TechInfo)
    CTRL->>TT: markFinished(Completed)
    CTRL-->>UI: rebuildMergedFiles() + refresh selected Inspector
```

---

## 3. Phased Implementation Plan

### Step 1 — Enable `probeMediaOnScan` by Default in Tier 1 Core Configs
- **Files:** [MediaScanSettings.h](../libs/MediaCore/MediaScanSettings.h), [ModuleConfigs.h](../libs/MediaCore/ModuleConfigs.h)
- **Changes:**
  1. Change `MediaScanSettings::probeMediaOnScan` default from `false` to `true`.
  2. Change `MoviesConfig::probeMediaOnScan`, `TvShowsConfig::probeMediaOnScan`, and `MusicConfig::probeMediaOnScan` defaults from `false` to `true`.
  3. Audit existing unit tests in `tests/MediaCoreTests/TestMediaScanSettings.cpp`, `TestModuleConfigs.cpp`, and `TestMediaLibraryIndexer.cpp` to ensure tests that explicitly check default values are updated cleanly (without weakening assertions).
- **Verify:**
  - `MediaScanSettings{}.probeMediaOnScan == true` and `MoviesConfig{}.probeMediaOnScan == true` / `TvShowsConfig{}.probeMediaOnScan == true` / `MusicConfig{}.probeMediaOnScan == true`.

### Step 2 — Add Progress, Cancellation & Unchanged-File Cache to `MediaLibraryIndexer`
- **Files:** [MediaLibraryIndexer.h](../libs/MediaCore/MediaLibraryIndexer.h), [MediaLibraryIndexer.cpp](../libs/MediaCore/MediaLibraryIndexer.cpp)
- **Changes:**
  1. Add lightweight Tier 1 (zero-Qt) progress and options structs in `MediaLibraryIndexer.h`:
     ```cpp
     struct IndexProgress final {
         std::uint64_t completed{0U};
         std::uint64_t total{0U};
         std::string currentFile{};
     };

     using IndexProgressCallback = std::function<void(const IndexProgress&)>;

     using PriorMediaFileMap = std::map<std::string, MediaFile, std::less<>>;

     struct IndexProbeOptions final {
         const IMediaProbe* probe{nullptr};
         const tfm::file::CancelToken* cancel{nullptr};
         IndexProgressCallback onProgress{};
         const PriorMediaFileMap* priorFiles{nullptr};
     };
     ```
  2. Update `indexMovies`, `indexTvShows`, `indexMusic`, and `indexAuto` to accept `const IndexProbeOptions& probeOpts = {}` (replacing the bare `const IMediaProbe* probe = nullptr` parameter — no backward compatibility needed).
  3. Pre-pass before probing:
     - For each probeable `MediaFile` (`Video` or `Audio`), check `probeOpts.priorFiles`: if an entry with matching `relativePath`, `size`, and `mtime` already has valid `hasProbedTech(prior.tech)`, copy `prior.tech` directly without invoking `IMediaProbe`.
     - Count `totalToProbe` across remaining unprobed `Video`/`Audio` files.
  4. Probing loop:
     - Before probing each file, check `probeOpts.cancel != nullptr && probeOpts.cancel->isCanceled()` and stop immediately if canceled.
     - Probe via `activeProbe->probe(...)`, backfill `Song::durationSec` and `Movie::runtime` from `durationMs`.
     - Increment `completed` and invoke `probeOpts.onProgress(IndexProgress{completed, totalToProbe, mf.relativePath})` when `onProgress` is set.
     - In `indexAuto()`, compute a unified `totalToProbe` across Movies, TV Shows, and Songs (or forward offset progress) so the bottom progress bar never jumps backward between media categories.
- **Verify:**
  - Unit tests in `tests/MediaCoreTests/TestMediaInfoFormatter.cpp` / `TestMediaLibraryIndexer.cpp` verifying:
    - Progress callback fires monotonically (`1..N`) with non-empty `currentFile`.
    - Cooperative cancellation stops probing mid-batch.
    - `priorFiles` cache skips unchanged files (`0` probe calls) and re-probes when `size` or `mtime` changes.
    - Zero probeable files never divides by zero or emits invalid progress.

### Step 3 — Wire Automatic Probing Progress & Inspector Refresh into `FileManagerController`
- **Files:** [FileManagerController.h](../libs/FileManagerQt/FileManagerController.h), [FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp)
- **Changes:**
  1. In `FileManagerController::scanAllSources()`:
     - Before submitting each source's background worker, build a `tfm::media::PriorMediaFileMap` from `perSourceMovies_[srcId]`, `perSourceShows_[srcId]`, and `perSourceMusic_[srcId]` so unchanged files reuse cached `TechInfo`.
     - Pass `tfm::media::IndexProbeOptions` with `cancel = &cancel`, `priorFiles = &priorMap`, and an `onProgress` callback that updates `taskTracker_.updateProgress(jobId, prog.completed, prog.total, "Probing: " + fileName)` (using the bare filename for clean display in `TaskProgressBarWidget` and `TaskPopupDialog`).
     - Throttle `TaskTracker` progress notifications gently (always report first item, last item, and at most every ~50 ms via `std::chrono::steady_clock`) so large libraries do not saturate the Qt event queue.
     - Check `if (cancel.isCanceled())` right after indexing and mark the task `TaskState::Cancelled`.
     - On the GUI thread after `rebuildMergedFiles()`, refresh the active Inspector selection (`selectMovie` / `selectTvShow` / `selectSong`) if `selectedRow_ >= 0` so newly probed details appear immediately without re-clicking.
  2. In `FileManagerController::updateMediaScanSettings()`:
     - Sync `mediaScanSettings_.probeMediaOnScan` into `moduleConfigs_.movies.probeMediaOnScan`, `moduleConfigs_.tvShows.probeMediaOnScan`, and `moduleConfigs_.music.probeMediaOnScan` and persist module configs so toggling probing in `ScanSettingsDialog` governs all library types.
- **Verify:**
  - Extend `tests/FileManagerQtTests/TestFileManagerQt.cpp` to verify:
    - `scanAllSources()` automatically probes Movies and Songs without manual `reprobeMovies`/`reprobeSongs`.
    - `tasksChanged` signal receives `"Probing: ..."` progress updates driving `TaskProgressBarWidget`.
    - Re-scanning unchanged files preserves `TechInfo` and completes cleanly.
    - Setting `probeMediaOnScan = false` suppresses automatic probing.

### Step 4 — Expose `Probe media info on scan` Checkbox in `ScanSettingsDialog`
- **Files:** [ScanSettingsDialog.h](../apps/gui-qt/ScanSettingsDialog.h), [ScanSettingsDialog.cpp](../apps/gui-qt/ScanSettingsDialog.cpp)
- **Changes:**
  1. Add `QCheckBox* probeOnScanCheck_{nullptr};` labeled `"Probe media info automatically during scan"` in the Media Grouping tab.
  2. Wire it in `loadMediaSettings()`, `currentMediaSettings()`, and `resetDefaults()` (default checked = `true`).
- **Verify:**
  - `TestFileManagerQt` asserts `ScanSettingsDialog` defaults `probeOnScanCheck_` to `true`, round-trips toggling to `false` -> `controller_.updateMediaScanSettings()`, and resets back to `true` on `resetDefaults()`.

### Step 5 — Full Regression & Compliance Verification Gate
- Build all targets (`tfm-gui`, `tfm-cli`, `tfm-tui`, all test suites) with zero warnings (`-Werror`).
- Run full CTest suite (`228+` tests including `TestFileManagerQt` with Qt 6.4.2).
- Run static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`).

---

## 4. Safety & Concurrency Invariants

- **Thread Safety:** `priorFiles` is copied by value into the worker lambda on the GUI thread before `scheduler_.submit()` — zero shared mutable state between worker and GUI threads.
- **Cooperative Cancellation:** `CancelToken::isCanceled()` is checked before every file probe, preventing UI hang on shutdown or user cancel.
- **UI Responsiveness:** Progress callbacks are time-throttled (`~50 ms`) and dispatched via `TaskTracker`'s existing `Qt::QueuedConnection` observer to `TaskProgressBarWidget` and `TaskPopupDialog`.
- **Zero Qt in Tier 1:** `IndexProgress`, `IndexProbeOptions`, and `MediaLibraryIndexer` remain strictly pure C++17 (`enforce_zero_qt`).
