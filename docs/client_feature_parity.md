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
|   tfm-gui (apps/gui-qt): 22 / 22 Full   | 0 Partial  | 0 Missing                |
|   tfm-tui (apps/tui)   : 21 / 22 Full   | 0 Stubbed  | 1 Missing (Traffic UI)   |
|   tfm-cli (apps/cli)   : 21 / 22 Full   | 0 Partial  | 1 N/A (Traffic UI)       |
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
        CLI["tfm-cli<br/>21 Full / 0 Partial / 1 N/A"]
        GUI["tfm-gui (via FileManagerQt)<br/>22 Full / 0 Partial / 0 Missing"]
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
| 4 | **OS Folder Watcher / Auto-Scan** (`FolderWatchService`, `WatchDebouncer`) | **Full** (`ScanSettingsDialog` Auto-Watch checkbox + debounce spinbox -> `FileManagerController`) | **Full** (`'w'` live `OsFileWatcher` + `FolderWatchService` toggle) | **Full** (`watch <dir...> --debounce-ms/--max-events/--timeout-ms/--json`) |
| 5 | **Background Task Queue & Cancellation** (`TaskTracker`, `TaskScheduler`) | **Full** (`TaskProgressBarWidget` + `TaskPopupDialog` per-job cancel) | **Full** (`Tasks` tab `'6'` + `'k'` cancel all) | **N/A / Full** (synchronous command execution + Ctrl-C / cooperative cancel) |
| 6 | **Media Probing & Badges** (`CompositeMediaProbe`, `MediaBadgeFormatter`) | **Full** (auto-probe on scan, `Re-probe Media`, `BadgeDelegate`, `Media Files` tab) | **Full** (probed badges/details + `'p'` manual `CompositeMediaProbe` re-probe) | **Full** (`probe <file> [--json]`, `scan --probe`) |
| 7 | **Visual Aspect Ratio Detection** (`AspectRatioDetector`) | **Full** (`Detect Aspect` toolbar action) | **Full** (`'A'` hotkey on Movies/TV Shows) | **Full** (`aspect <file>`) |
| 8 | **Still / Thumb Frame-Grabber** (`StillFrameGrabber`) | **Full** (`Grab Still` toolbar action) | **Full** (`'g'` hotkey on Movies/TV Shows) | **Full** (`still <file>`) |
| 9 | **Interactive Scrape & Match** (`ScrapeMatchSession`, `MetadataMerge`) | **Full** (`ScrapeMatchDialog` via `Scrape & Match...` toolbar action) | **Full** (`'s'` 3-stage `ScrapePicker` modal: Search -> Candidates -> Fields) | **Full** (`scrape --title ... --fields <csv> --fill-empty`) |
| 10 | **Artwork & Trailer Chooser / Downloader** (`ArtworkDownloader`, `yt-dlp`) | **Full** (`ArtworkChooserDialog`: artwork grid, trailer table, `.strm` / `yt-dlp`, templates) | **Full** (`'a'` live `ArtworkPicker` via `ArtworkDownloader` artwork + trailer save) | **Full** (`artwork search/save`, `trailer search/save --mode strm/direct/yt-dlp`) |
| 11 | **Subtitle Search, Download & Whisper Live ASR** (`SubtitleDownloader`, `ISubtitleGenerator`) | **Full** (`SubtitleSearchDialog` wired via `Subtitles...` toolbar action) | **Full** (`'u'` live `SubtitlePicker` via `SubtitleDownloader` + `'G'` Whisper ASR) | **Full** (`subs hash/search/download/generate`) |
| 12 | **NFO Read / Validate / Dialect Convert** (`NfoCodec`) | **Full** (`NfoToolsDialog` dialect preview & atomic write via `NFO Tools...` toolbar action) | **Full** (`'n'` `NfoView` modal with `Tab` dialect switch + `'w'` atomic write) | **Full** (`nfo validate/read/convert --dialect`) |
| 13 | **Renamer Preview & Apply** (`RenamerEngine`) | **Full** (`RenamePreviewDialog` live dry-run diff + apply via `Rename Preview...` toolbar action) | **Full** (`'r'` live `RenamePreview` dry-run diff + `Enter` `applyPlan()`) | **Full** (`rename <dir> --template ... [--apply]`) |
| 14 | **Faceted & Missing-Metadata Filtering** (`MediaFilter`) | **Full** (2-row `FacetFilterBar`: text, missing NFO/art/subs/trailer, watched, year, res, HDR, codec, dups + Genre/Tag/Cert/Studio/MediaSource/DataSource/MovieSet + presets) | **Full** (`'/'` substring + `MediaFilter::parseQueryExpr()` quoted facet DSL incl. Genre/Tag/Cert/Studio/Source/Set/Trailer) | **Full** (`filter --missing/--watched/--year-min/--res/--hdr/--codec/--genre/--tag/--cert/--studio/--source/--datasource/--set/--query`) |
| 15 | **Bulk Metadata Editor & Batch Queue** (`BulkMetadataEditor`, `BatchMediaRunner`) | **Full** (`BulkEditDialog` for Movies/TV Shows/Songs + batch NFO/rename) | **Full** (`Space` multi-select + `'b'` `BulkEdit` via `BulkMetadataEditor`) | **Full** (`batch` edit / NFO rewrite / rename) |
| 16 | **Catalog Export Templates** (`CatalogExporter`) | **Full** (`CatalogExportDialog`: CSV/HTML/Markdown/JSON/Custom + live preview) | **Full** (`'e'` `ExportCatalog` modal via `CatalogExporter` CSV/HTML/MD/JSON) | **Full** (`export --catalog/--format/--template/--out`) |
| 17 | **Exact Byte-by-Byte Deduplication** (`ExactDuplicateFinder`) | **Full** (`Duplicates` page + safe delete with `QMessageBox`) | **Full** (`Duplicates` tab `'7'` + `'x'` scan + `Space` mark + `'d'` confirm delete) | **Full** (`dup files`) |
| 18 | **Perceptual Media Deduplication** (`MediaDuplicateFinder`) | **Full** (`Duplicates` page mode/decoder selector + safe delete) | **Full** (`'m'` `MediaDuplicateFinder` scan + `Space` mark + `'d'` confirm delete) | **Full** (`dup media`) |
| 19 | **Disk-Usage Treemap / Storage Map** (`DiskUsageTree`, `TreemapLayout`) | **Full** (`StorageMapWidget`: Squarified/Sunburst/Icicle + zoom) | **Full** (`Storage` tab `'8'` proportional bars + `Enter`/`Backspace` drill-down) | **Full** (`usage --layout/--depth/--top/--json`) |
| 20 | **3-Way Folder Sync & Pre-Sync Comparison Grid** (`SyncEngine`, `SyncPlanner`, `SyncPlanOverrides`) | **Full** (`SyncComparisonWidget` + `SyncFilterDialog`: include/exclude, size/age, bandwidth, resume, lockfiles, free-space) | **Full** (`'5'` / `'y'` live `SyncEngine::planOnce()` + `Space` row skip + `executePlan()`) | **Full** (`sync once` with filters, bandwidth, resume, lockfiles, free-space) |
| 21 | **System / External Tool Diagnostics (`doctor`)** (`ffmpeg`, `gst-launch`, `whisper`, `yt-dlp`) | **Full** (`DiagnosticsDialog` via `Diagnostics...` toolbar action) | **Full** (`'D'` `Doctor` modal via `findExecutableInPath()`) | **Full** (`doctor [--json]`) |
| 22 | **Protocol / HTTP Traffic Inspector** | **Full** (`TrafficInspectorWidget` tab in Inspector) | **Missing** | **N/A** (CLI prints structured stdout/stderr) |

