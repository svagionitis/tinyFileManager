# tinyMediaManager vs. tinyFileManager — Detailed Feature Gap Analysis

> Related roadmap: [future_features.md](future_features.md) | [implementation_plan.md](implementation_plan.md) | [client_feature_parity.md](client_feature_parity.md)

Comparison between **tinyMediaManager v5** (`gitlab.com/tinyMediaManager/tinyMediaManager`, `org.tinymediamanager.*`) and the current **tinyFileManager** C++17 codebase (`libs/*`, `apps/*`).

---

## 1. Architecture & Parity Overview

```
+---------------------------------------------------------------------------------+
|                   FEATURE PARITY SNAPSHOT (tMM v5 vs. tfm)                      |
|                                                                                 |
|  [Strong / Parity+]                                                             |
|   - Core Scanning, Stacking, Disc Folders, .tmmignore  (MediaLibraryIndexer)    |
|   - Pluggable Scraper SPI & 15 Built-in Providers      (ScraperCore)            |
|   - Artwork & Trailer Chooser / Downloader             (ArtworkDownloader)      |
|   - Faceted & Missing-Metadata Filtering               (MediaFilter)            |
|   - Bulk Metadata Editor & Catalog Export Templates    (BulkMetadataEditor)     |
|   - Modular JSON Configs & SQLite WAL Catalog          (ModuleConfigs / SQLite) |
|   - Beyond tMM: SyncCore, Music, Perceptual Dedup, Treemap, Whisper ASR, TUI    |
|                                                                                 |
|  [Partial / Core-Only Gaps]                                                     |
|   - TV Shows (no missing episodes, episode groups, tree view, or MetaScraper)   |
|   - NFO Codec (Kodi-only; missing Plex/Jellyfin/MediaPortal & several fields)   |
|   - Renamer (15 flat tokens; no JMTE conditionals, presets, or config alignment)|
|   - Probing (MKV/MP4 only; no AVI/TS/BDMV, MediaInfo/ffprobe, or cropdetect)    |
|   - Qt6 GUI (no single-item editor, scrape match dialog, or Subtitle wiring)    |
|                                                                                 |
|  [Missing vs. tMM v5]                                                           |
|   - Movie Sets (Collections) management, scraping, artwork & view               |
|   - Trakt.tv bi-directional sync & Kodi/Jellyfin/Plex library RPC/refresh       |
|   - Built-in HTTP REST API server & custom Post-Processing scripts              |
|   - FFmpeg frame-grabber, aspect-ratio detection, yt-dlp trailer downloads      |
+---------------------------------------------------------------------------------+
```

```mermaid
flowchart LR
    subgraph Parity["At Parity or Beyond tMM"]
        P1["Scanner &amp; Media Grouping"]
        P2["Scraper SPI (15 Providers)"]
        P3["Artwork/Trailer Chooser"]
        P4["Faceted Filter &amp; Export"]
        P5["Sync / Music / Dedup / TUI"]
    end

    subgraph Partial["Partial Implementation"]
        G1["TV Shows &amp; Episodes"]
        G2["NFO Formats &amp; Fields"]
        G3["Renamer &amp; JMTE Tokens"]
        G4["Media Probing"]
        G5["Qt6 GUI Workflows"]
    end

    subgraph Missing["Missing vs. tMM v5"]
        M1["Movie Sets / Collections"]
        M2["Trakt Sync &amp; Kodi/Jellyfin RPC"]
        M3["HTTP REST API &amp; Post-Processing"]
        M4["Aspect Ratio &amp; Frame Grabber"]
    end
```

---

## 2. Detailed Module-by-Module Gap Analysis

### 2.1 Movie Sets (Collections) — *Implemented*

