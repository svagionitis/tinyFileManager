# `tfm-tui` Full Client Parity — Detailed Implementation Plan

> Parent audit: [client_feature_parity.md](client_feature_parity.md) | Roadmap: [future_features.md](future_features.md) | [implementation_plan.md](implementation_plan.md)

## 1. Goal & Scope

Close every **Stub**, **Partial**, and **Missing** item listed in Section 3.1 of [client_feature_parity.md](client_feature_parity.md) for **`tfm-tui`** ([apps/tui](../apps/tui)) so the zero-Qt terminal UI achieves functional parity with `tfm-gui` and `tfm-cli` by wiring directly to existing Tier 1 Core libraries (`FileCore`, `MediaCore`, `ScraperCore`, `SyncCore`).

Already-complete TUI capabilities (`DataSources`, `AddSource`, `ScanAllSources`, `Tasks` progress/cancel, `Storage` drill-down, `DetectAspect`, `GrabStill`, and 3-stage `ScrapePicker`) remain untouched and backward-compatible.

---

## 2. Architecture & Modularity

```
+---------------------------------------------------------------------------------+
|                   tfm-tui FULL PARITY ARCHITECTURE (ZERO QT)                    |
|                                                                                 |
|  [apps/tui Presentation & State Machine]                                        |
|   TuiTypes.h / TuiState.cpp   : Keybindings, multi-select, modal state machine  |
|   TuiRenderer.cpp             : Split panes, dynamic modal sizing, diff rows    |
|   TuiApp.{h,cpp}              : Event loop, LibraryWorkspace + FolderWatch sync |
|   TuiActions.{h,cpp} (new)    : Cohesive Tier 1 action handlers (Rename, Art,   |
|                                 Subs, Sync, Bulk, Export, Dedup, Probe, NFO,    |
|                                 Doctor) with injectable FS/Registry/HTTP seams  |
|                 │                                                               |
|                 ▼                                                               |
|  [Shared Tier 1 Core Libraries — Pure C++17, Zero Qt]                           |
|   FileCore    : RenamerEngine, FolderWatchService, OsFileWatcher, IFileSystem   |
|   MediaCore   : MediaFilter, BulkMetadataEditor, BatchMediaRunner, NfoCodec,    |
|                 CatalogExporter, CompositeMediaProbe, MediaDuplicateFinder      |
|   ScraperCore : ArtworkDownloader, SubtitleDownloader, OpenSubtitlesHash        |
|   SyncCore    : SyncEngine, SyncPlanner, SyncPlanOverrides, SyncFilter          |
+---------------------------------------------------------------------------------+
```

```mermaid
flowchart TD
    subgraph TUI["apps/tui (Zero Qt)"]
        ST["TuiState / TuiTypes"]
        RN["TuiRenderer"]
        APP["TuiApp (Event Loop + Auto-Watch)"]
        ACT["TuiActions (Tier 1 Dispatcher)"]
    end

    subgraph Core["Shared Tier 1 Libraries"]
        FC["FileCore<br/>(Renamer, FolderWatch)"]
        MC["MediaCore<br/>(Filter, Bulk, Export, NFO, Probe, MediaDup)"]
        SC["ScraperCore<br/>(Artwork, Subtitles, Hash)"]
        SY["SyncCore<br/>(SyncEngine, PlanOverrides, Filter)"]
    end

    ST --> APP
    RN --> APP
    APP --> ACT
    ACT --> FC
    ACT --> MC
    ACT --> SC
    ACT --> SY
```

---

## 3. Phased Implementation Plan (Section 3.1 Gaps Only)

### Phase A — Replace 4 Stubbed Modals with Live Tier 1 Wiring

1. **Live `RenamePreview` Modal (`'r'`):**
   - Replace hardcoded single-line stub with `RenamerEngine::buildPlan()` over the selected Movie/TV Show/Song (or source root) using the active module's default/editable template.
   - Keys: printable chars / `Backspace` edit template, `Tab` refreshes dry-run `"old -> new"` lines, `Enter` executes `RenamerEngine::applyPlan()` via injectable `IFileSystem`, `Esc` cancels.
2. **Live `ArtworkPicker` Modal (`'a'`):**
   - Wire `ArtworkDownloader::aggregateArtwork()` and `aggregateTrailers()` via injectable `ScraperRegistry*` + `IHttpClient*` for the selected Movie/TV Show/Song.
   - Display ranked `[POSTER]`/`[FANART]`/`[TRAILER]` candidates with dimensions/language/provider; `Up`/`Down` selects, `Enter` saves via `ArtworkDownloader::downloadAndSave()` or `saveTrailerStrm()`.
   - Graceful status message when `ScraperRegistry*` or `IHttpClient*` is null.
3. **Live `SubtitlePicker` Modal (`'u'`):**
   - Compute 64-bit hash via `OpenSubtitlesHash::compute()` on selected video file, then query `SubtitleDownloader::aggregateSearch()`.
   - Display `[HASH]`/`[NAME]`, language, HI flag, downloads, and provider; `Enter` downloads & writes atomic `<stem>.<lang>[.hi].srt` via `SubtitleDownloader::downloadAndSave()`.
   - Add `'G'` inside `SubtitlePicker` to invoke local Whisper ASR (`ExternalWhisperGenerator`) when configured.
