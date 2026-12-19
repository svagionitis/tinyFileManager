# Interactive Scrape & Match Dialog — Detailed Implementation Plan

> Related roadmap: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [future_features.md](future_features.md) | [implementation_plan.md](implementation_plan.md)

## 1. Goal & Scope

Deliver a tinyMediaManager-style **Interactive Scrape & Match** workflow in both `tfm-gui` (`apps/gui-qt`) and `tfm-tui` (`apps/tui`), backed by pure C++17 zero-Qt domain services in `libs/ScraperCore` and Qt6 model/controller adapters in `libs/FileManagerQt`.

The user workflow follows three deterministic stages:
1. **Search:** Select a scraper provider (or `All Providers`), adjust title/year/language query, and run a non-blocking search.
2. **Pick Candidate:** Browse ranked matches with **poster thumbnail**, **release year**, **provider slug**, **match score**, **external IDs**, and **plot synopsis**; select a candidate to fetch full details.
3. **Choose Fields to Overwrite:** Review a side-by-side **Current vs. Scraped** field diff table, toggle individual metadata fields (`ScrapeFieldMask`), choose `OverwriteAll` vs. `FillEmptyOnly`, optionally trigger NFO rewrite, and apply atomically to the catalog.

---

## 2. Architecture & Layer Boundaries

```
+---------------------------------------------------------------------------------+
|                INTERACTIVE SCRAPE & MATCH ARCHITECTURE                          |
|                                                                                 |
|  [Tier 3: apps/gui-qt & apps/tui]                                               |
|   MainWindow ("Scrape & Match...") -> ScrapeMatchDialog (Qt6)                   |
|   TuiApp / TuiState ('s' key)      -> 3-step ScrapePicker Modal (TUI, zero Qt)  |
|         |-- Step 1: Provider + Query + Year + Language -> Search                |
|         |-- Step 2: Candidate List + Poster/Plot Preview -> Pick                |
|         +-- Step 3: OverwriteMode + Field Diff Checklist -> Apply / Cancel      |
|                 │                                                               |
|                 ▼                                                               |
|  [Tier 2: libs/FileManagerQt (GUI only)]                                        |
|   FileManagerController                                                         |
|     |-- ScrapeCandidateModel (QAbstractListModel + LRU ArtworkCache)            |
|     |-- searchScrapeMatches()  -> TaskScheduler -> scrapeSearchCompleted()      |
|     |-- fetchScrapePoster()    -> ArtworkCache / safe HTTP -> dataChanged()     |
|     |-- fetchScrape{Movie,Show,Song}()                                          |
|     +-- applyScraped{Movie,Show,Song}() -> MetadataMerge + Workspace + Model    |
|                 │                                                               |
|                 ▼                                                               |
|  [Tier 1: libs/ScraperCore (Pure C++17, Zero Qt — shared by GUI & TUI)]         |
|   ScrapeMatchSession (Registry search fan-out, dedup, ranking, fetch)           |
|   MetadataMerge      (ScrapeFieldMask, OverwriteMode, diff, immutable guard)    |
|   ScraperRegistry    (IMetadataScraper / IMusicScraper providers)               |
+---------------------------------------------------------------------------------+
```

```mermaid
flowchart TD
    subgraph Tier3["Tier 3: apps/gui-qt &amp; apps/tui"]
        MW["MainWindow::openScrapeMatchDialog()"]
        DLG["ScrapeMatchDialog"]
        TUI["TuiApp / TuiState (ScrapePicker)"]
    end

    subgraph Tier2["Tier 2: libs/FileManagerQt"]
        CTRL["FileManagerController"]
        MOD["ScrapeCandidateModel"]
        CACHE["ArtworkCache (LRU)"]
    end

    subgraph Tier1["Tier 1: libs/ScraperCore (Zero Qt)"]
        SESS["ScrapeMatchSession"]
        MERGE["MetadataMerge"]
        REG["ScraperRegistry"]
    end

    MW --> DLG
    DLG --> CTRL
    DLG --> MOD
    MOD --> CACHE
    CTRL --> MOD
    CTRL --> SESS
    CTRL --> MERGE
    TUI --> SESS
    TUI --> MERGE
    SESS --> REG
```

---

## 3. Detailed Component Design