| tinyMediaManager (`core.movie.entities.MovieSet`, `ui.moviesets`) | tinyFileManager Current State | Gap |
| :--- | :--- | :--- |
| Dedicated Movie Sets module & tree view (`Set -> Movies`) | *Implemented* ([movie_sets_module_plan.md](movie_sets_module_plan.md)): Tier 1 `MovieSet` CRUD (`ICatalogStore`, `MemoryCatalogStore`, `SqliteCatalogStore` schema v5 `movie_sets` + `movies.set_id`) & `MovieSetGrouper::groupMovies()`, Tier 2 arena-backed `MovieSetTreeModel` + `FileManagerController::{rename,delete}MovieSet()`, Tier 3 toggleable `Sets View` `QTreeView` on `MainWindow` Movies page, and `tfm-cli sets list\|show` | None |
| TMDb Collection scraping (`collection/{id}` overview, artwork, movie list) | *Implemented* ([tmdb_collection_scraping_plan.md](tmdb_collection_scraping_plan.md)): `MovieSetResult` in [ScraperTypes.h](../libs/ScraperCore/ScraperTypes.h), default `IMetadataScraper::fetchMovieSet()` returning `NotSupported` in [IScraper.h](../libs/ScraperCore/IScraper.h), `TmdbScraper::fetchMovieSet()` (`GET /collection/{id}`, poster/fanart artwork, `parts[]` capped at `128`, sorted by `(year, title)`), `FileManagerController::fetchMovieSet()`, and `MainWindow` `Sets View` `"Scrape Collection..."` action | None |
| Shared Movie Set artwork folder (Kodi/Emby/Jellyfin `movieset-artwork` + optional TMDb ID folder naming) | *Implemented* ([movieset_artwork_folder_plan.md](movieset_artwork_folder_plan.md)): Tier 1 zero-Qt `MovieSetArtwork` (`KodiSubfolder`/`FlatPrefixed`, `None`/`TmdbCurly`/`TmdbBracket`, sanitization/traversal/digit-ID guards, `discoverLocal()`), `MoviesConfig` persistence (`toSetArtworkPolicy()`), and `ArtworkDownloader::downloadSetArtwork()` | None |
| Missing movies in set detection & lock/unlock inside set view | *Implemented* ([missing_set_movies_plan.md](missing_set_movies_plan.md)): Tier 1 `MissingSetMovieDetector::detect()` (TMDb ID + title/year fallback, `includeUnreleased`/`currentYear`, dedup & sort), Tier 2 `FileManagerController::{detectMissingSetMovies,setMovieLocked}()` + `[Locked]` badge in `MovieSetTreeModel`, and Tier 3 `Sets View` context menu actions (`Check Missing Movies...`, `Lock Metadata`/`Unlock Metadata`) | None |

---

### 2.2 TV Show & Episode Management — *Implemented*

| tinyMediaManager (`core.tvshow.*`, `ui.tvshows.*`) | tinyFileManager Current State | Gap |
| :--- | :--- | :--- |
| **Missing Episodes Detection** (diff local files against scraped TVDb/TMDb episode list, toggle specials/unaired) | *Implemented* ([missing_episodes_detection_plan.md](missing_episodes_detection_plan.md)): Tier 1 `MissingEpisodeDetector::detect()` (packed `(S,E)` keys, `!ep.files.empty()` local check, `includeSpecials`/`includeUnaired` toggles, deterministic `todayIso`, dedup & sorted output), Tier 2 `FileManagerController::detectMissingEpisodes()`, and Tier 3 `MainWindow` `Missing Episodes...` dialog with `Include Specials`/`Include Unaired` toggles | None |
| **Episode Groups / Ordering** (Aired, DVD, Absolute, Streaming/Digital orders + v5 Compare dialog) | *Implemented* ([episode_groups_ordering_plan.md](episode_groups_ordering_plan.md), [remote_episode_group_fetch_plan.md](remote_episode_group_fetch_plan.md)): Tier 1 `EpisodeOrdering` + `IMetadataScraper::fetchEpisodeGroups()` (`TmdbScraper` & `TvdbScraper`, bounded detail/page caps), Tier 2 `FileManagerController::{compare,apply,fetch}EpisodeOrder/Groups()`, and Tier 3 `MainWindow` `Episode Order...` Compare dialog with `Fetch Remote Groups` & local `Absolute` fallback | None |
| **Hierarchical Tree View** (`Show -> Season -> Episode`) | *Implemented* ([tv_show_tree_view_plan.md](tv_show_tree_view_plan.md)): Tier 2 arena-backed `TvShowTreeModel` (`Show -> Season -> Episode`, `Specials`/`Missing`/`Watched`, `nodeRefAt()`, zero raw `new`/`delete`, companion to `TvShowTableModel`) wired into `MainWindow` TV Shows tab via toggleable `QTreeView` with episode double-click `EntityEditDialog` editing | None |
| **Multi-Episode Files** (`S01E01E02` -> multiple `<episodedetails>` blocks in one NFO) | *Implemented* ([multi_episode_files_plan.md](multi_episode_files_plan.md)): zero-heap `FileClassifier::parseMultiEp()` (`S01E01E02`, `S01E01-E03`, `S01E01-02`, `1x01x02`, capped at `16`) and `NfoCodec::parseMultiEpNfo()`/`writeMultiEpNfo()` (single prolog, up to `64` `<episodedetails>` blocks) | None |
| **Universal MetaScraper for TV Shows** | *Implemented* ([meta_scraper_tv_shows_plan.md](meta_scraper_tv_shows_plan.md)): `MetaScraper::fetchTvShow()` merges core fields, `externalIds`, `seasons`/`episodes` by `(S, E)`, deduplicated `ratings`/`artwork`, and caches provider fetches per call with graceful partial degradation | None |
| **Batch NFO/Rename for TV Shows & Episodes** | *Implemented* ([batch_tv_nfo_rename_plan.md](batch_tv_nfo_rename_plan.md)): Tier 1 `BatchMediaRunner::writeShowNfos()` (`tvshow.nfo` lifted out of `Season`/`Specials` + `<epStem>.nfo`) and `BatchMediaRunner::renameEpisodes()` (default `${showTitle} - S${season02}E${episode02} - ${episodeTitle}`, sidecar coupling, dry-run, `journalPath`), Tier 2 `FileManagerController::enqueueBatchShow{NfoWrite,Rename}()`, and Tier 3 `MainWindow::openBulkEditDialog()` (`allowBatch = true` for `page == 2` + `tvShowTreeView_` selection deduplication) | None |

