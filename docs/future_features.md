# Future Features & Enhancements

> Parent roadmap: [implementation_plan.md](implementation_plan.md) | Client parity audit: [client_feature_parity.md](client_feature_parity.md) | TUI parity plan: [tui_client_parity_plan.md](tui_client_parity_plan.md)

Planned incremental enhancements distilled from reusable UI, TUI, and developer-experience patterns (preserving strict zero-Qt Tier 1 isolation and minimal external dependencies).

---

## 1. Rich TUI Styling & Diff Rendering (`apps/tui`) — *Done*

Upgrade `tfm-tui` from plain ASCII `VirtualScreen` to a TrueColor, UTF-8 box-drawn, flicker-free terminal UI:
- **24-Bit TrueColor & ANSI-16 Palette (`apps/tui/Color.h`):** `Rgb`, `Color` (`Default`, `Ansi16`, `TrueColor`), and `CellStyle` (foreground, background, bold/dim/reverse) with zero external dependencies.
- **UTF-8 Box Drawing & Fractional Progress Bars (`apps/tui/UtfSymbols.h`):** Rounded box borders (`╭─╮│╰╯`), fractional progress bars (`▏▎▍▌▋▊▉█`) for SHA-256 hashing, scraping, and sync transfers, and status badges (`●`, `✔`, `✖`).
- **Diff-Based Canvas Flush (`apps/tui/VirtualScreen`):** Emit ANSI cursor moves only for cells changed since the previous frame, eliminating full-screen flicker over SSH and Windows Terminal.

---

## 2. Qt6 Dark Theme & Protocol Traffic Inspector (`apps/gui-qt`) — *Done*

- **Built-In Dark Theme (`apps/gui-qt/resources/ThemeDark.qss` + `resources.qrc`):** Modern dark QSS stylesheet covering `QMainWindow`, `QTabWidget`, `QTableView`, `QTreeView`, `QGroupBox`, scrollbars, and status bar, with optional Light/Dark toggle in Settings.
- **Sync & Scraper Traffic Inspector (`apps/gui-qt/TrafficInspectorWidget.{h,cpp}`):** Live, bounded ring-buffer log panel displaying redacted MQTT/DirectTCP/HTTP sync frames and scraper HTTP status/latency timings for diagnostics (strictly redacting API keys, Bearer tokens, and broker passwords).

---

## 3. Repository Code Formatting (`.clang-format`) — *Done*

- Add a root `.clang-format` (WebKit-derived, 4-space indent, 120-column limit, `AllowShortIfStatementsOnASingleLine: Never`, `SortIncludes: true`) matching `.agents/rules/communication.md` and `.agents/rules/iwyu-cstdint.md`, plus an optional CI formatting check.

---

## 4. Multi-Source Scanning & Clickable Task Progress Bar — *Done*

- Detailed plan: [multi_source_and_task_bar_plan.md](multi_source_and_task_bar_plan.md)
- Multi-folder `DataSourceRegistry`, thread-safe `FileCore::TaskTracker`, tinyMediaManager-style clickable bottom `TaskProgressBarWidget` with anchored `TaskPopupDialog` (remaining jobs + per-job cancel), and multi-directory `tfm-cli scan`.

---

## 5. FreeFileSync-Style Parallel Scanning & Client-Side Settings — *Done*

- Detailed plan: [parallel_scanner_plan.md](parallel_scanner_plan.md)
- Physical device-root grouping with per-device concurrency limits (SSD/HDD/Network), intra-tree parallel traversal, native OS enumeration (`FindFirstFileExW` / `readdir` + `fstatat`), comparison variants (`FileTimeAndSize`, `FileSize`, `FileContent`), and client-configurable `ScanSettings` across `tfm-gui`, `tfm-cli`, and `tfm-tui`.

---

## 6. Human-Readable File Sizes & Date-Time Formatting — *Done*

- Detailed plan: [human_readable_format_plan.md](human_readable_format_plan.md)
- Pure C++17 `FileCore::DisplayFormat` (`B`/`KB`/`MB`/`GB`/`TB`/`PB` + `YYYY-MM-DD HH:MM:SS`) shared across `tfm-gui` (preserving numeric `Qt::UserRole` proxy sorting), `tfm-cli` text output, and `tfm-tui`.