4. **Live `Sync` Tab (`'5'`) & `ConflictResolver` / Sync Plan Modal (`'y'`):**
   - Store `localSyncDir`, `remoteSyncDir`, `SyncVariant`, `ConflictPolicy`, `SyncFilterSet`, and `SyncPlan` + `SyncPlanOverrides` in `TuiApp`.
   - `'y'` on `Sync` tab opens live sync setup/comparison modal: configure local/remote paths + `ConflictPolicy` (`KeepBoth`/`LocalWins`/`RemoteWins`), run `SyncEngine::planOnce()` over `LocalFolderSyncChannel`, inspect per-row actions (`Push`/`Pull`/`Skip`/`Conflict`), cycle row override with `Space`, and execute `SyncEngine::executePlan()` on `Enter`.

### Phase B — Faceted Filtering, Bulk Edit & Catalog Export

5. **Faceted Query Filtering (`'/'` `FilterInput`):**
   - Upgrade `TuiController::visibleIndices()` and `TuiApp` to parse `MediaFilter::parseQueryExpr(state.filterText)` when query contains facet tokens (`missing:nfo`, `missing:art`, `missing:subs`, `watched:yes/no`, `res:4k/1080p/720p/sd`, `hdr:dv/hdr10/sdr`, `codec:hevc`, `year:2020..2025`, `dup:yes`) while preserving existing plain-substring matching on all tabs.
   - Display active facet summary in status bar.
6. **Multi-Select, Bulk Metadata Editor & Batch Queue (`Space` + `'b'`):**
   - Track `std::vector<std::uint8_t> selectedRows` per list on `Movies`, `TvShows`, `Music` tabs; `Space` toggles `[x]` selection marker on the current row.
   - `'b'` opens `TuiModalKind::BulkEdit` modal: toggle watched (`NoChange`/`Watched`/`Unwatched`), add/remove genre or tag, set rating, and toggle batch NFO rewrite / batch rename.
   - `Enter` applies `BulkMetadataEditor::apply{Movies,Shows,Songs}()`, updates `LibraryWorkspace::replace*()`, and optionally runs `BatchMediaRunner` for NFO/rename.
7. **Catalog Export Modal (`'e'`):**
   - Opens `TuiModalKind::ExportCatalog` targeting the active tab (`Movies`/`TvShows`/`Music`/`Files`).
   - Keys: `Tab` cycles `ExportFormat` (`Csv`, `Html`, `Markdown`, `Json`), printable/`Backspace` edits destination path, `Enter` calls `CatalogExporter::exportToFile()` atomically via `IFileSystem`.

### Phase C — Duplicates, Probing, NFO & Extended Settings

8. **Perceptual Media Dedup (`'m'`) & Safe Duplicate Delete (`'d'`) on `Duplicates` Tab (`'7'`):**
   - `'m'` triggers `MediaDuplicateFinder` across enabled workspace sources and populates `Duplicates` tab via existing `loadMediaDuplicates()`.
   - Track duplicate candidate paths; `Space` marks non-keeper copies `[x]`; `'d'` opens a confirmation prompt (`y`/`Enter` deletes marked files via `IFileSystem::removeFile()`, `Esc`/`n` cancels).
9. **Manual Re-Probe (`'p'`) & NFO Preview / Dialect Convert (`'n'`):**
   - `'p'` on `Movies` or `Music` tab runs `CompositeMediaProbe` on the selected item's primary file, updates `TechInfo` in `LibraryWorkspace`, and refreshes Inspector lines/badges.
   - `'n'` on `Movies` or `TvShows` opens `TuiModalKind::NfoView` showing serialized NFO lines via `NfoCodec`, `Tab` cycles `NfoDialect` (`Kodi v17+`, `Kodi v16`, `Jellyfin/Emby`, `Plex`, `MediaPortal`), and `'w'` writes the converted NFO atomically via `IFileSystem`.
10. **Extended `ScanSettings` Modal (`'c'`):**
    - Add toggles for `MediaScanSettings::probeMediaOnScan`, `.tmmignore`/`.tfmignore` respect, and default `NfoDialect`, persisting changes through `LibraryWorkspace::setScanSettings()` / `setMediaScanSettings()` / `setMoviesConfig()`.

### Phase D — OS Folder Auto-Watch & Tool Diagnostics (`doctor`)

11. **OS Folder Auto-Watch Toggle (`'w'`):**
    - Own `OsFileWatcher` + `FolderWatchService` in `TuiApp` (declared in safe RAII destruction order: `osWatcher_` before `watchService_`).
    - Pressing `'w'` toggles live watching across all enabled `workspace_->sources()`; debounced batches set an atomic dirty flag checked in `TuiApp::syncWorkspace()` to trigger `workspace_->scanAllSources()` and update `statusText`.