---

### 2.3 Metadata Schema & NFO Compatibility — *Partial*

| tinyMediaManager (`core.movie.connector.*`, `core.tvshow.connector.*`) | tinyFileManager Current State | Gap |
| :--- | :--- | :--- |
| **Multiple NFO Dialects** (Kodi v17+, Kodi v16 legacy, Jellyfin/Emby, Plex, MediaPortal) | *Implemented* ([multiple_nfo_dialects_plan.md](multiple_nfo_dialects_plan.md)): `NfoCodec` supports all 5 dialects via `NfoDialect`/`NfoWriteOpts`, universal dialect-agnostic parsing, `detectDialect()`, `BatchMediaRunner`, `tfm-cli nfo convert`/`batch --dialect`, and `ScanSettingsDialog` / `FileManagerController` persistence via `nfoFormat` | None |
| **Configurable NFO Filenames & Disc Placement** (`<stem>.nfo`, `movie.nfo`, `VIDEO_TS.nfo`, `index.nfo`) | *Implemented* ([nfo_filenames_and_disc_placement_plan.md](nfo_filenames_and_disc_placement_plan.md)): Tier 1 `NfoNamingPolicy` (zero-heap `detectDiscLayout()`, multi-filename writes, `VIDEO_TS/VIDEO_TS.nfo` & `BDMV/index.nfo` `disc-subfolder`/`movie-root`, multi-movie dir guard, `selectPrimaryNfo()`), `MoviesConfig` persistence, `BatchMediaRunner`/`MediaLibraryIndexer` disc NFO discovery, `FileManagerController` + `ScanSettingsDialog`/`NfoToolsDialog`, `tfm-cli batch --nfo-names --disc-nfo`, `tfm-tui`, and [nfo_schema.md](protocols/nfo_schema.md) Section 7 | None |
| **Rich Entity Fields** | *Implemented* ([rich_entity_fields_plan.md](rich_entity_fields_plan.md)): `MediaSource` & `MediaEdition` enums + `isValidIsoDate()`, all 16 rich fields on `Movie`/`TvShow`/`Episode`, `*.disc` offline stub & filename token detection, multi-dialect `NfoCodec` + [nfo_schema.md](protocols/nfo_schema.md), `CatalogSnapshotCodec` v3, `MetadataMerge` `<lockdata>` guard, `MediaFilter` DSL, and `MediaInfoFormatter` | None |
| **Artwork Categories** | *Implemented* ([artwork_categories_plan.md](artwork_categories_plan.md)): `ArtworkKind` extended from 6 to 15 categories (`ClearArt`, `KeyArt`, `CharacterArt`, `ExtraFanart`, `ExtraThumbs`, `SeasonPoster`, `SeasonFanart`, `SeasonBanner`, `SeasonThumb`), `ArtworkDownloader` templates/slugs/aliases (`landscape`, `hdclearart`, `character`, `season-*`), `FanartScraper` Movie/TV mappings, `MediaLibraryIndexer::classifyArtworkPath()`, data-driven `ArtworkChooserDialog` combo, and `CliParser` `--art-kind` help | None |

