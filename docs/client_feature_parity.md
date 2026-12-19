# Client Feature Parity Audit (`tfm-gui` vs. `tfm-tui` vs. `tfm-cli`)

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [future_features.md](future_features.md) | [implementation_plan.md](implementation_plan.md)

Code-verified comparison of all user-facing capabilities across the three Tier 3 applications sharing Tier 1 Core libraries (`FileCore`, `MediaCore`, `ScraperCore`, `SyncCore`):

- **`tfm-gui`** ([apps/gui-qt](../apps/gui-qt)) — Qt6 desktop application via Tier 2 [libs/FileManagerQt](../libs/FileManagerQt).
- **`tfm-tui`** ([apps/tui](../apps/tui)) — Zero-Qt interactive terminal UI (`VirtualScreen` + `TuiApp`).
- **`tfm-cli`** ([apps/cli](../apps/cli)) — Zero-Qt headless CLI (`CliParser` + `CliApp`).

---

## 1. Parity Architecture Overview

```
+---------------------------------------------------------------------------------+
|                      CLIENT PARITY SUMMARY (22 CAPABILITIES)                    |
|                                                                                 |
|   Shared Tier 1 Engines: FileCore | MediaCore | ScraperCore | SyncCore          |
|                                                                                 |
|   tfm-cli (apps/cli)   : 20 / 22 Full   | 1 Partial  | 1 Missing (Interactive)  |
|   tfm-tui (apps/tui)   : 21 / 22 Full   | 0 Stubbed  | 1 Missing (Traffic UI)   |
|   tfm-gui (apps/gui-qt): 17 / 22 Full   | 3 Partial  | 2 Missing                |
+---------------------------------------------------------------------------------+
```

```mermaid
flowchart LR
    subgraph Tier1["Shared Tier 1 Core (Zero Qt)"]
        FC["FileCore"]
        MC["MediaCore"]
        SC["ScraperCore"]
        SY["SyncCore"]
    end

    subgraph Clients["Tier 3 Applications"]
        CLI["tfm-cli<br/>20 Full / 1 Partial / 1 Missing"]
        GUI["tfm-gui (via FileManagerQt)<br/>17 Full / 3 Partial / 2 Missing"]
        TUI["tfm-tui<br/>21 Full / 0 Stubbed / 1 Missing"]
    end

    Tier1 --> CLI
    Tier1 --> GUI
    Tier1 --> TUI
```

---

## 2. Feature-by-Feature Parity Matrix

Legend: **Full** = wired end-to-end to Tier 1 | **Partial** = core wired, missing UI/sub-options | **Stub** = placeholder UI only (does not call Tier 1) | **Missing** = not exposed.

