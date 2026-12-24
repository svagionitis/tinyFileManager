# Implementation Plan: Single-Entity Metadata Editor

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [client_feature_parity.md](client_feature_parity.md) | [rich_entity_fields_plan.md](rich_entity_fields_plan.md) | [artwork_categories_plan.md](artwork_categories_plan.md)

## 1. Problem Statement

Section **2.8 (Qt6 Desktop UI Workflows — Single-Entity Metadata Editor)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) notes that `apps/gui-qt` currently provides only [BulkEditDialog](../apps/gui-qt/BulkEditDialog.h) (batch genres, tags, watched state, and ratings). There is no dialog to inspect and edit all fields of a single `Movie`, `TvShow`, or `Episode`:

- Cannot edit titles, sort/original titles, tagline, plot, premiered date, runtime, certification, studios, countries, spoken languages, writers, producers, directors, edition, media source, top 250, note, or play count.
- Cannot manage ordered `cast` (`Person { name, role, thumbUrl }`), `externalIds`, `ratings`, `artwork` references (all 15 `ArtworkKind` categories), `trailerUrl`, read-only/inspectable `media files`, `tags`/`genres`, or `<lockdata>` (`lockData`) per entity.
- Cannot save changes back to `LibraryWorkspace` + SQLite/snapshot or optionally write the updated NFO atomically.

---

## 2. Target Architecture

### ASCII Diagram: Single-Entity Metadata Editor Layers

```
+-------------------------------------------------------------------------------+
|                 SINGLE-ENTITY METADATA EDITOR ARCHITECTURE                    |
|                                                                               |
|  [Tier 3: Qt6 GUI — apps/gui-qt]                                              |
|    MainWindow (toolbar "Edit..." + context menu + double-click row)           |
|        |                                                                      |
|        ▼                                                                      |
|    EntityEditDialog (QDialog, 7-tab QTabWidget)                               |
|     ├── Tab 1: Details    (titles, plot, year, runtime, premiered, cert,      |
|     │                      edition, source, top250, status, directors,        |
|     │                      writers, producers, studios, countries, languages, |
|     │                      watched, playCount, note)                          |
|     ├── Tab 2: Cast       (QTableWidget: Name | Role | Thumb URL + Add/Up/Dn/ |
|     │                      Remove)                                            |
|     ├── Tab 3: Artwork    (QTableWidget: Kind[15] | URL/Path + Add/Remove)    |
|     ├── Tab 4: Trailers   (trailerUrl edit + URL safety validation indicator) |
|     ├── Tab 5: Media Files(read-only table: Path | Kind | Size | TechInfo)    |
|     ├── Tab 6: Tags & IDs (genres, tags, externalIds table, ratings table)    |
|     └── Tab 7: Lock       (lockData <lockdata> checkbox, is3D, isOffline,     |
|                            optional "Write NFO on Save" checkbox)             |
|        |                                                                      |
|        ▼                                                                      |
|  [Tier 2: Qt Adapter — libs/FileManagerQt]                                    |
|    FileManagerController:                                                     |
|      • updateMovie(row, const Movie&, bool writeNfo)                          |
|      • updateTvShow(row, const TvShow&, bool writeNfo)                        |
|      • updateEpisode(showRow, seasonIdx, epIdx, const Episode&)               |
|      • Emits entityUpdated() + statusChanged() + refreshes Inspector          |
|        |                                                                      |
|        ▼                                                                      |
|  [Tier 1: Core — libs/MediaCore]                                              |
|    LibraryWorkspace::replaceMovies() / replaceShows() (existing)              |
|    NfoCodec + NfoNamingPolicy (existing atomic NFO write when requested)      |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Edit & Save Flow

```mermaid
flowchart TD
    TRIGGER["MainWindow: Edit Action / Double-Click / Context Menu"] --> LOAD["Snapshot Movie / TvShow / Episode from Model"]
    LOAD --> DLG["EntityEditDialog (7 Tabs)"]

    DLG --> CANCEL["Cancel -> No Mutation"]
    DLG --> SAVE["OK / Save -> Validate Fields"]

    SAVE --> VAL{"Valid Year / Runtime / Rating / ISO Date?"}
    VAL -->|No| ERR["Inline Validation Message (keep dialog open)"]
    VAL -->|Yes| CTRL["FileManagerController::updateMovie / updateTvShow / updateEpisode"]

    CTRL --> MODEL["Update Table Model + LibraryWorkspace + SQLite/Snapshot"]
    CTRL --> NFO{"writeNfo checked?"}
    NFO -->|Yes| WRITE["Atomic NFO write via NfoNamingPolicy + NfoCodec"]
    NFO -->|No| DONE["Refresh Inspector + Emit statusChanged"]
    WRITE --> DONE
