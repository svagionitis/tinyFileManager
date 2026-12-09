# Future Features & Enhancements

> Parent roadmap: [implementation_plan.md](implementation_plan.md)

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

## 9. Planned tinyMediaManager-Inspired Enhancements — *Backlog*

- **Duplicate Finder & Library Cleanup:** Detect exact SHA-256 file duplicates and logical movie/episode duplicates (by external ID or title+year) with side-by-side size/resolution comparison and safe deletion.
- **Movie Sets (Collections) Management:** Group related movies from `<set>` NFO/TMDb metadata into `MovieSet` collections with dedicated view and shared collection artwork.
- **Bulk Editor & Batch Queue Actions:** Multi-select Movies, TV Shows, Episodes, or Songs to batch-edit genres, tags, watched state, ratings, or enqueue batch scrape/NFO/rename jobs.
- **Faceted & Missing-Metadata Filtering:** Filter tables by missing NFO, missing artwork/subtitles, watched/unwatched, year range, resolution (`4K`/`1080p`), codec, or duplicates.
- **Subtitle Downloader (`ISubtitleScraper`):** OpenSubtitles provider matching by file hash or title/season/episode and saving `<stem>.<lang>.srt` alongside videos.
- **Artwork & Trailer Chooser / Downloader:** Preview and select posters, fanart, clearlogos, and album covers from TMDb/Fanart.tv/TheAudioDB and save via configurable naming templates.
- **Missing Episodes Detection:** Diff local `Season`/`Episode` hierarchy against scraped TVDb/TMDb episode lists to highlight missing episodes.
- **Catalog Export Templates:** Export filtered Movies, TV Shows, Music, or Files catalogs to CSV, HTML, Markdown, or JSON via customizable templates.
- **Extended Stream Probing & Badges:** Expand `BuiltinMediaProbe` to extract embedded audio/subtitle language tracks, HDR/10-bit flags, and channel layouts (5.1/7.1) for UI badges and renamer tokens.
- **Trakt.tv & Kodi JSON-RPC Integration:** Sync watched states/ratings with Trakt.tv and trigger Kodi/Jellyfin library updates after scan or rename.