| # | Feature / Tier 1 Engine | `tfm-gui` ([MainWindow.cpp](../apps/gui-qt/MainWindow.cpp)) | `tfm-tui` ([TuiState.cpp](../apps/tui/TuiState.cpp)) | `tfm-cli` ([CliTypes.h](../apps/cli/CliTypes.h)) |
| :-: | :--- | :--- | :--- | :--- |
| 1 | **Data Sources CRUD & Persistence** (`LibraryWorkspace`, JSON configs, SQLite WAL) | **Full** (`DataSourcesDialog`, `FileManagerController`) | **Full** (`'o'` `DataSources` + `'a'` `AddSource` modal) | **Full** (`sources list/add/remove/toggle/scan`) |
| 2 | **Multi-Source Parallel Scan & Media Indexing** (`FileScanner`, `MediaLibraryIndexer`) | **Full** (`Scan All Sources`, `TaskProgressBarWidget`) | **Full** (`'R'` scan, live progress bar + `Tasks` tab) | **Full** (`scan` + `sources scan`) |
| 3 | **Scan & Media Grouping Settings** (`ScanSettings`, `MediaScanSettings`, `NfoDialect`) | **Full** (`ScanSettingsDialog`: per-device threads, grouping, NFO dialect) | **Full** (`'c'` `ScanSettings`: compare variant, threads, `probeMediaOnScan`, `NfoDialect`) | **Full** (`scan --threads/--compare`, `nfo --dialect`) |
| 4 | **OS Folder Watcher / Auto-Scan** (`FolderWatchService`, `WatchDebouncer`) | **Partial** (Controller API `setAutoWatchEnabled()` / `setAutoWatchDebounceMs()` exists; missing checkbox/spinbox in `ScanSettingsDialog`) | **Full** (`'w'` live `OsFileWatcher` + `FolderWatchService` toggle) | **Full** (`watch <dir...> --debounce-ms/--max-events/--timeout-ms/--json`) |
| 5 | **Background Task Queue & Cancellation** (`TaskTracker`, `TaskScheduler`) | **Full** (`TaskProgressBarWidget` + `TaskPopupDialog` per-job cancel) | **Full** (`Tasks` tab `'6'` + `'k'` cancel all) | **N/A / Full** (synchronous command execution + Ctrl-C / cooperative cancel) |
| 6 | **Media Probing & Badges** (`CompositeMediaProbe`, `MediaBadgeFormatter`) | **Full** (auto-probe on scan, `Re-probe Media`, `BadgeDelegate`, `Media Files` tab) | **Full** (probed badges/details + `'p'` manual `CompositeMediaProbe` re-probe) | **Full** (`probe <file> [--json]`, `scan --probe`) |
| 7 | **Visual Aspect Ratio Detection** (`AspectRatioDetector`) | **Full** (`Detect Aspect` toolbar action) | **Full** (`'A'` hotkey on Movies/TV Shows) | **Full** (`aspect <file>`) |
| 8 | **Still / Thumb Frame-Grabber** (`StillFrameGrabber`) | **Full** (`Grab Still` toolbar action) | **Full** (`'g'` hotkey on Movies/TV Shows) | **Full** (`still <file>`) |
| 9 | **Interactive Scrape & Match** (`ScrapeMatchSession`, `MetadataMerge`) | **Full** (`ScrapeMatchDialog` via `Scrape & Match...` toolbar action) | **Full** (`'s'` 3-stage `ScrapePicker` modal: Search -> Candidates -> Fields) | **Partial** (`scrape` runs non-interactive search/fetch; no `--fields` / `--fill-empty` selective merge flags) |
| 10 | **Artwork & Trailer Chooser / Downloader** (`ArtworkDownloader`, `yt-dlp`) | **Full** (`ArtworkChooserDialog`: artwork grid, trailer table, `.strm` / `yt-dlp`, templates) | **Full** (`'a'` live `ArtworkPicker` via `ArtworkDownloader` artwork + trailer save) | **Full** (`artwork search/save`, `trailer search/save --mode strm/direct/yt-dlp`) |
| 11 | **Subtitle Search, Download & Whisper Live ASR** (`SubtitleDownloader`, `ISubtitleGenerator`) | **Partial** (`SubtitleSearchDialog` implemented with hash/search/download/Whisper live captions, but **not wired** into `MainWindow` toolbar) | **Full** (`'u'` live `SubtitlePicker` via `SubtitleDownloader` + `'G'` Whisper ASR) | **Full** (`subs hash/search/download/generate`) |
| 12 | **NFO Read / Validate / Dialect Convert** (`NfoCodec`) | **Partial** (Raw NFO preview tab + batch NFO rewrite in `BulkEditDialog`; no standalone NFO validate/convert dialog) | **Full** (`'n'` `NfoView` modal with `Tab` dialect switch + `'w'` atomic write) | **Full** (`nfo validate/read/convert --dialect`) |
| 13 | **Renamer Preview & Apply** (`RenamerEngine`) | **Partial** (`controller.previewRename()` + batch rename checkbox in `BulkEditDialog`; no standalone side-by-side Rename Preview dialog) | **Full** (`'r'` live `RenamePreview` dry-run diff + `Enter` `applyPlan()`) | **Full** (`rename <dir> --template ... [--apply]`) |
| 14 | **Faceted & Missing-Metadata Filtering** (`MediaFilter`) | **Full** (`FacetFilterBar`: text, missing NFO/art/subs, watched, year, res, HDR, codec, dups) | **Full** (`'/'` substring + `MediaFilter::parseQueryExpr()` facet DSL) | **Full** (`filter --missing/--watched/--year-min/--res/--hdr/--codec/--query`) |
| 15 | **Bulk Metadata Editor & Batch Queue** (`BulkMetadataEditor`, `BatchMediaRunner`) | **Full** (`BulkEditDialog` for Movies/TV Shows/Songs + batch NFO/rename) | **Full** (`Space` multi-select + `'b'` `BulkEdit` via `BulkMetadataEditor`) | **Full** (`batch` edit / NFO rewrite / rename) |
| 16 | **Catalog Export Templates** (`CatalogExporter`) | **Full** (`CatalogExportDialog`: CSV/HTML/Markdown/JSON/Custom + live preview) | **Full** (`'e'` `ExportCatalog` modal via `CatalogExporter` CSV/HTML/MD/JSON) | **Full** (`export --catalog/--format/--template/--out`) |
| 17 | **Exact Byte-by-Byte Deduplication** (`ExactDuplicateFinder`) | **Full** (`Duplicates` page + safe delete with `QMessageBox`) | **Full** (`Duplicates` tab `'7'` + `'x'` scan + `Space` mark + `'d'` confirm delete) | **Full** (`dup files`) |
| 18 | **Perceptual Media Deduplication** (`MediaDuplicateFinder`) | **Full** (`Duplicates` page mode/decoder selector + safe delete) | **Full** (`'m'` `MediaDuplicateFinder` scan + `Space` mark + `'d'` confirm delete) | **Full** (`dup media`) |
| 19 | **Disk-Usage Treemap / Storage Map** (`DiskUsageTree`, `TreemapLayout`) | **Full** (`StorageMapWidget`: Squarified/Sunburst/Icicle + zoom) | **Full** (`Storage` tab `'8'` proportional bars + `Enter`/`Backspace` drill-down) | **Full** (`usage --layout/--depth/--top/--json`) |
| 20 | **3-Way Folder Sync & Pre-Sync Comparison Grid** (`SyncEngine`, `SyncPlanner`, `SyncPlanOverrides`) | **Full** (`SyncComparisonWidget` + `SyncFilterDialog`: include/exclude, size/age, bandwidth, resume, lockfiles, free-space) | **Full** (`'5'` / `'y'` live `SyncEngine::planOnce()` + `Space` row skip + `executePlan()`) | **Full** (`sync once` with filters, bandwidth, resume, lockfiles, free-space) |
| 21 | **System / External Tool Diagnostics (`doctor`)** (`ffmpeg`, `gst-launch`, `whisper`, `yt-dlp`) | **Missing** (no Diagnostics / Tool Check dialog) | **Full** (`'D'` `Doctor` modal via `findExecutableInPath()`) | **Full** (`doctor [--json]`) |
| 22 | **Protocol / HTTP Traffic Inspector** | **Full** (`TrafficInspectorWidget` tab in Inspector) | **Missing** | **N/A** (CLI prints structured stdout/stderr) |