### 3.1 Tier 1 — `libs/ScraperCore/MetadataMerge.{h,cpp}` (Pure C++17, Zero Qt)

Selective, deterministic metadata merging with strict protection of local catalog invariants.

- **`enum class OverwriteMode : std::uint8_t`** (replaces raw booleans):
  - `OverwriteAll = 0U`: Overwrite each selected field whenever the scraped entity provides a non-empty value.
  - `FillEmptyOnly`: Only write a selected field if the target entity's current field is empty / `std::nullopt`.
- **`struct ScrapeFieldMask final`**:
  - Explicit boolean flags: `title`, `originalTitle`, `sortTitle`, `tagline`, `plot`, `year`, `runtime`, `ratings`, `externalIds`, `genres`, `tags`, `directors`, `cast`, `artwork`, `setName`, `status`, `artistName`, `albumTitle`, `lyrics`, `trackNumber`.
  - Factory presets: `static ScrapeFieldMask all() noexcept`, `static ScrapeFieldMask none() noexcept`.
  - Zero-heap `noexcept` queries: `[[nodiscard]] bool anySelected() const noexcept`, `[[nodiscard]] std::uint32_t selectedCount() const noexcept`.
- **`struct MergeReport final`**:
  - `std::uint32_t fieldsUpdated{0U}`, `std::uint32_t fieldsSkippedEmpty{0U}`, `std::uint32_t fieldsPreserved{0U}`.
- **`struct FieldDiffRow final`**:
  - `std::string fieldKey{}`, `std::string fieldLabel{}`, `std::string currentSummary{}`, `std::string scrapedSummary{}`, `bool differs{false}`, `bool currentEmpty{true}`, `bool scrapedEmpty{true}`.
- **`class MetadataMerge final`**:
  - `[[nodiscard]] static MergeReport mergeMovie(tfm::media::Movie& target, const tfm::media::Movie& scraped, const ScrapeFieldMask& mask, OverwriteMode mode);`
  - `[[nodiscard]] static MergeReport mergeTvShow(tfm::media::TvShow& target, const tfm::media::TvShow& scraped, const ScrapeFieldMask& mask, OverwriteMode mode);`
  - `[[nodiscard]] static MergeReport mergeSong(tfm::media::Song& target, const tfm::media::Song& scraped, const ScrapeFieldMask& mask, OverwriteMode mode);`
  - `[[nodiscard]] static std::vector<FieldDiffRow> diffMovie(const tfm::media::Movie& current, const tfm::media::Movie& scraped);`
  - `[[nodiscard]] static std::vector<FieldDiffRow> diffTvShow(const tfm::media::TvShow& current, const tfm::media::TvShow& scraped);`
  - `[[nodiscard]] static std::vector<FieldDiffRow> diffSong(const tfm::media::Song& current, const tfm::media::Song& scraped);`
- **Safety Invariants:**
  - Never overwrite local identity or physical state (`id`, `sourceId`, `setId`, `files`, `watched`, `playCount`, local `seasons`/`episodes` file links).
  - Never wipe an existing non-empty field with an empty scraped value (even in `OverwriteAll` mode).
  - Case-insensitive ASCII deduplication (`equalsIgnoreCaseAscii`) for `genres`, `tags`, `externalIds`, and `ratings` (by source).

### 3.2 Tier 1 — `libs/ScraperCore/ScrapeMatchSession.{h,cpp}` (Pure C++17, Zero Qt)

Orchestrates provider discovery, single- or multi-provider search, deduplication, ranking, and full entity fetch.

- **Constants:** `kMaxSearchResults = 50U`.
- **Methods:**
  - `explicit ScrapeMatchSession(const ScraperRegistry& registry) noexcept;`
  - `[[nodiscard]] std::vector<std::string> listProviders(ScraperMediaKind kind) const;`
    - Returns sorted provider slugs implementing `IMetadataScraper` (for `Movie`/`TvShow`) or `IMusicScraper` (for `Artist`/`Album`/`Song`).
  - `[[nodiscard]] ScraperError search(std::string_view providerSlug, const ScraperQuery& query, std::vector<SearchResult>& outResults) const;`
    - When `providerSlug` is empty or `"all"`, fans out across all matching providers and succeeds (`ScraperError::Ok`) if at least one provider succeeds (graceful partial degradation).
    - Populates missing `SearchResult::providerId` from the originating provider's `id()`.
    - Deduplicates by `(providerId, externalId.provider, externalId.value)`.
    - Ranks deterministically: descending `MatchScore` (default `0.5F` if absent), exact year match bonus, then lexicographical title tie-break; truncates at `kMaxSearchResults`.
  - `[[nodiscard]] ScraperError fetchMovie(const SearchResult& candidate, LanguageCode lang, tfm::media::Movie& outMovie) const;`
  - `[[nodiscard]] ScraperError fetchTvShow(const SearchResult& candidate, LanguageCode lang, tfm::media::TvShow& outShow) const;`
  - `[[nodiscard]] ScraperError fetchSong(const SearchResult& candidate, LanguageCode lang, tfm::media::Song& outSong) const;`