---

### 2.4 Scrapers & Third-Party Ecosystem Integrations — *Partial*

| tinyMediaManager (`scraper.*`, `thirdparty.*`) | tinyFileManager Current State | Gap |
| :--- | :--- | :--- |
| **Trakt.tv Bi-Directional Sync** (OAuth device flow, sync collection, watched status, personal ratings) | *Implemented* ([trakt_bidirectional_sync_plan.md](trakt_bidirectional_sync_plan.md) & [trakt_sync_protocol.md](protocols/trakt_sync_protocol.md)): Tier 1 `TraktAuth` (OAuth 2.0 Device Flow, auto-refresh, revoke, redacted `trakt_auth.json`) + `TraktSyncClient` (bi-directional collection, watched/playCount, 1–10 ratings, conflict policies, dry-run, chunked POSTs), Tier 2 `FileManagerController`, Tier 3 `TraktSyncDialog`, `tfm-cli trakt`, and `tfm-tui` `TuiActions::runTraktSync()` | None |
| **Kodi JSON-RPC Integration** (`kodi-json-rpc`: trigger video/audio scan, clean library, sync watched state) | *Implemented* ([kodi_json_rpc_plan.md](kodi_json_rpc_plan.md)): Tier 1 `KodiRpcClient` over `IHttpClient::post()` (`ping`, `scanVideo`/`scanAudio`, `cleanVideo`/`cleanAudio`, `getMovies`, `setMovieWatched`, `syncMovieWatched` `PushLocal`/`PullRemote`/`TwoWayMax` + `dryRun`, Basic Auth redaction, strict URL validation, bounded `JsonLite`), Tier 2 `FileManagerController`, and Tier 3 `tfm-cli kodi`, `tfm-tui` `TuiActions::runKodiRpc()`, and `tfm-gui` `Kodi...` dialog | None |
| **Jellyfin / Emby / Plex Server Refresh** | *Implemented* ([media_server_refresh_plan.md](media_server_refresh_plan.md)): Tier 1 `MediaServerRefresh` over `IHttpClient` (Jellyfin `POST /Library/Refresh`, Emby `POST /emby/Library/Refresh`, Plex `GET /library/sections/<id\|all>/refresh`, header-only token auth, redaction, strict URL/section validation), Tier 2 `FileManagerController::refreshMediaServer()`, and Tier 3 `tfm-cli server`, `tfm-tui` `TuiActions::runServerRefresh()`, and `tfm-gui` `Server...` dialog | None |
| **Subtitle Providers** (OpenSubtitles, Subdl, YIFY Subtitles, Podnapisi, Gestdown, BSPlayer, SubSource, Jimaku) | *Implemented* ([subtitle_providers_plan.md](subtitle_providers_plan.md)): 8 `ISubtitleScraper` providers (`opensubtitles`, `subdl`, `yifysubtitles`, `podnapisi`, `gestdown`, `bsplayer`, `subsource`, `jimaku`) + `SubtitleDownloader::aggregateSearch()` & safe stored-ZIP `extractSubtitlePayload()` (32 total built-in providers) | None |
| **Trailer Providers & Direct Download** (TMDb, HD-Trailers.net, `yt-dlp` download) | *Implemented* ([trailer_providers_ytdlp_plan.md](trailer_providers_ytdlp_plan.md)): `TmdbScraper` + `HdTrailersScraper` (`hdtrailers`) + `ArtworkDownloader::aggregateTrailers()` + `.strm` / direct HTTP / shell-free `downloadTrailerYtDlp()` (`ProcessPipe`), `AppConfig::ytDlpPath`, `tfm-cli doctor` / `trailer save --mode yt-dlp`, and `FileManagerController::downloadTrailerYtDlp()` | None |
| **Additional Metadata Scrapers** (OFDb, AniDB, MyAnimeList, MdbList, MPDB.tv + beyond tMM: TVMaze, AniList, Apple iTunes, Deezer) | *Implemented* ([additional_metadata_scrapers_plan.md](additional_metadata_scrapers_plan.md)): 24 built-in scrapers registered via `ScraperRegistry::registerBuiltins()` (including `ofdb`, `anidb`, `mal` with keyless Jikan v4 fallback, `mdblist`, `mpdb`, and keyless `tvmaze`, `anilist`, `itunes`, `deezer`) | None |
| **Local `.actors/` Headshot Caching** | *Implemented* ([actors_headshot_caching_plan.md](actors_headshot_caching_plan.md)): Tier 1 `ActorThumbCache` (zero-heap `isSafeSubdir()`, `sanitizeActorStem()`, magic-byte sniffed `jpg`/`png`/`webp`, skip-existing idempotency, disc-root placement, `rewriteThumbPath`), `MoviesConfig`/`TvShowsConfig::cacheActorThumbs`, `FileManagerController`, `ScanSettingsDialog` + `MainWindow` context menu, `tfm-cli artwork actors`, and `tfm-tui` `TuiActions::cacheSelectedActors()` | None |

