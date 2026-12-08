# tinyMediaManager-Style Media Grouping & Library Settings — Implementation Plan

> Parent roadmap: [implementation_plan.md](implementation_plan.md) | Enhancements: [future_features.md](future_features.md)

## 1. Objective & tinyMediaManager Model

Transform flat scanned directory entries into structured **Media Entities** (Movies, TV Shows/Seasons/Episodes, Music Artists/Albums/Songs) where each logical entity owns its primary media file(s) plus attached sidecars (subtitles, trailers, extras, artwork, NFOs, lyrics, cue sheets), governed by client-configurable tinyMediaManager-style rules:

1. **Movies:** Single-movie folders (`Movie (Year)/`), multi-movie flat folders, disc structures (`BDMV/`, `VIDEO_TS/`), multi-part stacking (`CD1`/`CD2`, `Part1`/`Part2`, `Disc1`/`Disc2`), and subfolder sidecars (`subs/`, `trailers/`, `extras/`, `extrafanart/`).
2. **TV Shows:** Hierarchy `Show/Season XX/Episode` (plus `Specials` / `Season 00` and flat show folders), show-level `tvshow.nfo` + artwork, season-level artwork, and per-episode videos + subtitles + thumbnails + `.nfo`.
3. **Music:** Hierarchy `Artist/Album (Year)/[Disc N/]Track` (or `Album/Track` / flat), attaching `artist.nfo`, `album.nfo`, `cover.jpg`/`folder.jpg`, `.lrc` lyrics, `.cue`/`.log`, and `artwork/`/`scans/`.
4. **tinyMediaManager Scan Rules & Client Settings:** `.tmmignore`/`.tfmignore` folder-skip markers, excluded folder names, extras/subs/artwork subfolder lists, sample skipping, minimum file-size thresholds, automatic NFO hydration on scan, and title clean-word stripping.

---

## 2. Architecture

### ASCII Diagram: Scan -> Classify -> Index -> Present

```text
+-------------------------------------------------------------------------------+
|                 MEDIA GROUPING & ENTITY INDEXING PIPELINE                     |
|                                                                               |
|  [1. FileScanner::scanMulti] (libs/FileCore)                                  |
|       • Skips folders containing .tfmignore / .tmmignore / .nomedia           |
|       • Skips excluded folder names (@eaDir, #recycle, $RECYCLE.BIN...)       |
|       • Zero-heap FileClassifier (video, audio, sub, trailer, extra, nfo,     |
|         artwork, lyrics, cue, stacking CD1/Part1, SxxEyy, Year, Track#)       |
|                                       |                                       |
|                                       v                                       |
|  [2. MediaLibraryIndexer] (libs/MediaCore — Strictly Zero Qt)                 |
|       Configured by MediaScanSettings (persisted to media_scan_settings.cfg)  |
|       +------------------+--------------------+--------------------+          |
|       | DataSource:      | DataSource:        | DataSource:        |          |
|       | Movies           | TvShows            | Music              |          |
|       v                  v                    v                    |          |
|     Movie              TvShow               Artist                 |          |
|     ├─ Video(s) [CD1..]├─ tvshow.nfo/art    └─ Album (cover/nfo)   |          |
|     ├─ Subtitles (.srt)└─ Season XX            └─ Song (audio/.lrc)|          |
|     ├─ Trailers           └─ Episode                               |          |
|     ├─ Extras                ├─ Video(s)                           |          |
|     └─ NFO / Artwork         └─ Subtitles / NFO / Thumb            |          |
|                                       |                                       |
|                                       v                                       |
|  [3. Tier 2 & 3: FileManagerQt + GUI / CLI / TUI]                             |
|       • Movies / TV Shows / Music tabs populated automatically on scan        |
|       • Right Inspector "Media Files" tab lists every attached asset          |
|       • ScanSettingsDialog "Media Grouping" tab edits MediaScanSettings       |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Entity Grouping Decision Flow

```mermaid
flowchart TD
    SCAN["ScannedEntry List per DataSource"] --> KIND{"DataSourceKind"}

    KIND -->|GenericFiles| FLAT["FileTableModel (Flat Files)"]
    KIND -->|Movies| M1["Collapse BDMV/VIDEO_TS & Merge Stacking (CD1/Part1)"]
    M1 --> M2{"Single Movie in Folder?"}
    M2 -->|Yes| M3["Attach folder & subfolder subs/trailers/extras/art/nfo"]
    M2 -->|No| M4["Attach sidecars by matching filename stem prefix"]
    M3 & M4 --> M5["Optional NfoCodec Hydration -> MovieTableModel"]

    KIND -->|TvShows| T1["Group by Show Root -> Season Folder / EpisodeTag"]
    T1 --> T2["Attach tvshow.nfo, season art, episode subs/nfo/thumbs"]
    T2 --> T3["TvShowTableModel"]

    KIND -->|Music| A1["Detect Artist/Album/(Disc)/Track Layout"]
    A1 --> A2["Attach artist.nfo, album.nfo, cover/folder art, .lrc, .cue"]
    A2 --> A3["MusicTableModel"]
