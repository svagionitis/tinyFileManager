# Media Probe Information UI Presentation (Movies & Songs) — Implementation Plan

> Related docs: [full_container_disc_probing_plan.md](full_container_disc_probing_plan.md) | [visual_aspect_ratio_detection_plan.md](visual_aspect_ratio_detection_plan.md) | [stream_probing_badges_plan.md](stream_probing_badges_plan.md) | [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [protocols/catalog_schema.md](protocols/catalog_schema.md)

---

## 1. Scope & Current-State Audit

`libs/MediaCore` already extracts full technical metadata (`TechInfo`, `AudioStreamInfo`, `SubtitleStreamInfo`, `Stereo3DFormat`, `DiscFormat`) via `CompositeMediaProbe` (FFmpeg/GStreamer programmatic & CLI + `BuiltinMediaProbe` + `DiscProbeHelper`) and `AspectRatioDetector`. Because the project is in early development, **no backward compatibility** with old snapshot blobs or legacy `MusicRow` projections is required — prefer the cleanest end-to-end design.

| Layer | Movies (Current State) | Songs / Music (Current State) | Gap |
| :--- | :--- | :--- | :--- |
| **Tier 1 Indexer (`MediaLibraryIndexer`)** | Calls `probeFilesIfEnabled()` using `BuiltinMediaProbe` only | Never probes audio files (`Song::file.tech` empty; `durationSec` not backfilled) | Use `CompositeMediaProbe` (or injected `IMediaProbe*`) for Movies, TV Shows, **and** Songs; backfill `Song::durationSec` and `Movie::runtime` |
| **Tier 1 Persistence (`CatalogSnapshotCodec`)** | Persists only `durationMs`, `container`, `videoCodec`, `audioCodec`, `width`, `height`, `audioChannels`, `videoBitDepth`, `hdrFormat` | Same partial subset via `writeMediaFile(sg.file)` | Persist complete `TechInfo` + `audioStreams` + `subtitleStreams` directly in-place (no dual-version decoder) |
| **Tier 1 Formatting (`MediaCore`)** | `MediaBadgeFormatter` builds compact video/audio badges | No audio-only badge set and no shared technical-info formatter | Add zero-Qt `MediaInfoFormatter` + audio-only badges in `MediaBadgeFormatter` |
| **Tier 2 Qt6 Adapters (`FileManagerQt`)** | `MovieTableModel` stores `std::vector<Movie>` and exposes `Badges`; `selectMovie()` updates `mediaFilesModel_` | `MusicTableModel` uses lossy `MusicRow` (drops `Song::file`), lacks `Badges` and `songAt()`; no `selectSong()` | Replace `MusicRow` with `tfm::media::Song` directly (matching `MovieTableModel`); add `Badges` column, `selectSong()`, `selectedDetails()`, and async re-probe tasks |
| **Tier 3 Qt6 GUI (`apps/gui-qt`)** | `MainWindow` shows badges in `movieView_` & `mediaFilesView_`; Inspector **Details** tab (`detailsText_`) is never populated | `musicView_` has no `BadgeDelegate` and its selection is not connected to Inspector | Populate `detailsText_` on Movie and Song selection; wire `musicView_` selection & `BadgeDelegate`; add on-demand Re-probe & Visual Aspect Ratio actions |
| **Tier 3 TUI (`apps/tui`)** | `TuiRenderer` prints one `Badges:` line if `TuiItem::badges` is set | Same; no full probe details rendered | Populate `TuiItem::badges` + bounded multi-line probe details for Movies & Songs in `TuiApp` / `TuiRenderer` |

---

## 2. Architecture & Data Flow

### ASCII Architecture Diagram

```text
+-------------------------------------------------------------------------------+
|              END-TO-END MEDIA PROBE -> UI PRESENTATION PIPELINE               |
|                                                                               |
|  [Tier 1: libs/MediaCore — Pure C++17, Zero Qt]                               |
|    CompositeMediaProbe (IMediaProbe) + DiscProbeHelper + AspectRatioDetector  |
|          |                                                                    |
|          v                                                                    |
|    MediaLibraryIndexer (indexMovies / indexMusic / indexTvShows / indexAuto)  |
|          |  populates Movie::files[*].tech & Song::file.tech + durationSec    |
|          v                                                                    |
|    CatalogSnapshotCodec (single clean format with full TechInfo + streams)    |
|          |                                                                    |
|          v                                                                    |
|    MediaBadgeFormatter + MediaInfoFormatter (zero-Qt, locale-independent)     |
|          |                                                                    |
|  --------+------------------------------------------------------------------  |
|          |                                                                    |
|  [Tier 2: libs/FileManagerQt]                  [Tier 3: apps/tui (Zero Qt)]   |
|    MovieTableModel  (std::vector<Movie>)         TuiApp -> TuiRenderer        |
|    MusicTableModel  (std::vector<Song>)           (Inspector: Badges +        |
|    MediaFilesModel  (Per-file Badges)              multi-line TechInfo)       |
|    FileManagerController                                                      |
|      • selectMovie(row)  -> mediaFilesModel_ + selectedDetailsChanged         |
|      • selectSong(row)   -> mediaFilesModel_ + selectedDetailsChanged         |
|      • reprobeSelected() -> async scheduler_ -> update catalog + snapshot     |
|          |                                                                    |
|          v                                                                    |
|  [Tier 3: apps/gui-qt (MainWindow)]                                           |
|    • movieView_ & musicView_ (BadgeDelegate on Badges column)                 |
|    • Inspector -> "Media Files" tab (per-file badges)                         |
|    • Inspector -> "Details" tab (full Container/Video/Audio/Subtitle/Disc     |
|                   & Song audio technical breakdown)                           |
|    • Toolbar / Context Actions: "Re-probe Media Info", "Detect Aspect Ratio"  |
+-------------------------------------------------------------------------------+
```

### Mermaid Architecture Diagram

```mermaid
flowchart TD
    PROBE["CompositeMediaProbe + DiscProbeHelper + AspectRatioDetector"] --> IDX["MediaLibraryIndexer (Movies &amp; Music)"]
    IDX --> SNAP["CatalogSnapshotCodec (Full TechInfo + Streams)"]
    SNAP --> FMT["MediaBadgeFormatter &amp; MediaInfoFormatter (Tier 1, Zero Qt)"]

    FMT --> TUI["apps/tui (TuiApp + TuiRenderer Inspector)"]
    FMT --> QT["libs/FileManagerQt (MovieTableModel, MusicTableModel&lt;Song&gt;, MediaFilesModel, FileManagerController)"]

    QT --> GUI_TBL["apps/gui-qt (movieView_ &amp; musicView_ with BadgeDelegate)"]
    QT --> GUI_INS["apps/gui-qt (Inspector: Details + Media Files tabs)"]
```

---

## 3. Presented Technical Fields Matrix

### Movies (Inspector **Details** Tab + Table **Badges** Column)
- **Table `Badges` column:** Resolution (`4K`, `1080p`, ...), HDR / Bit Depth (`HDR10`, `DV`, `10-bit`), Video Codec (`HEVC`, `AV1`, `H.264`), Primary Audio (`Atmos`, `TrueHD`, `DTS-HD`, `5.1`, `7.1`), Audio & Subtitle language pills (`EN`, `EL`, ...), 3D / Disc indicators (`3D-MVC`, `BDMV`, `DVD`).
- **Inspector `Details` tab (per primary video file + summary):**
  - **Container:** Format (`mkv`, `mp4`, `m2ts`, ...), Duration (`HH:MM:SS`), File Size, Overall Bitrate (`kbps` / `Mbps`), Optical Disc format & main stream path (when `discFormat != None`).
  - **Video:** Codec, Resolution (`width x height`), Display Aspect Ratio (`aspectRatio`, e.g. `2.39:1`), Frame Rate (`frameRateFps`, e.g. `23.976 fps`), Bit Depth (`8/10/12-bit`), Dynamic Range (`SDR`/`HDR10`/`HDR10+`/`HLG`/`Dolby Vision`), Stereoscopic 3D (`stereo3D` when present).
  - **Audio Tracks (`audioStreams`):** Indexed list (`#1`, `#2`, ...) with Codec, Channels (`2.0`, `5.1`, `7.1`), Sample Rate (`48.0 kHz`), Bitrate (`kbps`), Language, Track Title, and flags (`Default`, `Forced`, `Atmos`).
  - **Subtitle Tracks (`subtitleStreams`):** Indexed list with Codec, Language, Track Title, and flags (`Default`, `Forced`, `SDH/HI`).

### Songs (Inspector **Details** Tab + Table **Badges** Column)
- **Table `Badges` column:** Audio Codec (`FLAC`, `MP3`, `AAC`, `Opus`, `PCM`), Sample Rate (`44.1 kHz`, `96 kHz`), Bitrate (`320 kbps`, `1411 kbps`), Channels (`2.0`, `5.1`).
- **Inspector `Details` tab:**
  - **Track Metadata:** Artist, Album, Track/Disc number, Year, Genres, Rating.
  - **Audio Technical Info (`Song::file.tech`):** Container, Audio Codec, Duration (`MM:SS`), Bitrate (`kbps`), Sample Rate (`Hz` / `kHz`), Channels (`Mono` / `Stereo` / `5.1`), File Size, Relative Path.
- **Inspector `Media Files` tab:** Displays `{Song::file}` with kind (`Audio`), relative path, human-readable size, modified timestamp, and audio badges.

---

## 4. Phased Implementation Plan

### Step 1 — Wire `CompositeMediaProbe` Across `MediaLibraryIndexer` (Movies & Songs)
- **Files:** [MediaLibraryIndexer.h](../libs/MediaCore/MediaLibraryIndexer.h), [MediaLibraryIndexer.cpp](../libs/MediaCore/MediaLibraryIndexer.cpp)
- **Changes:**
  1. Add `const IMediaProbe* probe = nullptr` to `indexMovies()`, `indexMusic()`, `indexTvShows()`, and `indexAuto()`, instantiating `CompositeMediaProbe` (default `Auto` cascade -> `BuiltinMediaProbe` fallback) when `probe == nullptr`.
  2. Update `probeFilesIfEnabled()`'s already-probed guard to check audio fields (`sampleRateHz > 0U || bitrateKbps > 0U || !audioCodec.empty() || durationMs > 0U || !audioStreams.empty()`).
  3. Call `probeFilesIfEnabled()` inside `indexMusic()` and `indexAuto()` for every `Song::file` (and `indexTvShows()` for `Episode::files`).
  4. Backfill `Song::durationSec` from `static_cast<std::uint32_t>(song.file.tech.durationMs / 1000U)` when `song.durationSec == 0U && song.file.tech.durationMs > 0U`, and backfill `Movie::runtime` from primary video `durationMs` when unset.
- **Verify:**
  - Unit tests in `tests/MediaCore/TestMediaLibraryIndexer.cpp` verifying `indexMusic()` populates `Song::file.tech` (codec, sample rate, bitrate, channels, durationMs) and backfills `Song::durationSec`, and `indexMovies()` uses the injected `MockMediaProbe`.

### Step 2 — Persist Full `TechInfo` in `CatalogSnapshotCodec` & Sync Schema Spec
- **Files:** [CatalogSnapshotCodec.h](../libs/MediaCore/CatalogSnapshotCodec.h), [CatalogSnapshotCodec.cpp](../libs/MediaCore/CatalogSnapshotCodec.cpp), [protocols/catalog_schema.md](protocols/catalog_schema.md)
- **Changes:**
  1. Update `writeMediaFile()` and `readMediaFile()` directly in-place (incrementing `kFormatVersion` so stale blobs fail cleanly without legacy decode branches) to serialize all `TechInfo` fields: `sampleRateHz` (`u32`), `bitrateKbps` (`u32`), `overallBitrateKbps` (`u32`), `frameRateFps` (`double` via IEEE-754 `uint64_t` bit-cast), `aspectRatio` (`double`), `stereo3D` (`u8`), `discFormat` (`u8`), `discMainStream` (`str`), `audioStreams` (bounded by `kMaxStreamsPerKind = 64`), and `subtitleStreams` (bounded by `kMaxStreamsPerKind = 64`).
  2. Validate enum ranges (`hdrFormat`, `stereo3D`, `discFormat`) and stream counts before allocating (SEI CERT INT31-C / untrusted-input bounds).
  3. Update [protocols/catalog_schema.md](protocols/catalog_schema.md) to match the updated snapshot binary layout in the same change.
- **Verify:**
  - Round-trip unit tests for Movies (multi-track audio/subtitles, HDR, 3D, BDMV) and Songs (FLAC/MP3 `TechInfo`).
  - MC/DC negative tests for out-of-range enum values, stream counts `> 64`, and truncated streams.

### Step 3 — Add Tier 1 `MediaInfoFormatter` & Audio Badges
- **Files:** `libs/MediaCore/MediaInfoFormatter.h` (new), `libs/MediaCore/MediaInfoFormatter.cpp` (new), [MediaBadgeFormatter.h](../libs/MediaCore/MediaBadgeFormatter.h), [MediaBadgeFormatter.cpp](../libs/MediaCore/MediaBadgeFormatter.cpp), [libs/MediaCore/CMakeLists.txt](../libs/MediaCore/CMakeLists.txt)
- **Changes:**
  1. Extend `MediaBadgeFormatter::buildBadges(const TechInfo&)` with audio-only badges when `info.width == 0U && info.height == 0U`:
     - Audio codec (`FLAC`, `MP3`, `AAC`, `Opus`, `PCM`, etc.)
     - Sample rate (`44.1 kHz`, `48 kHz`, `96 kHz`, `192 kHz`)
     - Bitrate (`320 kbps`) when `bitrateKbps > 0U`
     - Channels (`2.0`, `5.1`, etc.)
  2. Create pure C++17 (zero-Qt, zero-`std::regex`, locale-independent) `MediaInfoFormatter`:
     - `formatMovieDetails(const Movie& movie) -> std::string`
     - `formatSongDetails(const Song& song) -> std::string`
     - `formatTechInfo(const TechInfo& tech) -> std::vector<std::string>` (shared line-by-line by both Qt `detailsText_` and TUI `TuiRenderer`).
     - Format durations (`HH:MM:SS` / `MM:SS`), aspect ratios (`2.39:1`), FPS (`23.976 fps`), sample rates (`48.0 kHz`), bitrates (`kbps` / `Mbps`), and per-stream audio/subtitle listings.
- **Verify:**
  - Add `tests/MediaCore/TestMediaInfoFormatter.cpp` covering complete movies, disc/3D movies, multi-language audio/subtitle streams, FLAC/MP3 songs, and unprobed `TechInfo` fallback (`"(Not probed)"`).
  - Run `verify_iwyu_cstdint.py`, `verify_function_lengths.py`, and `verify_type_conversions.py`.

### Step 4 — Refactor `MusicTableModel` to `Song` & Extend `FileManagerController`
- **Files:** [MusicTableModel.h](../libs/FileManagerQt/MusicTableModel.h), [MusicTableModel.cpp](../libs/FileManagerQt/MusicTableModel.cpp), [FileManagerController.h](../libs/FileManagerQt/FileManagerController.h), [FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp)
- **Changes:**
  1. Remove `MusicRow` and store `std::vector<tfm::media::Song>` directly in `MusicTableModel` (matching `MovieTableModel` and `TvShowTableModel`), eliminating lossy `Song <-> MusicRow` conversion code.
  2. Expose `setSongs(std::vector<tfm::media::Song>)`, `songs()`, `songAt(int row)`, and columns: `Artist`, `Album`, `Track`, `Title`, `Duration (s)`, `Badges` (with `kBadgesRole` for `BadgeDelegate`).
  3. Store `std::vector<tfm::media::Song>` directly in `FileManagerController::perSourceMusic_`, simplifying `applyBulkMusicEdit()` and `saveSourceSnapshot()`.
  4. Add `Q_INVOKABLE void selectSong(int row)` to `FileManagerController`:
     - Populates `mediaFilesModel_` with `{song->file}` (when `relativePath` is non-empty).
     - Formats details via `MediaInfoFormatter::formatSongDetails(*song)`.
  5. Update `selectMovie(int row)` and `selectTvShow(int row)` to format details via `MediaInfoFormatter::formatMovieDetails()` and emit `selectedDetailsChanged(const QString& details)` (plus `QString selectedDetails() const`).
  6. Add async `enqueueReprobeMovies(const QList<int>& rows)`, `enqueueReprobeSongs(const QList<int>& rows)`, and `enqueueVisualAspectDetect(const QList<int>& movieRows)` running on `scheduler_` with `TaskTracker` progress, updating the in-memory model, saving the snapshot, and refreshing the Inspector if the probed item is selected.
- **Verify:**
  - Update and extend `tests/FileManagerQt/` tests for `MusicTableModel` (`setSongs`, `songAt`, `kColBadges`, `kBadgesRole`), `FileManagerController::selectMovie` / `selectSong` (`selectedDetailsChanged` + `mediaFilesModel`), and async re-probe updates.

### Step 5 — Wire Tier 3 Qt6 Desktop GUI (`apps/gui-qt/MainWindow`)
- **Files:** [MainWindow.h](../apps/gui-qt/MainWindow.h), [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp)
- **Changes:**
  1. Attach `BadgeDelegate` (`tfm::qt::MusicTableModel::kBadgesRole`) to `musicView_` column `kColBadges`.
  2. Connect `musicView_->selectionModel()->currentRowChanged` -> `controller_.selectSong(musicProxy_.mapToSource(curr).row())`.
  3. Connect `controller_.selectedDetailsChanged` -> `detailsText_->setPlainText(details)` with a readable monospace font on `detailsText_`.
  4. Add toolbar/Inspector actions **"Re-probe Media Info"** (Movies & Music pages) and **"Detect Visual Aspect Ratio"** (Movies page).
- **Verify:**
  - Build and test with `cmake --preset linux-gcc-qt-relwithdebinfo && cmake --build --preset linux-gcc-qt-relwithdebinfo && ctest --preset linux-gcc-qt-relwithdebinfo`.

### Step 6 — Wire Tier 3 Terminal UI (`apps/tui`)
- **Files:** [TuiTypes.h](../apps/tui/TuiTypes.h), [TuiApp.cpp](../apps/tui/TuiApp.cpp), [TuiRenderer.cpp](../apps/tui/TuiRenderer.cpp)
- **Changes:**
  1. Add `std::vector<std::string> techLines{};` to `TuiItem`.
  2. Populate `TuiItem::badges` via `MediaBadgeFormatter::formatBadgeSummary()` and `TuiItem::techLines` via `MediaInfoFormatter::formatTechInfo()` for Movies and Songs.
  3. Update `TuiRenderer::render()` to render `sel.techLines` below `Badges:` in the Inspector box, clipped to `rightW - 3U` and `bodyHeight - 2U`.
- **Verify:**
  - Extend `tests/Tui/` tests verifying movie and song probe details render cleanly and clip safely on narrow/short terminals.

---

## 5. Safety, Compliance & Verification Gate

- **Zero Qt in Tier 1:** `MediaInfoFormatter`, `MediaBadgeFormatter`, `MediaLibraryIndexer`, and `CatalogSnapshotCodec` remain strictly Qt-free (`enforce_zero_qt`).
- **MISRA C++:2023 & SEI CERT C++:** Explicit `static_cast` (`INT31-C`), `<cstdint>` / `<cstddef>` with `std::` qualification (IWYU), ASCII-only locale-independent formatting (`STR37-C`), zero `std::regex`, bounded stream decoding (`kMaxStreamsPerKind = 64`).
- **Full Verification Gate:**
  - `ctest --preset linux-gcc-relwithdebinfo` (zero-Qt) and `ctest --preset linux-gcc-qt-relwithdebinfo` (Qt6) pass 100% with zero warnings (`-Werror`).
  - `./scripts/ci_sanitize_runner.sh all` (ASan/UBSan/TSan) passes cleanly.
  - `verify_iwyu_cstdint.py`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py` report 0 errors.