---

### 2.5 Renamer Engine & Template System — *Partial*

| tinyMediaManager (`MovieRenamer`, `TvShowRenamer`, JMTE) | tinyFileManager Current State | Gap |
| :--- | :--- | :--- |
| **JMTE Conditional & Renderer Syntax** (`${if ...}`, case/ASCII/space-replacement/first-letter/strip-article renderers) | *Implemented* ([jmte_conditional_renderer_plan.md](jmte_conditional_renderer_plan.md)): bounded zero-regex `${if [!]token}...[${else}...]${end}` (`kMaxIfDepth = 8U`), chained renderers via `RenamerRenderer` (`lower`, `upper`, `title`, `ascii`, `dot`, `underscore`, `dash`, `replace(a,b)`, `first`, `stripArticle`, `sortable`, `trim`, `02`, `03`), and rich tokens (`originalTitle`, `sortTitle`, `movieSet`, `edition`, `mediaSource`, `imdb`, `tmdb`, `certification`, `rating`) | None |
| **Config-to-Engine Token Alignment** | *Implemented* ([renamer_token_alignment_plan.md](renamer_token_alignment_plan.md)): `RenameMetadata` extended with `showTitle`, `episodeTitle`, `artist`, `album`, `track`, `disc`; `RenamerEngine::renderTemplate()` supports `${showTitle}` (falls back to `${title}`), `${season02}`, `${episode02}`, `${episodeTitle}`, `${artist}`, `${album}`, `${track}`, `${track:02}`, `${track02}`, `${disc}`, `${disc:02}` | None |
| **Empty Directory Cleanup & Presets** | *Implemented* ([empty_dir_cleanup_and_presets_plan.md](empty_dir_cleanup_and_presets_plan.md)): `RenamerEngine::pruneEmptyDirs()` + `applyPlanWithOpts()` (`cleanupEmptyDirs`, `removedDirs`, boundary/rollback guards), `RenamerPresets` (`rename_presets.json` with 4 built-in defaults + bounded CRUD + corrupt-file rejection), `FileManagerController` & `RenamePreviewDialog` preset/cleanup UI, and `tfm-cli rename --preset --clean-empty-dirs` | None |
| **Interactive Renamer Preview Dialog** | *Implemented* ([gui_cli_parity_plan.md](gui_cli_parity_plan.md)): `RenamePreviewDialog` in `tfm-gui` + live `'r'` `RenamePreview` in `tfm-tui` + `tfm-cli rename` | None |

---

### 2.6 Media Probing, FFmpeg & Post-Processing — *Partial*