```

---

## 3. Detailed Component Design

### 3.1 Tier 2 — `FileManagerController` (`libs/FileManagerQt/FileManagerController.{h,cpp}`)

Add 3 minimal, cohesive mutation APIs (all names `< 30` chars, `[[nodiscard]]`):

1. `[[nodiscard]] bool updateMovie(int row, const tfm::media::Movie& updated, bool writeNfo = false);`
   - Bounds-check `row` against `movieModel_.rowCount()`.
   - Preserve immutable identity fields (`id`, `sourceId`, `files`) from the existing record so dialog edits cannot accidentally orphan physical files or break SQLite foreign keys.
   - Replace the movie in `movieModel_` and call `workspace_.replaceMovies(...)`.
   - If `writeNfo`, call `writeMovieNfo(row, currentNfoDialect)` and trigger `PostProcessTrigger::AfterNfoWrite` (reusing existing controller path).
   - Refresh Inspector (`selectMovie(row)`) if `row` is currently selected, emit `statusChanged(...)` and `entityUpdated()`.
2. `[[nodiscard]] bool updateTvShow(int row, const tfm::media::TvShow& updated, bool writeNfo = false);`
   - Same contract: preserve `id`, `sourceId`, and `seasons` (unless edited via `updateEpisode()`).
   - Optional `writeNfo` writes `tvshow.nfo` atomically when a valid source root exists.
3. `[[nodiscard]] bool updateEpisode(int showRow, int seasonIdx, int epIdx, const tfm::media::Episode& updated);`
   - Bounds-check all three indices, preserve `id`, `showId`, and `files`, persist via `workspace_.replaceShows(...)`, and refresh `tvShowModel_`.

### 3.2 Tier 3 — `EntityEditDialog` (`apps/gui-qt/EntityEditDialog.{h,cpp}`)

1. **Entity Mode Enum:**
   ```cpp
   enum class EntityEditKind : std::uint8_t { Movie = 0U, TvShow, Episode };
   ```
2. **Constructors (one per entity type, zero raw `new`/`delete`):**
   - `explicit EntityEditDialog(const tfm::media::Movie& movie, QWidget* parent = nullptr);`
   - `explicit EntityEditDialog(const tfm::media::TvShow& show, QWidget* parent = nullptr);`
   - `explicit EntityEditDialog(const tfm::media::Episode& episode, const QString& showTitle = {}, QWidget* parent = nullptr);`
3. **7-Tab Layout (`QTabWidget`):**
   - **Tab 1 — Details:** `QFormLayout` inside a `QScrollArea`. Adapts visible fields per `EntityEditKind`:
     - Common: Title, Plot, Directors, Writers, Premiered / Aired (`YYYY-MM-DD`, validated via `isValidIsoDate()`), Media Source (`QComboBox` of `MediaSource`), Watched checkbox.
     - Movie/TvShow: Original Title, Certification, Studios, Countries, Spoken Languages, Year (`0` = unset, else `ReleaseYear::kMinYear..kMaxYear`), Note.
     - Movie-only: Sort Title, Tagline, Movie Set Name, Runtime (min), Edition (`MediaEdition` combo + Custom Edition text), Producers, Top 250 (`0..250`), Play Count.
     - TvShow-only: Status (`Continuing`, `Ended`, `Canceled`, `Upcoming`, editable combo).
     - Episode-only: Season #, Episode # (read-only header label showing `SxxExx` context).
   - **Tab 2 — Cast:** `QTableWidget` (`Name`, `Role`, `Thumb URL`) with `Add`, `Remove`, `Move Up`, `Move Down` buttons. Disabled cleanly for `Episode` (which has no `cast` vector).
   - **Tab 3 — Artwork:** `QTableWidget` (`Kind` dropdown with all 15 `ArtworkKind` values, `URL / Relative Path`) with `Add` and `Remove` buttons. Disabled cleanly for `Episode`.
   - **Tab 4 — Trailers:** `QLineEdit` for `trailerUrl` with live URL safety validation using `ArtworkDownloader::isSafeHttpUrl()` (also allowing empty string or `plugin://` URIs for Kodi compatibility).
   - **Tab 5 — Media Files:** Read-only `QTableWidget` (`Relative Path`, `Kind`, `Size`, `Container / Codecs`) populated from `movie.files` / `episode.files` (and aggregated season episode files for `TvShow`).
   - **Tab 6 — Tags & IDs:**
     - Comma-separated `Genres` and `Tags` `QLineEdit`s (Movie/TvShow).
     - `External IDs` `QTableWidget` (`Provider` combo of `ExternalProvider`, `ID`, `Primary` checkbox) with `Add` / `Remove`.
     - `Ratings` `QTableWidget` (`Source`, `Score 0..10`, `Votes`, `Default` checkbox) with `Add` / `Remove` (or single `RatingScore` spinbox for `Episode`).
   - **Tab 7 — Lock & Flags:**
     - `<lockdata>` (`lockData`) checkbox explaining it blocks automated scraper overwrites.
     - Movie-only: `is3D` and `isOffline` checkboxes.
     - `Write NFO file on Save` checkbox (Movie/TvShow).