---

## 7. tinyMediaManager-Style Media Grouping & Library Settings — *Done*

- Detailed plan: [media_grouping_plan.md](media_grouping_plan.md)
- Structured Movies, TV Shows, and Music entity grouping with attached sidecars (subtitles, trailers, extras, artwork, NFOs, lyrics, cue sheets), stacking (`CD1`/`Part1`), disc folders (`BDMV`/`VIDEO_TS`), `.tmmignore`/`.tfmignore` markers, and client-side `MediaScanSettings`.

---

## 8. Wikidata Knowledge-Graph Scraper (`libs/ScraperCore`) — *Done*

- Detailed plan: [wikidata_scraper_plan.md](wikidata_scraper_plan.md)
- Zero-API-key multilingual `WikidataScraper` implementing `IMetadataScraper` and `IMusicScraper` via Wikidata `wbsearchentities`/`wbgetentities` JSON APIs, extracting structured release years, runtimes, Wikimedia Commons artwork, batched director/genre/performer labels, and cross-provider external IDs (`IMDb`, `TMDb`, `TVDb`, `MusicBrainz`, `Discogs`).

---

## 9. Exact File & Perceptual Media Deduplication (`libs/FileCore`, `libs/MediaCore`, `libs/FileManagerQt`, `apps/*`) — *Done*

- Detailed plan: [deduplication_plan.md](deduplication_plan.md) | Schema spec: [catalog_schema_v3.md](protocols/catalog_schema_v3.md)
- **Exact Byte-by-Byte File Deduplication (`libs/FileCore`):** Streaming `IFileSystem::readRange()` + hardlink-aware `FileStat` (`deviceId`/`fileId`), streaming 64 KiB `ContentHasher`, and 4-stage `ExactDuplicateFinder` (size -> partial hash -> full SHA-256 -> streaming `memcmp` byte verify).
- **Perceptual Media Deduplication (`libs/MediaCore`):** Pure C++17 zero-heap `PerceptualHash` (32x32 2D DCT pHash, 9x8 dHash, 2048-pt Hann FFT Haitsma-Kalker audio sub-fingerprints), `IMediaDecoder` seam (`BuiltinWavDecoder`, `ExternalFfmpegDecoder`, `ExternalGStreamerDecoder`, optional native `libav*` / `GStreamer` C-API), hybrid `MediaDuplicateFinder`, zero-heap `QualityRanker`, and SQLite schema v3 `file_fingerprints` cache.
- **Tier 2 & Tier 3 Integration:** `tfm-cli dup files|media`, `tfm-tui` `Duplicates` tab (`'7'`), `DuplicateTreeModel` + `FileManagerController` tracked scans and safe deletion, and `MainWindow` `Duplicates` page with `QMessageBox` confirmation.

---

## 10. Hierarchical Disk-Usage & Treemap Visualization (`libs/FileCore`, `libs/FileManagerQt`, `apps/*`) — *Done*

- Detailed plan: [treemap_visualization_plan.md](treemap_visualization_plan.md)
- **Tier 1 (`libs/FileCore`, zero Qt):** Arena-indexed `DiskUsageTree` (iterative bottom-up aggregation, depth cap 64) and `TreemapLayout` supporting Squarified, Slice-and-Dice, Strip, Icicle, and Sunburst layouts, van Wijk cushion shading, and `noexcept` zero-heap hit-testing.
- **Tier 2 & Tier 3 Integration:** `FileManagerController` disk-usage tree & zoom APIs, interactive Qt6 `StorageMapWidget` (`MainWindow` page `6`), `tfm-tui` `Storage` (`'8'`) proportional bar view, and `tfm-cli usage` (`--layout`, `--depth`, `--top`, `--json`).

---

## 11. Subtitle Downloader (`ISubtitleScraper` & OpenSubtitles REST v1) — *Done*