| tinyMediaManager (`thirdparty.MediaInfo`, `FFmpeg`, `PostProcess`) | tinyFileManager Current State | Gap |
| :--- | :--- | :--- |
| **Full Container & Disc Probing** (MediaInfo: AVI, TS/M2TS, WMV, FLV, ISO/BDMV/VIDEO_TS, FPS, overall bitrate, aspect ratio, 3D) | *Implemented* ([full_container_disc_probing_plan.md](full_container_disc_probing_plan.md), [audio_tag_probing_plan.md](audio_tag_probing_plan.md)): `CompositeMediaProbe` (programmatic `NativeFfmpegProbe`/`NativeGStreamerProbe` + CLI `ExternalFfmpegProbe`/`ExternalGStreamerProbe` + extended `BuiltinMediaProbe` for MP4/MKV/AVI/FLV/WMV/TS/M2TS/ISO) + `DiscProbeHelper` (`BDMV`/`VIDEO_TS`/SSIF MVC 3D) + `AudioTagReader` (ID3v1/v1.1, ID3v2.2/v2.3/v2.4, FLAC Vorbis, Ogg/Opus tags) | None |
| **Visual Aspect Ratio Detection** (FFmpeg `cropdetect` black-bar scan) | *Implemented* ([visual_aspect_ratio_detection_plan.md](visual_aspect_ratio_detection_plan.md)): `AspectRatioDetector` with 4 backends (programmatic `NativeFfmpeg`/`NativeGStreamer` + CLI `ExternalFfmpeg` `cropdetect` / `ExternalGStreamer` `GRAY8`), SAR adjustment, cinema snapping, and IMAX variable-aspect detection | None |
| **UI Presentation of Probed Media Info (Movies & Songs)** (full stream details, audio codec/bitrate/sample-rate, snapshot persistence) | *Implemented* ([media_probe_ui_presentation_plan.md](media_probe_ui_presentation_plan.md)): `MediaLibraryIndexer` probes Movies/TV/Songs via `CompositeMediaProbe`, `CatalogSnapshotCodec` persists full `TechInfo` + streams, `MediaInfoFormatter` + audio-only badges feed `MovieTableModel`/`MusicTableModel<Song>`/`MainWindow` Inspector (`Details` + `Media Files` + Re-probe/Detect Aspect) and `TuiRenderer` Inspector | None |
| **FFmpeg Still / Thumb Frame-Grabber** | *Implemented* ([still_frame_grabber_plan.md](still_frame_grabber_plan.md)): `StillFrameGrabber` with 4 backends (programmatic `NativeFfmpeg`/`NativeGStreamer` + CLI `ExternalFfmpeg`/`ExternalGStreamer`), JPEG/PNG magic validation, aspect-preserving scaling, batch extrafanart grab, and atomic writes | None |
| **Custom Post-Processing Scripts** (external command or inline shell/PowerShell with template args) | *Implemented* ([post_processing_scripts_plan.md](post_processing_scripts_plan.md)): Tier 1 `PostProcessRunner` (`DirectCommand` zero-shell argv + `InlinePosixShell` `/bin/sh -c --` + `InlinePowerShell` `pwsh -NoProfile -NonInteractive -Command`, injection-safe `${token}` args, `IProcessRunner` seam, `[1s..600s]` timeout, `1 MiB` cap) + `PostProcessStore` (`post_process.json`), `FileManagerController` + `AfterNfoWrite` hook, `PostProcessDialog` + `MainWindow` toolbar/context menu, `tfm-cli postprocess list|run`, and `tfm-tui` `TuiActions::runPostProcess()` | None |

---

### 2.7 Headless HTTP API & Automation — *Missing*

| tinyMediaManager (`core.http.*`, CLI) | tinyFileManager Current State | Gap |
| :--- | :--- | :--- |
| **Built-in Authenticated HTTP REST API** (`api-key` header, remote queue triggers for scan/scrape/rename/subs/export/post-process) | *Implemented* ([http_rest_api_plan.md](http_rest_api_plan.md)): Tier 1 zero-Qt `HttpApiRouter` (bounded RFC 9112 parser, fail-closed constant-time `api-key`/`X-Api-Key` auth, 6 `POST /api/v1/queue/*` routes), `AppConfig` persistence (`apiEnabled`/`apiHost`/`apiPort`/`apiKey`), cross-platform POSIX/Winsock2 `HttpApiServer`, and `tfm-cli serve` | Optional Tier 2 `FileManagerController` start/stop adapter |
| **OS Folder Watcher / Auto-Scan** | *Implemented* ([folder_watcher_autoscan_plan.md](folder_watcher_autoscan_plan.md)): cross-platform `IFileWatcher` / `OsFileWatcher` (Win32 `ReadDirectoryChangesW` / Linux `inotify`), zero-heap ignore filter + `WatchDebouncer`, RAII `FolderWatchService`, `AppConfig` persistence, `tfm-cli watch`, and Qt auto-watch wiring | None |