### 3.3 Tier 2 — `libs/FileManagerQt/ScrapeCandidateModel.{h,cpp}`

Qt6 `QAbstractListModel` exposing `std::vector<tfm::scraper::SearchResult>` with LRU poster thumbnails.

- **Roles (`enum Role : int`):**
  - `kTitleRole = Qt::UserRole + 1`
  - `kOriginalTitleRole`
  - `kYearRole`
  - `kOverviewRole`
  - `kPosterUrlRole`
  - `kProviderRole`
  - `kExternalIdRole`
  - `kScoreRole`
- **API:**
  - `explicit ScrapeCandidateModel(ArtworkCache* cache = nullptr, QObject* parent = nullptr);`
  - `void setCandidates(std::vector<tfm::scraper::SearchResult> candidates);`
  - `void clear();`
  - `[[nodiscard]] const tfm::scraper::SearchResult* candidateAt(int row) const noexcept;`
  - `void setPosterPixmap(const QString& posterUrl, const QPixmap& pixmap);` (inserts into `ArtworkCache` and emits `dataChanged` on matching rows for `Qt::DecorationRole`).

### 3.4 Tier 2 — `libs/FileManagerQt/FileManagerController.{h,cpp}`

Additive, backward-compatible controller extensions:

- **Injectable Seams (for offline tests & production wiring):**
  - `void setScraperRegistry(tfm::scraper::ScraperRegistry* registry) noexcept;`
  - `void setHttpClient(tfm::scraper::IHttpClient* http) noexcept;`
- **Model Accessor:**
  - `[[nodiscard]] ScrapeCandidateModel* scrapeCandidateModel() noexcept;`
- **Queries & Actions:**
  - `[[nodiscard]] QStringList availableScrapers(tfm::scraper::ScraperMediaKind kind) const;`
  - `Q_INVOKABLE void searchScrapeMatches(const QString& providerSlug, tfm::scraper::ScraperMediaKind kind, const QString& title, int year, const QString& language);`
    - Executes on `scheduler_` with `TaskTracker` progress; marshals results to GUI thread via `QMetaObject::invokeMethod(..., Qt::QueuedConnection)`; emits `scrapeSearchCompleted(int count, const QString& errorMessage)`.
  - `Q_INVOKABLE void fetchScrapePoster(const QString& posterUrl);`
    - Checks `artworkCache_` first; validates URL via `ArtworkDownloader::isSafeHttpUrl()`; downloads bounded bytes (`<= 4 MiB`) on `scheduler_`, decodes `QPixmap`, stores in `artworkCache_`, and notifies `scrapeCandidateModel_` + emits `scrapePosterReady(const QString& posterUrl)`.
  - `[[nodiscard]] bool fetchScrapeMovie(int candidateRow, const QString& language, tfm::media::Movie& outMovie, QString& outError) const;` (plus `fetchScrapeShow`, `fetchScrapeSong`).
  - `[[nodiscard]] int applyScrapedMovie(int movieRow, const tfm::media::Movie& scraped, const tfm::scraper::ScrapeFieldMask& mask, tfm::scraper::OverwriteMode mode, bool writeNfo = false);`
  - `[[nodiscard]] int applyScrapedShow(int showRow, const tfm::media::TvShow& scraped, const tfm::scraper::ScrapeFieldMask& mask, tfm::scraper::OverwriteMode mode);`
  - `[[nodiscard]] int applyScrapedSong(int songRow, const tfm::media::Song& scraped, const tfm::scraper::ScrapeFieldMask& mask, tfm::scraper::OverwriteMode mode);`
    - Each `applyScraped*` runs `MetadataMerge`, persists through `workspace_.replace{Movies,Shows,Songs}()`, updates the Qt table model, refreshes Inspector details, optionally queues NFO rewrite, and emits `scrapeApplied(int fieldsUpdated)`.