4. **Accessors & Validation:**
   - `[[nodiscard]] tfm::media::Movie buildMovie() const;`
   - `[[nodiscard]] tfm::media::TvShow buildTvShow() const;`
   - `[[nodiscard]] tfm::media::Episode buildEpisode() const;`
   - `[[nodiscard]] bool writeNfoRequested() const noexcept;`
   - `[[nodiscard]] bool validateInput(QString& outError) const;` (checks `isValidIsoDate()` when date non-empty, `ReleaseYear` range, `RatingScore` range `[0..10]`, `top250 <= 250`, and rejects empty `title`).
   - Connect `QDialogButtonBox::accepted` through `validateInput()` so invalid inputs show an inline warning label without closing the dialog.

### 3.3 Tier 3 — `MainWindow` Integration (`apps/gui-qt/MainWindow.{h,cpp}`)

- Add `void openEntityEditDialog();` on `MainWindow`.
  - When `currentPage() == 1` (Movies) and a movie row is selected: opens `EntityEditDialog(movie)` -> on accept calls `controller_.updateMovie(sourceRow, dlg.buildMovie(), dlg.writeNfoRequested())`.
  - When `currentPage() == 2` (TV Shows) and a show row is selected: opens `EntityEditDialog(show)` -> on accept calls `controller_.updateTvShow(sourceRow, dlg.buildTvShow(), dlg.writeNfoRequested())`.
- Wire into:
  - Toolbar `"Edit..."` action (next to `"Bulk Edit..."`).
  - Row right-click context menu (`buildRowContextMenu()` for Movies and TV Shows).
  - Double-click on `movieView_` / `tvShowView_` row (optional convenience matching tinyMediaManager).
- Register `EntityEditDialog.h` / `EntityEditDialog.cpp` in [apps/gui-qt/CMakeLists.txt](../apps/gui-qt/CMakeLists.txt).

---

## 4. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `updateMovie()`, `updateTvShow()`, `updateEpisode()`, and `entityUpdated()` signal to `FileManagerController.{h,cpp}` | `FileManagerQt` builds with 0 warnings |
| **2** | Create `apps/gui-qt/EntityEditDialog.{h,cpp}`, register in `CMakeLists.txt`, and wire `MainWindow::openEntityEditDialog()` | `GuiQtCore` & `tfm-gui` build with 0 warnings |
| **3** | Add comprehensive unit tests in `tests/FileManagerQtTests/TestFileManagerQt.cpp` | New tests pass in offscreen Qt6 mode |
| **4** | Run full CTest suite, all 4 static compliance scripts, and update [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | Full CTest + compliance scripts pass |

---

## 5. Edge-Case & Characterization Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `tests/FileManagerQtTests/TestFileManagerQt.cpp` (`EntityEditDialogRoundTripValidationAndPersistence`) | 1. **Movie Round-Trip (All 7 Tabs):** populate all rich fields, cast reorder (add/move/remove), artwork across extended `ArtworkKind` values (`ClearArt`, `KeyArt`, `SeasonPoster`), trailer URL, external IDs, ratings, tags/genres, and `lockData = true`; verify `buildMovie()` preserves every field verbatim.<br>2. **Validation Rejections:** empty title, invalid ISO date (`"2024-13-45"`), out-of-range year, and unsafe trailer string fail `validateInput()` with descriptive error.<br>3. **TvShow & Episode Round-Trip:** verify `TvShow` status/certification/studios/lockData and `Episode` title/aired/rating/watched/lockData edits.<br>4. **Controller Identity Preservation:** `updateMovie()` / `updateTvShow()` / `updateEpisode()` preserve `id`, `sourceId`, and `files`, reject out-of-range rows cleanly, persist to `LibraryWorkspace`, and write updated `<lockdata>true</lockdata>` NFO when `writeNfo = true`. |