---

### 2.8 Qt6 Desktop UI Workflows (`apps/gui-qt`) — *Partial*

| tinyMediaManager Swing UI (`org.tinymediamanager.ui.*`) | tinyFileManager Qt6 GUI ([MainWindow.cpp](../apps/gui-qt/MainWindow.cpp)) | Gap |
| :--- | :--- | :--- |
| **Single-Entity Metadata Editor** (full tabbed editor for Movie/Show/Episode: details, cast, artwork, trailers, media files, tags, lock) | *Implemented* ([single_entity_metadata_editor_plan.md](single_entity_metadata_editor_plan.md)): 7-tab `EntityEditDialog` (Details, Cast, Artwork[15], Trailers, Media Files, Tags & IDs, Lock & Flags) for `Movie`/`TvShow`/`Episode`, `FileManagerController::updateMovie()`/`updateTvShow()`/`updateEpisode()` preserving immutable IDs/files + optional atomic NFO write, and `MainWindow` toolbar/context-menu/double-click wiring | None |
| **Interactive Scrape & Match Dialog** (search -> pick candidate with poster/year/plot -> choose fields to overwrite) | *Implemented* ([interactive_scrape_match_plan.md](interactive_scrape_match_plan.md)): Tier 1 `MetadataMerge` + `ScrapeMatchSession`, Tier 2 `ScrapeCandidateModel` + `FileManagerController` scrape APIs, Tier 3 Qt6 `ScrapeMatchDialog` (`MainWindow` toolbar) + 3-stage `tfm-tui` `ScrapePicker` modal | None |
| **Subtitle Search Dialog Wiring** | *Implemented* ([gui_cli_parity_plan.md](gui_cli_parity_plan.md)): `SubtitleSearchDialog` wired into `MainWindow` toolbar (`Subtitles...`) | None |
| **Rich Visual Inspector Panel** | *Implemented* ([rich_visual_inspector_panel_plan.md](rich_visual_inspector_panel_plan.md)): Tier 1 `MediaInspectorBuilder` (`InspectorViewData`, allow-listed `https://` IMDb/TMDb/TVDb links, bounded `.actors/` cast cards `<= 20`, local artwork paths), Tier 2 `FileManagerController::selectedInspector()`/`selectedInspectorChanged()`, and Tier 3 `VisualInspectorWidget` in `MainWindow` (`<= 8 MiB` poster/fanart preview + placeholder, `Play Media`/`Open Folder` launchers, cast strip, details) | None |
| **Right-Click Context Menus & Column Customization** | *Implemented* ([context_menus_and_columns_plan.md](context_menus_and_columns_plan.md)): Tier 1 `UiViewPrefs` (`ui_prefs.json`), Tier 2 `FileManagerController` layout/preset persistence, Tier 3 `MainWindow` row/header context menus + movable/hideable columns (with last-visible-column guard & reset) + `FacetFilterBar` saved filter presets | None |
| **Extended Facet Filters** | *Implemented* ([extended_facet_filters_plan.md](extended_facet_filters_plan.md)): Tier 1 `MediaFilter` (zero-heap `noexcept` `genre`, `!genre`, `tag`, `!tag`, `certification`, `studio`, `mediaSource` incl. `TvShow` episodes, `dataSourceId`, `hasTrailer` URL+sidecar, `hasMovieSet`/`movieSet`, `rating` & `runtime` ranges, `person`/`cast`/`director`/`artist`, `lang`/`language` incl. embedded streams, `country`, `matchesSong`/`isSongDuplicate`/`collectSongFacets`, `MediaFacetOptions` dynamic collector, quoted multi-word DSL) + `UiViewPrefs` auto-quoting presets, Tier 2 `FileManagerController` option/source helpers, Tier 3 two-row collapsible Qt6 `FacetFilterBar` (auto-expand on preset load + tab-aware `MainWindow` counts), `tfm-cli filter` flags (`--genre`/`--tag`/`--cert`/`--studio`/`--source`/`--datasource`/`--set`/`--missing trailer|set`), and `tfm-tui` `'/'` DSL | None |
| **OS Recycle Bin / Safe Delete** | *Implemented* ([os_recycle_bin_safe_delete_plan.md](os_recycle_bin_safe_delete_plan.md)): `DeleteMode::{MoveToTrash, Permanent}`, non-breaking `IFileSystem::moveToTrash()`, `OsTrash` (Win32 `SHFileOperationW` + FreeDesktop Trash 1.0 over `IFileSystem` with atomic `.trashinfo`, percent-encoding, collisions, rollback), in-memory `MockFileSystem::moveToTrash()`, `FileManagerController::removeSelectedDuplicates(DeleteMode)`, and `MainWindow` Move to Trash / Delete Permanently prompt | None |
| **UI Localization (i18n)** | *Implemented* ([ui_localization_i18n_plan.md](ui_localization_i18n_plan.md)): `I18nManager` (`isValidLocaleTag()` allow-list, `QTranslator` lifecycle, English fallback), initial `.ts` catalogs (`tfm_{de,el,fr,es}.ts`) with optional `Qt6::LinguistTools` CMake wiring, `main.cpp` startup apply from `AppConfig::language`, and `MainWindow::changeEvent()`/`retranslateUi()` | None |