12. **External Tool Diagnostics Modal (`'D'` — `doctor`):**
    - Opens `TuiModalKind::Doctor` listing availability of `ffmpeg`, `gst-launch-1.0`, `whisper-cli`, and `yt-dlp` (reusing the same `ProcessPipe`/executable probe checks as `tfm-cli doctor`).

---

## 4. Files to Create / Modify

- **New:**
  - `apps/tui/TuiActions.h` / `apps/tui/TuiActions.cpp` — Modular Tier 1 action executors for all parity features (keeps `TuiApp.cpp` concise and testable).
- **Modified:**
  - `apps/tui/CMakeLists.txt` — Add `TuiActions.h` / `TuiActions.cpp`.
  - `apps/tui/TuiTypes.h` — Add new `TuiModalKind` (`BulkEdit`, `ExportCatalog`, `NfoView`, `Doctor`, `ConfirmDelete`), `TuiPendingAction` entries, and bounded modal state fields.
  - `apps/tui/TuiState.cpp` — Wire new hotkeys (`'b'`, `'e'`, `'m'`, `'d'`, `'p'`, `'n'`, `'w'`, `'D'`, `Space` multi-select) and live modal handlers for `RenamePreview`, `ArtworkPicker`, `SubtitlePicker`, `ConflictResolver`/Sync, `BulkEdit`, `ExportCatalog`, `NfoView`, `ScanSettings`, and `ConfirmDelete`.
  - `apps/tui/TuiRenderer.cpp` — Render new modal titles, multi-select `[x]` markers, dynamic modal heights for lists/diffs, and auto-watch indicator in status bar.
  - `apps/tui/TuiApp.h` / `apps/tui/TuiApp.cpp` — Add injectable `setFileSystem(IFileSystem*)` and `setHttpClient(IHttpClient*)` seams, own `OsFileWatcher` + `FolderWatchService`, and dispatch pending actions to `TuiActions`.
  - `tests/CliTuiTests/TestTuiApp.cpp` (or new `tests/CliTuiTests/TestTuiParity.cpp`) — Comprehensive offline unit and edge-case tests.

---

## 5. Safety, Compliance & Regression Invariants

- **Strict Zero-Qt (`enforce_zero_qt(TuiCore)`):** Zero Qt headers anywhere in `apps/tui`.
- **MISRA C++:2023 / SEI CERT C++:**
  - Explicit `<cstdint>` / `<cstddef>` and `std::` qualification; strict IWYU.
  - Explicit `static_cast` (`INT31-C`); ASCII-only helpers (`STR37-C`); zero `std::regex`.
  - Function names `< 30` chars; `{}` on all `if` statements; no raw `new`/`delete`.
  - Safe RAII member ordering in `TuiApp` (`osWatcher_` before `watchService_`) so background watch threads join before OS handles close.
- **Backward Compatibility:**
  - All existing `TestTuiApp.*` tests (`NavigatesTabsFiltersOpensModalsAndExitsCleanly`, etc.) remain 100% passing without weakening or modifying existing assertions.
  - Offline/null-dependency degradation: invoking `ArtworkPicker`, `SubtitlePicker`, `Sync`, `Export`, or `AutoWatch` without configured workspace/registry/HTTP client emits a clear status message and never crashes.

---

## 6. Verification & Edge-Case Test Plan

1. **New `tests/CliTuiTests/TestTuiParity.cpp`:**
   - **RenamePreview (`'r'`):** Live dry-run diff + apply on `MockFileSystem` + invalid template error handling.
   - **ArtworkPicker (`'a'`) & SubtitlePicker (`'u'`):** Offline `MockHttpClient` + mock `IArtworkScraper`/`ISubtitleScraper` search & save, plus null-registry graceful degradation.
   - **Sync (`'5'` / `'y'`):** Live `LocalFolderSyncChannel` plan, per-row `Space` override (`Push` -> `Skip`), and `Enter` apply on `MockFileSystem`.
   - **Faceted Filter (`'/'`):** `missing:nfo`, `res:4k`, `watched:no`, combined with plain text queries.
   - **Bulk Edit (`Space` + `'b'`) & Export (`'e'`):** Multi-select Movies, apply watched + tag via `BulkMetadataEditor`, export CSV/JSON via `CatalogExporter` to `MockFileSystem` and verify output bytes.
   - **Perceptual Dedup (`'m'`) & Safe Delete (`'d'`):** Cancel delete (`Esc`) preserves file; confirm delete (`'y'`) removes only marked copy.
   - **Re-Probe (`'p'`), NFO View/Convert (`'n'`), Extended `ScanSettings` (`'c'`):** Verify `TechInfo` refresh, dialect cycling (`Kodi v17+` -> `Jellyfin/Emby`), and `probeMediaOnScan` toggle persistence.
   - **Auto-Watch (`'w'`) & Doctor (`'D'`):** Toggle auto-watch on/off cleanly without leak/hang; open `Doctor` modal and verify rendered tool status lines.
2. **Full Regression & Static Gate:**
   - Full `ctest --test-dir build -C RelWithDebInfo --output-on-failure` (100% pass, 0 warnings).
   - `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.
