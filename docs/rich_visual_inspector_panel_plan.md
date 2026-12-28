# Implementation Plan: Rich Visual Inspector Panel

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [actors_headshot_caching_plan.md](actors_headshot_caching_plan.md) | [artwork_categories_plan.md](artwork_categories_plan.md) | [media_probe_ui_presentation_plan.md](media_probe_ui_presentation_plan.md) | [ui_step4_inspector_plan.md](ui_step4_inspector_plan.md)

## 1. Problem Statement

Section **2.8 (Qt6 Desktop UI Workflows — Rich Visual Inspector Panel)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L157) identifies that the right-side inspector in [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp#L310-L368) currently displays only plain text via `QPlainTextEdit` (`detailsText_`) populated by [MediaInfoFormatter.h](../libs/MediaCore/MediaInfoFormatter.h).

Four visual/interactive features are missing compared to tinyMediaManager:
1. **Poster & fanart image preview** (scaled, aspect-preserving, safe fallback when missing or corrupt).
2. **Clickable external ID links** (IMDb, TMDb, TVDb) with strict ID validation and `https://` allow-list.
3. **Cast thumbnails strip** reusing locally cached `.actors/` headshots created by [ActorThumbCache.h](../libs/ScraperCore/ActorThumbCache.h).
4. **"Play Media" & "Open Folder" OS launchers** for the selected entity's primary media file.

---

## 2. Target Architecture

### ASCII Diagram: Layered Inspector Data Flow

```
+-------------------------------------------------------------------------------+
|  Tier 1 (Zero Qt) — libs/MediaCore                                            |
|    MediaEntities (Movie / TvShow / Song)                                      |
|         |                                                                     |
|         v                                                                     |
|    InspectorViewData  <-- MediaInspectorBuilder::fromMovie/Show/Song()        |
|      - heading, subheading, detailsText (via MediaInfoFormatter)              |
|      - posterPath, fanartPath (resolved local artwork paths)                  |
|      - externalLinks[] (validated https:// IMDb / TMDb / TVDb URLs)           |
|      - castCards[] (<= 20 entries: name, role, localThumbPath)                |
|      - primaryMediaPath, mediaFolderPath                                      |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  Tier 2 (Qt6 Adapter) — libs/FileManagerQt                                    |
|    FileManagerController                                                      |
|      - keeps existing selectedDetails() / selectedDetailsChanged() intact     |
|      - emits selectedInspectorChanged() with current InspectorViewData        |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  Tier 3 (Qt6 GUI) — apps/gui-qt                                               |
|    VisualInspectorWidget (mounted in MainWindow::inspectorTabs_ "Details")    |
|      [Fanart Banner / Poster Thumbnail]                                       |
|      [Title + Year]  [Play Media] [Open Folder]                               |
|      [External ID Links: IMDb | TMDb | TVDb]                                  |
|      [Cast Strip: horizontal scroll of avatar + name + role]                  |
|      [Technical Details: read-only QPlainTextEdit]                            |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Selection & Launch Flow

```mermaid
flowchart TD
    SEL["Movie / TvShow / Song Selection"] --> CTRL["FileManagerController"]
    CTRL --> BLD["MediaInspectorBuilder (Tier 1)"]
    BLD --> DATA["InspectorViewData"]
    DATA --> DET["selectedDetailsChanged() (Legacy)"]
    DATA --> VIS["VisualInspectorWidget (Tier 3)"]
    VIS --> ART["Scaled QPixmap (<= 8 MiB Guard)"]
    VIS --> LINKS["Validated https:// External Links"]
    VIS --> CAST["Local .actors/ Cast Strip (<= 20 Cards)"]
    VIS --> PLAY["Play Media / Open Folder (Local File Only)"]
```

---

## 3. Detailed Component Design

### 3.1 Tier 1 Model & Builder (`libs/MediaCore/MediaInspectorBuilder.{h,cpp}`)

Pure C++17, zero Qt, zero `std::regex`, deterministic and directly unit-testable:

- `ExternalLink`: `{ label, url }`
- `CastCard`: `{ name, role, thumbPath }`
- `InspectorViewData`:
  - `std::string heading{}` (title)
  - `std::string subheading{}` (year, certification, runtime / artist-album)
  - `std::string detailsText{}` (delegates to `MediaInfoFormatter`)
  - `std::string posterPath{}` / `std::string fanartPath{}` (first existing local path matching `ArtworkKind::Poster` / `ArtworkKind::Fanart` / `ArtworkKind::Cover`)
  - `std::vector<ExternalLink> externalLinks{}`
  - `std::vector<CastCard> castCards{}` (capped at `kMaxCastCards = 20U`)
  - `std::string primaryMediaPath{}` / `std::string mediaFolderPath{}`

#### External ID URL Validation (Security Invariant)
- Strictly allow-listed prefixes only:
  - IMDb: `https://www.imdb.com/title/<id>/` (requires `tt` + ASCII digits, length `<= 16`).
  - TMDb Movie: `https://www.themoviedb.org/movie/<id>` (ASCII digits only, length `<= 12`).
  - TMDb TV: `https://www.themoviedb.org/tv/<id>` (ASCII digits only, length `<= 12`).
  - TVDb Series: `https://thetvdb.com/series/<id>` (ASCII digits/slug `[A-Za-z0-9-]`, length `<= 64`).
- Any ID containing whitespace, `/`, `?`, `#`, `:`, or unexpected characters is silently dropped (never emitted as a clickable link).

#### Local Artwork & Cast Thumbnail Resolution
- Checks `entity.artwork` entries for local paths; falls back to empty string (widget draws a clean placeholder).
- Cast thumbnails resolve existing local `thumbUrl` or probe `<entityDir>/.actors/<sanitizedStem>.{jpg,jpeg,png,webp}` via the `IFileSystem` seam (non-blocking, bounded to `kMaxCastCards = 20U`).

### 3.2 Tier 2 Adapter (`libs/FileManagerQt/FileManagerController.{h,cpp}`)

- Store `tfm::media::InspectorViewData selectedInspector_{}`.
- Expose `[[nodiscard]] const tfm::media::InspectorViewData& selectedInspector() const noexcept`.
- Emit `void selectedInspectorChanged();` alongside `selectedDetailsChanged(details)` inside `selectMovie()`, `selectTvShow()`, `selectSong()`, and clear on empty/reset.
- **Zero breaking changes:** existing `selectedDetails()` / `selectedDetailsChanged()` consumers and tests remain intact.

### 3.3 Tier 3 Widget (`apps/gui-qt/VisualInspectorWidget.{h,cpp}`)

Co-located Qt6 widget mounted inside `MainWindow::inspectorTabs_` as the `Details` tab (registered in `apps/gui-qt/CMakeLists.txt`):

1. **Artwork Header:**
   - Poster (`110x165` scaled, `KeepAspectRatio`, `SmoothTransformation`) beside title/subheading; optional fanart backdrop banner above when present.
   - Image load guard: reject files larger than `kMaxImageBytes = 8U * 1024U * 1024U`; handle corrupt/unreadable images gracefully with a styled placeholder label.
2. **Action Row:**
   - `Play Media` button (enabled only when `primaryMediaPath` is non-empty and exists on disk as a regular file) -> `QDesktopServices::openUrl(QUrl::fromLocalFile(path))`.
   - `Open Folder` button (enabled only when `mediaFolderPath` exists) -> `QDesktopServices::openUrl(QUrl::fromLocalFile(dir))`.
3. **External ID Links Row:**
   - Compact `QLabel` with `setOpenExternalLinks(true)` rendering validated `<a>` anchors (`IMDb`, `TMDb`, `TVDb`); hidden when empty.
4. **Cast Thumbnail Strip:**
   - Horizontal `QScrollArea` holding up to `20` compact portrait cards (`56x84` headshot or monogram placeholder + elided actor name + role tooltip).
   - Hidden when `castCards` is empty (e.g., audio tracks without cast).
5. **Technical Details Area:**
   - Read-only `QPlainTextEdit` showing `detailsText` from `MediaInfoFormatter` (accessible via `detailsEdit()` for clean parity with the previous `detailsText_`).

---

## 4. Safety & Compliance Invariants

- **Layering:** `MediaInspectorBuilder` lives in Tier 1 `libs/MediaCore` (zero Qt). No Qt headers leak below Tier 2.
- **URL Safety:** Only allow-listed `https://` URLs with strict ASCII ID character validation (`AsciiUtils`, CERT STR37-C). Never pass untrusted raw `url` strings to `QDesktopServices::openUrl()`.
- **Local File Safety:** Never launch `file://` URLs for non-existent paths or NUL-containing strings; bound image reads to `8 MiB`.
- **Bounds:** `kMaxCastCards = 20U`, `kMaxImageBytes = 8 MiB`, zero `std::regex`.
- **Headless/Offscreen Safety:** Widget renders cleanly in Qt `offscreen` mode without crashing on missing display/desktop services.

---

## 5. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `libs/MediaCore/MediaInspectorBuilder.{h,cpp}` and register in `libs/MediaCore/CMakeLists.txt` | `TestMediaCore` compiles with 0 warnings |
| **2** | Add unit & security tests in `tests/MediaCoreTests/TestMediaInspectorBuilder.cpp` | External ID injection rejection, cast cap, artwork/fallback paths, `Movie`/`TvShow`/`Song` snapshots pass |
| **3** | Wire `selectedInspector_` / `selectedInspectorChanged()` in `libs/FileManagerQt/FileManagerController.{h,cpp}` | `FileManagerQt` builds cleanly; existing `selectedDetailsChanged` tests unchanged |
| **4** | Add `apps/gui-qt/VisualInspectorWidget.{h,cpp}`, register in `apps/gui-qt/CMakeLists.txt`, and mount in [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) | `tfm-gui` & `TestFileManagerQt` build with 0 warnings |
| **5** | Add Qt widget test in `tests/FileManagerQtTests/TestFileManagerQt.cpp` verifying artwork preview, placeholder fallback, links, cast strip, and launcher enable/disable states | Full CTest + static compliance checks pass |
| **6** | Mark row *Implemented* in [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L157) | `verify_relative_paths.py --strict` passes |

---

## 6. Edge-Case & Characterization Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestMediaInspectorBuilder` (Tier 1) | 1. `Movie` with poster/fanart, valid IMDb/TMDb IDs, cast with `.actors/` headshots.<br>2. Malicious/malformed external IDs (`javascript:alert(1)`, `tt123/evil`, `123?x=1`, `""`, whitespace) are rejected.<br>3. `TvShow` emits `/tv/<tmdb>` and `thetvdb.com/series/<tvdb>`.<br>4. `Song` sets empty cast strip, cover art as poster, and audio `primaryMediaPath`.<br>5. Cast list > `20` truncates cleanly to `kMaxCastCards`.<br>6. Empty/missing media file produces empty `primaryMediaPath` and valid placeholder details text. |
| `TestFileManagerQt` (Tier 2/3) | 1. `VisualInspectorWidget` displays placeholder when poster missing or corrupt.<br>2. Loads valid PNG poster/fanart and renders cast cards.<br>3. External links label contains expected `https://` URLs and omits invalid IDs.<br>4. `Play Media` / `Open Folder` buttons disabled on empty/missing path and enabled on real temp file.<br>5. Existing `selectedDetailsChanged` signal continues emitting unchanged text. |