---

## 3. Actionable Missing-Work Checklist for Full 3-Client Parity

### 3.1 `tfm-tui` ([apps/tui](../apps/tui)) — *Implemented*

> Detailed implementation plan: [tui_client_parity_plan.md](tui_client_parity_plan.md)

All 12 parity items (live `RenamePreview`, `ArtworkPicker`, `SubtitlePicker`, `Sync`/`ConflictResolver` with per-row overrides, faceted `'/'` query filtering, `Space` + `'b'` `BulkEdit`, `'e'` `ExportCatalog`, `'m'` perceptual media dedup + `'d'` confirm delete, `'p'` re-probe, `'n'` NFO view/dialect convert, extended `'c'` `ScanSettings`, `'w'` OS folder auto-watch, and `'D'` `Doctor` diagnostics) are implemented in `apps/tui/TuiActions.{h,cpp}`, `TuiState.cpp`, `TuiRenderer.cpp`, and `TuiApp.{h,cpp}` with offline tests in `tests/CliTuiTests/TestTuiParity.cpp`.

### 3.2 `tfm-gui` ([apps/gui-qt](../apps/gui-qt)) — *Implemented*

> Detailed implementation plan: [gui_cli_parity_plan.md](gui_cli_parity_plan.md)

All 5 items (`SubtitleSearchDialog` toolbar wiring, `ScanSettingsDialog` Auto-Watch checkbox + debounce spinbox, `RenamePreviewDialog`, `NfoToolsDialog`, and `DiagnosticsDialog`) are implemented and verified in `tests/FileManagerQtTests/TestFileManagerQt.cpp`.

### 3.3 `tfm-cli` ([apps/cli](../apps/cli)) — *Implemented*

> Detailed implementation plan: [gui_cli_parity_plan.md](gui_cli_parity_plan.md)

`tfm-cli scrape` now supports `--fields <csv>` (validated via `ScrapeFieldMask::setByKey()`) and `--fill-empty` (`OverwriteMode::FillEmptyOnly`), verified in `tests/CliTuiTests/TestCliParser.cpp`.