```

---

## 3. Client-Configurable Settings (`MediaScanSettings`)

Persisted atomically to `media_scan_settings.cfg` inside the platform config directory:

| Setting | Type | Default | Purpose |
| :--- | :--- | :--- | :--- |
| `ignoreMarkerFiles` | `std::vector<std::string>` | `{".tfmignore", ".tmmignore", ".nomedia"}` | Presence in a directory skips that entire subtree |
| `excludeFolderNames` | `std::vector<std::string>` | `{"@eaDir", "#recycle", "$RECYCLE.BIN", "System Volume Information", ".AppleDouble", ".Trashes"}` | Case-insensitive folder names skipped during scan |
| `extrasFolderNames` | `std::vector<std::string>` | `{"extras", "extra", "featurettes", "behind the scenes", "deleted scenes", "interviews", "bonus"}` | Subfolders attached as `Extra` rather than standalone movies |
| `trailerFolderNames` | `std::vector<std::string>` | `{"trailers", "trailer"}` | Subfolders attached as `Trailer` sidecars |
| `subtitleFolderNames` | `std::vector<std::string>` | `{"subs", "subtitles", "sub"}` | Subfolders attached as `Subtitle` sidecars |
| `artworkFolderNames` | `std::vector<std::string>` | `{"extrafanart", "extrathumbs", "artwork", "scans", "covers"}` | Subfolders attached as `Artwork` sidecars |
| `enableStacking` | `bool` | `true` | Combines `CD1`/`CD2`, `Part1`/`Part2`, `Disc1`/`Disc2` into one entity |
| `detectDiscFolders` | `bool` | `true` | Collapses `BDMV` / `VIDEO_TS` into one movie/disc entity |
| `ignoreSamples` | `bool` | `true` | Skips `-sample`/`.sample`/`_sample` files and `sample/` folders |
| `minVideoSizeBytes` | `std::uint64_t` | `0U` | Optional minimum video size filter |
| `minAudioSizeBytes` | `std::uint64_t` | `0U` | Optional minimum audio size filter |
| `parseNfoOnScan` | `bool` | `true` | Auto-reads co-located `.nfo` files via `NfoCodec` on scan |
| `musicLayout` | `MusicLayoutMode` | `Auto` | `Auto`, `ArtistAlbumTrack`, `AlbumTrack`, `FlatTracks` |
| `attachMusicSidecars` | `bool` | `true` | Attaches `cover`/`folder` art, `.lrc` lyrics, `.cue`, `.log` |
| `cleanTitleTokens` | `std::vector<std::string>` | `{"2160p", "1080p", "720p", "4k", "bluray", "web-dl", "webrip", "x264", "x265", "hevc", "hdr", "remux"}` | Stripped when deriving title from folder/filename without NFO |

---

## 4. Deliverables & Verification

| Step | Production Files | Companion Tests |
| :--- | :--- | :--- |
| **1** | `libs/FileCore/FileValueObjects.h`, `FileClassifier.{h,cpp}`, `ScanSettings.{h,cpp}`, `FileScanner.cpp` | `tests/FileCoreTests/TestFileClassifierZeroHeap.cpp`, `TestFileScanner.cpp` |
| **2** | `libs/MediaCore/MediaScanSettings.{h,cpp}`, `libs/MediaCore/CMakeLists.txt` | `tests/MediaCoreTests/TestMediaScanSettings.cpp` |
| **3** | `libs/MediaCore/MediaLibraryIndexer.{h,cpp}`, `libs/MediaCore/CMakeLists.txt` | `tests/MediaCoreTests/TestMediaLibraryIndexer.cpp` |
| **4** | `libs/FileManagerQt/TvShowTableModel.{h,cpp}`, `MediaFilesModel.{h,cpp}`, `FileManagerController.{h,cpp}` | `tests/FileManagerQtTests/TestFileManagerQt.cpp` |
| **5** | `apps/gui-qt/ScanSettingsDialog.{h,cpp}`, `MainWindow.{h,cpp}` | `tests/FileManagerQtTests/TestFileManagerQt.cpp` |
| **6** | `apps/cli/CliTypes.h`, `CliParser.cpp`, `CliApp.cpp`, `apps/tui/main.cpp` | `tests/CliTuiTests/TestCliApp.cpp`, `TestTuiApp.cpp` |
| **7** | `docs/future_features.md` | Full CTest + static compliance scripts |