### 3.5 Tier 3 — `apps/gui-qt/ScrapeMatchDialog.{h,cpp}` & `MainWindow.{h,cpp}`

- **`ScrapeMatchDialog` (`QDialog`):**
  - Constructed for a target `(ScraperMediaKind kind, int sourceRow)` bound to `FileManagerController&`.
  - **Search Bar:** Provider combo (`All Providers` + kind-filtered slugs), Title `QLineEdit`, Year `QSpinBox` (`0` = Any, `1888..2100`), Language `QComboBox`, **Search** button.
  - **Candidate Split View:**
    - Left: `QListView` bound to `controller_.scrapeCandidateModel()` showing poster icon, title, year, provider, and match score.
    - Right: Poster preview `QLabel` (`180x270` scaled smoothly), Title / Original Title / Year / External IDs header, and read-only Plot `QPlainTextEdit`.
  - **Field Overwrite Panel:**
    - `OverwriteMode` combo (`Overwrite selected fields` / `Fill empty fields only`).
    - **Select All**, **Select None**, and **Changed Only** buttons.
    - 3-column `QTableWidget` (`Field` checkable, `Current`, `Scraped`) populated from `MetadataMerge::diff{Movie,TvShow,Song}()`.
    - Optional **Write NFO** checkbox (Movies).
    - **Apply Selected Fields** + **Cancel** buttons.
- **`MainWindow` Wiring:**
  - Add toolbar action **Scrape & Match...** -> `MainWindow::openScrapeMatchDialog()`.
  - Maps the selected row from `movieProxy_` / `tvShowProxy_` / `musicProxy_` via `mapToSource()` and opens `ScrapeMatchDialog` for that entity.

### 3.6 Tier 3 — `apps/tui` Interactive `ScrapePicker` Modal (Zero Qt)

Replaces the hardcoded placeholder in `TuiState.cpp` with a 3-stage keyboard workflow sharing Tier 1 `ScrapeMatchSession` and `MetadataMerge`:

- **State Additions (`apps/tui/TuiTypes.h`):**
  - `enum class TuiScrapeStage : std::uint8_t { Search = 0U, Candidates, Fields };`
  - `TuiPendingAction` additions: `ScrapeSearch`, `ScrapeFetch`, `ScrapeApply`.
  - `TuiState` fields: `scrapeStage`, `scrapeQuery`, `scrapeProvider`, `scrapeOverwriteMode`, `scrapeFieldDiffs` / `scrapeFieldChecked` (bounded `std::vector`), `scrapeCandidatePlot`.
- **Keybindings (`apps/tui/TuiState.cpp`):**
  - `'s'` on `Movies`, `TvShows`, or `Music` tab opens `TuiModalKind::ScrapePicker` at `TuiScrapeStage::Search` pre-filled with the selected item's title.
  - **Stage 1 (`Search`):** Printable chars edit query, `Backspace` deletes, `Tab` cycles provider (`all` + registered slugs), `Enter` dispatches `TuiPendingAction::ScrapeSearch`, `Esc` closes.
  - **Stage 2 (`Candidates`):** `Up`/`Down` selects ranked candidate (displaying year, provider, score, and plot snippet), `Enter` dispatches `TuiPendingAction::ScrapeFetch`, `Backspace` returns to `Search`, `Esc` closes.
  - **Stage 3 (`Fields`):** `Up`/`Down` navigates field diff rows (`[x] Title: Old -> New`), `Space` toggles field selection, `'o'` toggles `OverwriteAll` vs. `FillEmptyOnly`, `'a'` selects all / `'n'` selects none, `Enter` dispatches `TuiPendingAction::ScrapeApply`, `Backspace` returns to `Candidates`, `Esc` closes.
- **Execution (`apps/tui/TuiApp.{h,cpp}`):**
  - Optional injectable `setScraperRegistry(tfm::scraper::ScraperRegistry* registry)` seam (zero network in tests).
  - Handles `ScrapeSearch` via `ScrapeMatchSession::search()`, `ScrapeFetch` via `fetchMovie`/`fetchTvShow`/`fetchSong` + `MetadataMerge::diff*()`, and `ScrapeApply` via `MetadataMerge::merge*()` + `workspace_.replace*()` + `refreshFromWorkspace()`.