- Detailed plan: [subtitle_downloader_plan.md](subtitle_downloader_plan.md)
- **Tier 1 (`libs/ScraperCore`, zero Qt):** Backward-compatible `IHttpClient::post()`, zero-heap `OpenSubtitlesHash` (O(1) 64 KiB head/tail LE64 hash), `OpenSubtitlesScraper` (REST API v1 hash-first + name fallback, `POST /download` quota, rate limit, cache), and `SubtitleDownloader` (zero-regex filename S/E & year parser, deterministic ranking, collision policies, atomic `<stem>.<lang>[.hi].srt` writer).
- **Tier 2 & Tier 3 Integration:** `tfm-cli subs hash|search|download`, `tfm-tui` `SubtitlePicker` modal (`'u'`), `SubtitleTableModel` + `FileManagerController` hooks, and VLsub-inspired Qt6 `SubtitleSearchDialog`.

---

## 12. Local Speech-to-Text & Live Subtitles (`ISubtitleGenerator` + `whisper.cpp`) — *Done*

- Detailed plan: [live_subtitles_plan.md](live_subtitles_plan.md)
- **Tier 1 (`libs/MediaCore`, zero Qt):** Zero-regex `SrtCodec` (zero-heap `formatTimestamp`/`parseTimestamp`, `formatSrt`/`parseSrt`, `parseWhisperLines`, `encodeWavMono`), backward-compatible `IMediaDecoder::decodeAudioAtRate()`, `ISubtitleGenerator` live streaming seam, `ExternalWhisperGenerator` (`whisper-cli` via `ProcessPipe`), and optional in-process `NativeWhisperGenerator` (`-DTFM_ENABLE_WHISPER=ON`).
- **Tier 2 & Tier 3 Integration:** `tfm-cli subs generate`, `FileManagerController::startLiveSubGen()` + `liveCueReady`, and live caption preview pane in `SubtitleSearchDialog`.

---

## 13. Extended Stream Probing & Badges (`libs/MediaCore`, `libs/FileCore`, `libs/FileManagerQt`, `apps/*`) — *Done*

- Detailed plan: [stream_probing_badges_plan.md](stream_probing_badges_plan.md) | Follow-up UI plan: [media_probe_ui_presentation_plan.md](media_probe_ui_presentation_plan.md) | NFO spec: [nfo_schema.md](protocols/nfo_schema.md)
- **Tier 1 (`libs/MediaCore` & `libs/FileCore`, zero Qt):** Bounded `readRange()` multi-track `BuiltinMediaProbe` (MKV/WebM EBML + MP4/MOV ISO BMFF with non-faststart tail `moov` fallback, HDR10/HLG/DolbyVision, 10/12-bit depth, audio codecs/channels/Atmos/languages, subtitle languages/forced/HI, `kMaxBoxDepth=16`, `kMaxStreamsPerKind=64`), zero-heap `MediaBadgeFormatter`, additive `RenamerEngine` tokens (`${hdr}`, `${bitdepth}`, `${audiocodec}`, `${audiochannels}`, `${audiolangs}`, `${sublangs}`), opt-in `MediaScanSettings::probeMediaOnScan`, and Kodi `<fileinfo><streamdetails>` NFO round-trip.
- **Tier 2 & Tier 3 Integration:** `tfm-cli probe <file> [--json]` and `rename --probe`, `tfm-tui` Inspector badge strip, and `MovieTableModel`/`MediaFilesModel` `Badges` column with pill-style Qt6 `BadgeDelegate`.

---

## 14. Artwork & Trailer Chooser / Downloader (`libs/ScraperCore`, `libs/FileManagerQt`, `apps/*`) — *Done*