---

## 3. Capabilities tinyFileManager Already Has *Beyond* tinyMediaManager

For architectural context, `tinyFileManager` already includes major subsystems that tinyMediaManager does not have:
- **Multi-Node File & Library Sync (`libs/SyncCore`):** Local, DirectTCP, HTTP, and MQTT v3.1.1 transports, 3-way planner, conflict resolution, pre-sync comparison grid, streaming resume, bandwidth throttling, directory lockfiles, and free-space checks.
- **Full Music Library Management:** `Artist`/`Album`/`Song` entities, NFOs, and 5 music scrapers (`MusicBrainz`, `Discogs`, `Last.fm`, `TheAudioDB`, `Wikidata`).
- **Exact & Perceptual Deduplication:** 4-stage byte-by-byte exact dedup + DCT pHash/dHash/FFT audio perceptual dedup (`FileCore` + `MediaCore`).
- **Disk-Usage Treemap Visualizer:** Cushion Squarified Treemap, Sunburst, and Icicle views (`StorageMapWidget` + CLI/TUI).
- **Local Speech-to-Text Subtitles:** `whisper.cpp` integration (`ExternalWhisperGenerator` + `NativeWhisperGenerator`) with live caption streaming.
- **TrueColor Terminal UI (`apps/tui`):** Zero-dependency interactive TUI alongside Qt6 GUI and CLI.

---

## 4. Recommended Implementation Priority

1. **Fix Immediate Token Mismatch & Wire Existing UI Pieces (Quick Wins):**
   - Align `RenamerEngine` tokens with `ModuleConfigs` defaults (`${showTitle}`, `${season02}`, `${episode02}`, `${episodeTitle}`, `${artist}`, `${album}`, `${track02}`, `${movieSet}`, `${edition}`, `${originalTitle}`) + add empty-folder cleanup.
   - Wire existing `SubtitleSearchDialog` into `MainWindow` toolbar/context menu.
   - Add `MetaScraper::fetchTvShow()`.
2. **Core Media Parity (High User Impact):**
   - **Movie Sets (Collections):** SQLite persistence, indexer grouping, TMDb collection scraper, collection artwork, and `MainWindow` Movie Sets page.
   - **TV Show Tree & Missing Episodes:** Hierarchical `Show -> Season -> Episode` view, missing-episode diffing, episode groups (Aired/DVD/Absolute), and multi-episode NFO support.
   - **GUI Metadata Editor & Scrape Match Dialog:** Interactive single-entity editor, scraper search/match picker, and rich visual inspector (poster/fanart + Play button).
3. **Ecosystem & NFO Depth:**
   - **Extended Entity Fields & NFO Dialects:** Certification, studio, country, edition, media source, writers, premiered, `<lockdata>`, plus Jellyfin/Plex/Emby NFO formats.
   - **Trakt.tv Sync & Kodi/Jellyfin RPC:** OAuth watched/collection sync and media-server library refresh triggers.
4. **Power-User Automation & Media Tools:**
   - **Extended Probing (`ffprobe` seam), Aspect-Ratio Detection (`cropdetect`), & Frame-Grabber.**
   - **Post-Processing Script Runner & Authenticated HTTP REST API.**