---

## 4. Safety, Compliance & Regression Invariants

- **Zero-Qt Tier 1:** `MetadataMerge` and `ScrapeMatchSession` live in `libs/ScraperCore` with zero Qt headers.
- **MISRA C++:2023 / SEI CERT C++:**
  - Explicit `<cstdint>` / `<cstddef>` and `std::` qualification (strict IWYU).
  - Explicit `static_cast` for all integer conversions (`INT31-C`); ASCII-only case-folding (`STR37-C`).
  - Zero heap allocations inside `noexcept` helpers (`ScrapeFieldMask::anySelected()`, `selectedCount()`) (`ERR55-CPP`).
  - Zero `std::regex`; URL safety enforced via `ArtworkDownloader::isSafeHttpUrl()` (rejects `file://`, loopback/control characters, oversized payloads `> 4 MiB`).
  - Function names `< 30` chars; `{}` on all `if` statements; no raw `new`/`delete`.
- **Backward Compatibility:**
  - Existing `ScraperRegistry`, `IScraper`, `FileManagerController`, and `MainWindow` behavior is unchanged when `setScraperRegistry()` is not configured (dialog degrades gracefully with a clear status message).

---

## 5. Verification & Edge-Case Test Plan

1. **`tests/ScraperCoreTests/TestScrapeMatch.cpp` (Tier 1 + MC/DC + Fault Injection):**
   - `MetadataMerge` Movie/TvShow/Song tests:
     - `OverwriteAll` vs. `FillEmptyOnly` across every `ScrapeFieldMask` bit.
     - Empty scraped values never erase existing non-empty local fields.
     - Immutable local fields (`id`, `sourceId`, `files`, `watched`, `playCount`, `seasons` files) remain untouched.
     - Case-insensitive deduplication of `genres`, `tags`, `externalIds`, `ratings`.
     - Zero-heap `ZeroHeapGuard` verification on `ScrapeFieldMask::anySelected()` and `selectedCount()`.
     - `diffMovie` / `diffTvShow` / `diffSong` accuracy (`differs`, `currentEmpty`, `scrapedEmpty`).
   - `ScrapeMatchSession` tests with offline mock `IMetadataScraper` / `IMusicScraper`:
     - Single-provider search, `"all"` multi-provider fan-out, partial provider failure (fault injection: one provider returns `NetworkError`/`RateLimited`, other returns `Ok`).
     - Deduplication of identical `(provider, externalId)` candidates, deterministic ranking by score + year match + title, and `kMaxSearchResults` cap enforcement.
     - Unknown provider slug -> `ScraperError::NotFound`; empty query -> safe handling; `fetchMovie`/`fetchTvShow`/`fetchSong` with mismatched provider capability -> error.
2. **`tests/FileManagerQtTests/TestFileManagerQt.cpp` (Tier 2 & Tier 3):**
   - `ScrapeCandidateModel` role accessors, bounds checks (`candidateAt(-1)` / out-of-range), and `ArtworkCache` poster update + `dataChanged` emission.
   - `FileManagerController` offline search (`MockHttpClient` / mock provider in `ScraperRegistry`), `fetchScrapeMovie()`, `applyScrapedMovie()` with `OverwriteAll` and `FillEmptyOnly`, verifying `movieModel_` and `workspace_` update cleanly without corrupting `files` or `watched`.
   - `ScrapeMatchDialog` widget test: query pre-fill, candidate selection updates poster/plot preview, field checklist toggles update `ScrapeFieldMask`, `Apply` updates target entity, and out-of-range row / null registry handled safely.
3. **`tests/CliTuiTests/TestTuiApp.cpp` (Tier 3 TUI):**
   - Full 3-stage keyboard flow (`'s'` -> search -> pick candidate -> toggle fields with `Space` / `o` -> `Enter` apply) against an injected mock `ScraperRegistry` + `LibraryWorkspace`, verifying catalog mutation and graceful empty-registry/no-match fallback.
4. **Full Regression & Static Gate:**
   - Full `ctest --test-dir build -C RelWithDebInfo --output-on-failure` (100% pass, 0 warnings).
   - `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.