- Detailed plan: [artwork_trailer_chooser_plan.md](artwork_trailer_chooser_plan.md)
- **Tier 1 (`libs/ScraperCore`, zero Qt):** Rich `ArtworkCandidate` & `IArtworkScraper::fetchArtworkCandidates()` across `TmdbScraper` (images + `ITrailerScraper` `/videos`), `FanartScraper` (Movie/TV/Artist/Album with `likes`/`lang`/preview URLs), and `TheAudioDbScraper`; `ArtworkDownloader` with zero-heap `isSafeHttpUrl()`/`sniffImageExt()` (`JPEG`/`PNG`/`WebP`), configurable Kodi/Jellyfin naming templates (`${stem}`, `${kind}`, `${lang}`, `${index}`, `${ext}`), deterministic ranking, multi-provider deduplication, collision policies, atomic `writeAtomic()`, and Kodi `.strm`/direct trailer saving.
- **Tier 2 & Tier 3 Integration:** `tfm-cli artwork <search|save>` and `tfm-cli trailer <search|save>`, `tfm-tui` `ArtworkPicker` modal (`'a'`), `ArtworkChooserModel` (LRU `ArtworkCache`) + `TrailerTableModel`, and tabbed Qt6 `ArtworkChooserDialog` with live template preview.

---

## 15. Faceted & Missing-Metadata Filtering (`libs/MediaCore`, `libs/FileManagerQt`, `apps/*`) — *Done*

- Detailed plan: [faceted_filtering_plan.md](faceted_filtering_plan.md)
- **Tier 1 (`libs/MediaCore`, zero Qt):** Pure C++17 zero-heap `MediaFilter` (`TriFilter`, `ResolutionFilter`, `HdrFilter`, `MediaFilterCriteria`, `MediaFacetSummary`, `FacetCounts`) with `noexcept` `summarizeMovie()`/`summarizeShow()`/`matchesSummary()`, embedded + sidecar subtitle detection, normalized video/audio codec matching, duplicate-set membership, and zero-regex query DSL (`parseQueryExpr`).
- **Tier 2 & Tier 3 Integration:** `MediaFilterProxyModel` (`QSortFilterProxyModel`), `FacetFilterBar` in `MainWindow`, `tfm-cli filter` (`--missing`, `--watched`, `--year-min/--year-max`, `--res`, `--hdr`, `--codec`, `--duplicates`, `--query`, `--probe`, `--json`), and TUI badge/detail filtering.

---

## 16. Sync Include/Exclude, Size & Time-Span Filters (`libs/SyncCore`, `libs/FileManagerQt`, `apps/*`) — *Done*

- Detailed plan: [sync_filters_plan.md](sync_filters_plan.md)
- **Tier 1 (`libs/SyncCore`, zero Qt):** ReDoS-proof, zero-regex, zero-heap `SyncFilter` (`GlobCaseMode`, `TimeSpanUnit`, `PairFilterMode`, `SyncFilterSet`, `FolderPairFilter`) supporting `*`, `**`, `?`, root-anchored `/`, directory `dir/`, min/max file size bounds, and overflow-safe modification-age windows; symmetric 3-way `SyncPlanner::planFiltered()` (filtering `baseline`, `local`, and `remote` identically to prevent false deletes) and `SyncEngine::syncOnce()` `filteredOut` reporting.
- **Tier 2 & Tier 3 Integration:** `tfm-cli sync once` (`--include`, `--exclude`, `--min-size`, `--max-size`, `--max-age-days`, `--max-age-hours`), `FileManagerController::setSyncFilter()`, and modal Qt6 `SyncFilterDialog` with live path inclusion preview.

---

## 17. Streaming Large-File Copy, Resume & Bandwidth Throttling (`libs/FileCore`, `libs/SyncCore`, `apps/*`) — *Done*

- Detailed plan: [streaming_copy_resume_plan.md](streaming_copy_resume_plan.md) | Sync transports spec: [sync_transports_v1.md](protocols/sync_transports_v1.md)
- **Tier 1 (`libs/FileCore` & `libs/SyncCore`, zero Qt):** Cross-platform `IFileSystem::writeRange()` (Win32 + POSIX + `MockFileSystem`), zero-heap token-bucket `BandwidthLimiter` with injectable clock/sleep callbacks, bounded-chunk resumable `StreamingCopier` (`.tfm-part` + `.tfm-part.meta` checkpoint, cooperative cancellation, streaming SHA-256 verification, atomic `renameFile()` commit), chunked `ISyncChannel`/`LocalFolderSyncChannel`, and automatic `SyncEngine` streaming dispatch for files `> maxInlineFileBytes`.
- **Tier 2 & Tier 3 Integration:** `tfm-cli sync once` (`--bandwidth-mbps`, `--chunk-kb`, `--no-resume`, `streamedBytes`/`resumedFiles` JSON output) and `FileManagerController` + `SyncFilterDialog` bandwidth/resume controls.