---

## 3. Actionable Missing-Work Checklist for Full 3-Client Parity

### 3.1 `tfm-tui` ([apps/tui](../apps/tui)) — *Implemented*

> Detailed implementation plan: [tui_client_parity_plan.md](tui_client_parity_plan.md)

All 12 parity items (live `RenamePreview`, `ArtworkPicker`, `SubtitlePicker`, `Sync`/`ConflictResolver` with per-row overrides, faceted `'/'` query filtering, `Space` + `'b'` `BulkEdit`, `'e'` `ExportCatalog`, `'m'` perceptual media dedup + `'d'` confirm delete, `'p'` re-probe, `'n'` NFO view/dialect convert, extended `'c'` `ScanSettings`, `'w'` OS folder auto-watch, and `'D'` `Doctor` diagnostics) are implemented in `apps/tui/TuiActions.{h,cpp}`, `TuiState.cpp`, `TuiRenderer.cpp`, and `TuiApp.{h,cpp}` with offline tests in `tests/CliTuiTests/TestTuiParity.cpp`.

### 3.2 Missing in `tfm-gui` ([apps/gui-qt](../apps/gui-qt)) — Small Wiring Gaps

1. **Wire existing `SubtitleSearchDialog` into `MainWindow`:** Add **Subtitles...** toolbar action opening [SubtitleSearchDialog.h](../apps/gui-qt/SubtitleSearchDialog.h) for the selected Movie/Episode.
2. **Expose OS Folder Auto-Watch in `ScanSettingsDialog`:** Add `Enable Auto-Watch` checkbox and `Debounce (ms)` spinbox bound to existing `FileManagerController::setAutoWatchEnabled()` / `setAutoWatchDebounceMs()` and `AppConfig`.
3. **Standalone Rename Preview Dialog:** Add side-by-side old-vs-new path diff dialog calling existing `FileManagerController::previewRename()` + `RenamerEngine::applyPlan()`.
4. **NFO Validate / Convert & Tool Diagnostics (`doctor`):** Add a Diagnostics / Tools status dialog (`ffmpeg`, `gstreamer`, `whisper`, `yt-dlp` paths & availability) and NFO dialect conversion action.

### 3.3 Missing in `tfm-cli` ([apps/cli](../apps/cli)) — Near Complete

1. **Selective Field Merge Flags on `tfm-cli scrape`:** Expose `ScrapeMatchSession` + `MetadataMerge` via `--fields title,plot,genres,...` and `--fill-empty` so headless scripts have full parity with `ScrapeMatchDialog` and `tfm-tui`'s `ScrapePicker`.
2. **Per-Row Interactive Sync Overrides (optional):** `tfm-cli sync once` covers full automated sync; interactive per-row overrides are inherently a GUI/TUI workflow (can optionally accept a JSON override plan file for automation).