---

## 18. Planned tinyMediaManager-Inspired Enhancements — *Backlog*

- **Movie Sets (Collections) Management:** Group related movies from `<set>` NFO/TMDb metadata into `MovieSet` collections with dedicated view and shared collection artwork.
- ~~**Persistent Data Sources & Scan Catalog:**~~ *Done* — Unified JSON configuration (`%APPDATA%/tfm/config.json` / `~/.config/tfm/config.json` via `AppConfig` + rolling `.bak.1..5` backups via `BackupRotator`) and transactional SQLite3 WAL database (`data/catalog.sqlite`, schema v4 `scanned_files` + `source_snapshots` with `ON DELETE CASCADE`, automatic amalgamation support, incremental rescan `mergeMovies()`, auto-load/save in `FileManagerController`, and paths displayed in `DataSourcesDialog`). Detailed plan: [catalog_persistence_plan.md](catalog_persistence_plan.md) | Schema spec: [catalog_schema.md](protocols/catalog_schema.md).
- ~~**Bulk Editor & Batch Queue Actions:**~~ *Done* — Zero-Qt `BulkMetadataEditor` (ASCII deduplicated Add/Remove/Replace genres/tags, watched + episode cascade, validated ratings, zero-heap `isNoOp()`), cooperative `BatchMediaRunner` (atomic `.nfo` rewrite + `RenamerEngine` batch rename with `CancelToken`), `FileManagerController` bulk-edit & tracked `TaskScheduler` queue methods, Qt6 `BulkEditDialog` + `MainWindow` multi-select wiring, and `tfm-cli batch`. Detailed plan: [bulk_editor_and_batch_plan.md](bulk_editor_and_batch_plan.md).
- **Missing Episodes Detection:** Diff local `Season`/`Episode` hierarchy against scraped TVDb/TMDb episode lists to highlight missing episodes.
- ~~**Catalog Export Templates:**~~ *Done* — Zero-Qt `CatalogExporter` with unified adapters (`Movies`/`TvShows`/`Music`/`Files`), RFC 4180 CSV + OWASP formula-injection guard, HTML XSS entity escaping, Markdown table escaping, RFC 8259 JSON escaping, bounded linear `${token}` custom templates (`<= 64 KiB`, zero regex), atomic `exportToFile()`, Qt6 `CatalogExportDialog` with live preview, and `tfm-cli export`. Detailed plan: [catalog_export_plan.md](catalog_export_plan.md).
- ~~**Interactive Scrape & Match Dialog:**~~ *Done* — Zero-Qt `MetadataMerge` (`ScrapeFieldMask`, `OverwriteMode`, immutable-link guard, diff builder) + `ScrapeMatchSession` (multi-provider fan-out, dedup, deterministic ranking), `ScrapeCandidateModel` (LRU `ArtworkCache`), `FileManagerController` scrape/poster/apply APIs, Qt6 `ScrapeMatchDialog` (`MainWindow` toolbar), and 3-stage `tfm-tui` `ScrapePicker` modal. Detailed plan: [interactive_scrape_match_plan.md](interactive_scrape_match_plan.md).
- ~~**Rich Entity Fields:**~~ *Done* — Extended `Movie`, `TvShow`, and `Episode` with Certification/MPAA, Studios/Networks, Countries, Spoken Languages, Premiered/Date Added, `MediaEdition`, `MediaSource`, Writers, Producers, Trailer URL, Top 250, `<lockdata>` scrape guard, 3D flag, Personal Note, and `*.disc` offline stubs across `FileClassifier`/`MediaLibraryIndexer`, `NfoCodec` (all 5 dialects + [nfo_schema.md](protocols/nfo_schema.md)), `CatalogSnapshotCodec` v3, `MetadataMerge`, `MediaFilter`, and `MediaInfoFormatter`. Detailed plan: [rich_entity_fields_plan.md](rich_entity_fields_plan.md).
- ~~**Right-Click Context Menus, Column Customization & Saved Filter Presets:**~~ *Done* — Zero-Qt `UiViewPrefs` (`TableColumnLayout` with zero-heap `noexcept` `isHidden()` and `normalize()`, `SavedFilterPreset`, `formatCriteriaQuery()` <-> `MediaFilter::parseQueryExpr()`, atomic `ui_prefs.json`), `FileManagerController` table-layout & preset persistence, Qt6 `MainWindow` row/header context menus with movable/hideable columns (last-visible-column guard + Reset Columns), and `FacetFilterBar` preset save/load/delete controls. Detailed plan: [context_menus_and_columns_plan.md](context_menus_and_columns_plan.md).
- ~~**Configurable NFO Filenames & Disc Placement:**~~ *Done* — Zero-Qt `NfoNamingPolicy` supporting multi-filename writes (`<stem>.nfo`, `movie.nfo`, `VIDEO_TS.nfo`, `index.nfo`, `<folder>.nfo`), optical-disc placement (`VIDEO_TS/` and `BDMV/` subfolder vs movie root), multi-movie flat-directory safety guard, `MediaLibraryIndexer` disc NFO discovery, `MoviesConfig` persistence, `ScanSettingsDialog`/`NfoToolsDialog`, `tfm-cli batch --nfo-names --disc-nfo`, `tfm-tui`, and [nfo_schema.md](protocols/nfo_schema.md) Section 7. Detailed plan: [nfo_filenames_and_disc_placement_plan.md](nfo_filenames_and_disc_placement_plan.md).
- ~~**Trakt.tv Bi-Directional Sync:**~~ *Done* — Zero-Qt `TraktAuth` (OAuth 2.0 Device Flow, auto-refresh, revoke, `trakt_auth.json`) + `TraktSyncClient` (bi-directional collection, watched/playCount, 1–10 ratings, `merge`/`remote`/`local` conflict policies, dry-run, chunked POSTs), `FileManagerController`, Qt6 `TraktSyncDialog`, `tfm-cli trakt auth|status|logout|sync`, `tfm-tui`, and [trakt_sync_protocol.md](protocols/trakt_sync_protocol.md). Detailed plan: [trakt_bidirectional_sync_plan.md](trakt_bidirectional_sync_plan.md).
- ~~**Local `.actors/` Headshot Caching:**~~ *Done* — Zero-Qt `ActorThumbCache` downloading magic-byte-verified cast headshots into `<movieOrShowDir>/.actors/<First_Last>.{jpg,png,webp}` with disc-folder root placement, skip-existing idempotency, `MoviesConfig`/`TvShowsConfig` toggle, `FileManagerController`, `ScanSettingsDialog`/`MainWindow` context menus, `tfm-cli artwork actors`, and `tfm-tui`. Detailed plan: [actors_headshot_caching_plan.md](actors_headshot_caching_plan.md).
- ~~**Custom Post-Processing Scripts:**~~ *Done* — Zero-Qt `PostProcessRunner` supporting direct `argv` commands and inline POSIX shell / PowerShell scripts with command-injection-safe `${token}` arguments, manual & lifecycle (`AfterScrape`/`AfterRename`/`AfterNfoWrite`) hooks, `post_process.json` persistence, `PostProcessDialog`, `tfm-cli postprocess list|run`, and `tfm-tui`. Detailed plan: [post_processing_scripts_plan.md](post_processing_scripts_plan.md).
- ~~**Extended Facet Filters:**~~ *Done* — Zero-heap `MediaFilter` extended with **Genre**, **Tag**, **Certification**, **Studio**, **Media Source** (Movies + TV episodes), **Data Source**, **Missing Trailer** (URL + sidecar), and **Movie Set**, dynamic `MediaFacetOptions` collector, quoted multi-word DSL + `UiViewPrefs` preset round-trip, two-row collapsible Qt6 `FacetFilterBar`, `tfm-cli filter` flags, and `tfm-tui` `'/'` DSL. Detailed plan: [extended_facet_filters_plan.md](extended_facet_filters_plan.md).
- ~~**Power-Cut File Protection:**~~ *Done* — Strict pure-virtual `IFileSystem::syncFile`/`syncDir` + `FileError::SyncFailed`, POSIX `fsync()` + parent-dir `fsync()` and Win32 `FlushFileBuffers()` in `LocalFileSystem`, `StreamingCopier` pre-promotion sync barrier, explicit SQLite `PRAGMA synchronous=FULL`, transactional `RenameJournal` (`Rollback`/`Resume`) integrated into `RenamerEngine::applyPlan()`, `TempFileCleaner` orphan sweeper, and `tfm-cli doctor --recover|--clean-temp`. Detailed plan: [power_cut_file_protection_plan.md](power_cut_file_protection_plan.md).
- **Kodi JSON-RPC Integration:** Trigger Kodi/Jellyfin library updates after scan or rename.

---

## 19. Planned FreeFileSync-Inspired Enhancements — *Backlog*

- ~~**RealTimeSync (OS Folder Watcher + Idle Debounce):**~~ *Done* — Cross-platform `IFileWatcher` / `OsFileWatcher` (Win32 overlapped `ReadDirectoryChangesW` + Linux `inotify`/`eventfd`), burst-coalescing `WatchDebouncer` with zero-heap transient-suffix ignore filter, RAII `FolderWatchService`, `AppConfig` persistence, `tfm-cli watch`, and Qt auto-scan wiring. Detailed plan: [folder_watcher_autoscan_plan.md](folder_watcher_autoscan_plan.md).
- **Saved Sync Profiles & Headless Batch Jobs:** Persist multi-pair sync jobs (roots, variant, filters, versioning, transport) from `tfm-gui` and run unattended via `tfm-cli sync run <profile>`.
- **Daylight Saving Time (DST) & Time-Shift Ignore:** Treat exact `+/-1 hour` (or custom integer-hour) timestamp offsets between NTFS/ext4 and FAT32/exFAT/SMB volumes as unchanged.
- **Versioning Retention & Naming Policies:** Extend `DeletionPolicy::Versioning` with `Replace` vs `TimeStamp` modes plus retention caps (max `N` versions per file, prune older than `D` days).
- ~~**Pre-Sync Comparison Grid & Per-Row Overrides (`tfm-gui`):**~~ *Done* — Read-only `SyncEngine::planOnce()`, zero-heap `SyncPlanOverrides`, locked + space-checked `SyncEngine::executePlan()`, 7-column `SyncPlanModel` with live byte totals, `FileManagerController::compareFolders()`/`applySyncPlan()`, and `SyncComparisonWidget` on `MainWindow` Sync page. Detailed plan: [sync_comparison_grid_plan.md](sync_comparison_grid_plan.md).
- ~~**Directory Lockfiles & Pre-Flight Free-Space Check:**~~ *Done* — Atomic OS-level `.tfm.lock` (`CreateFileW(CREATE_NEW)` / `O_CREAT|O_EXCL`) with stale-lock recovery and RAII cleanup (`DirectoryLock`), zero-heap saturated `FreeSpaceChecker`, `SyncEngine` pre-flight enforcement, CLI `--no-lock`/`--lock-stale-sec`/`--no-space-check`/`--space-margin-mb` flags, and Qt6 `SyncFilterDialog` toggles. Detailed plan: [sync_lock_and_freespace_plan.md](sync_lock_and_freespace_plan.md).
- **Path Macros & Volume-Label Resolution:** Support `%date%`, `%time%`, `%computer%`, `%user%`, and volume-label roots (e.g. `[MEDIA_USB]/Movies`) resilient to drive-letter changes.
- **OS Recycle Bin / Trash Deletion Policy:** Add `DeletionPolicy::RecycleBin` (Win32 Shell recycle bin / Linux FreeDesktop Trash) alongside `Permanent` and `Versioning`.
