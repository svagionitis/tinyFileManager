# Extended Facet Filters Implementation Plan

> Detailed engineering plan for **Section 2.8 (Extended Facet Filters)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md).
> Builds on [faceted_filtering_plan.md](faceted_filtering_plan.md), [rich_entity_fields_plan.md](rich_entity_fields_plan.md), and [context_menus_and_columns_plan.md](context_menus_and_columns_plan.md).
> See also [ui_step2_facet_filter_plan.md](ui_step2_facet_filter_plan.md) for contextual page visibility and collapsible drawer layout.

## 1. Objective & Gap Matrix

Extend the pure C++17 `MediaFilter` engine, saved-preset DSL (`UiViewPrefs`), Qt6 `FacetFilterBar`, `tfm-cli filter`, and `tfm-tui` with the remaining **8 facet dimensions** required for tinyMediaManager v5 parity:

| Facet | Tier 1 `MediaFilterCriteria` (Current) | DSL / `UiViewPrefs` (Current) | Qt6 `FacetFilterBar` (Current) | `tfm-cli filter` (Current) | Target Design |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **Genre** | Missing | Missing | Missing | Missing | `genre` substring match on `genres[]`; `genre:<val>`; dynamic combo; `--genre` |
| **Tag** | Missing | Missing | Missing | Missing | `tag` substring match on `tags[]`; `tag:<val>`; dynamic combo; `--tag` |
| **Certification** | Present (`certification`) | Present (`cert:`) | Missing | `--query` only | Expose dynamic combo in `FacetFilterBar` + `--cert` CLI flag |
| **Studio** | Present (`studio`) | Present (`studio:`) | Missing | `--query` only | Expose dynamic combo in `FacetFilterBar` + `--studio` CLI flag |
| **Media Source** | Present (`mediaSource`, Movie only) | Present (`source:`) | Missing | `--query` only | Add `TvShow` episode check + static enum combo + `--source` CLI flag |
| **Data Source** | Missing | Missing | Missing | Missing | `dataSourceId` (`std::uint64_t`, `0` = Any) matching `sourceId`; `datasource:<id>`; workspace combo; `--datasource` |
| **Missing Trailer** | Missing | Missing | Missing | Missing | `hasTrailer` (`TriFilter`) checking `trailerUrl` OR `MediaFileKind::Trailer`; `missing:trailer`/`has:trailer`; `No Trailer` checkbox; `--missing trailer` |
| **Movie Set** | Missing | Missing | Missing | Missing | `hasMovieSet` (`TriFilter`) + `movieSet` substring on `setName`; `set:<val>` / `missing:set` / `has:set`; dynamic combo (`All` / `In Any Set` / `No Set` / `<set>`); `--set` / `--missing set` |

### Non-Negotiable Invariants
- **Single Source of Truth in Tier 1 (`libs/MediaCore`, zero Qt):** All matching, dynamic facet extraction, DSL parsing, and preset formatting remain pure C++17 with zero Qt includes.
- **Zero-Heap Evaluation Fast Path (CERT ERR55-CPP):** `MediaFilter::summarizeMovie()`, `summarizeShow()`, `matchesSummary()`, `matchesMovie()`, and `matchesShow()` stay `noexcept` with **zero heap allocations** per row.
- **Zero `std::regex` & Locale-Independent ASCII (CERT STR37-C):** Hand-written linear `std::string_view` scanner using `AsciiUtils` (`toLowerAscii`, `equalsIgnoreCase`).
- **Quoted Multi-Word DSL Support:** Values with spaces (e.g. `studio:"Warner Bros."`, `set:"The Matrix Collection"`, `genre:"Sci-Fi"`) must parse and round-trip cleanly through `MediaFilter::parseQueryExpr()` and `UiViewPrefs::formatCriteriaQuery()`.
- **Backward Compatibility:** Default-constructed `MediaFilterCriteria::isDefault()` stays `true`; existing `ui_prefs.json` saved presets continue to load identically.

---

## 2. Architecture & Data Flow

### ASCII Diagram

```
+-------------------------------------------------------------------------------+
|                        EXTENDED FACET FILTERS PIPELINE                        |
|                                                                               |
|  [Library Catalog: Movies / TvShows / DataSources]                            |
|       │                                                                       |
|       ├──► MediaFilter::collectMovieFacets() / collectShowFacets()            |
|       │      -> MediaFacetOptions (sorted, deduped genres/tags/certs/         |
|       │         studios/movieSets; capped at 512 per facet)                   |
|       │                                                                       |
|       ▼                                                                       |
|  [Filter Inputs]                                                              |
|   • Qt6 FacetFilterBar (Row 1: NFO/Art/Subs/Trailer/Dups/Watched/Res/Codec/   |
|     Year/More/Clear/Presets; Row 2: Genre/Tag/Cert/Studio/MediaSrc/DataSrc/Set)|
|   • tfm-cli filter (--genre/--tag/--cert/--studio/--source/--datasource/      |
|     --set/--missing trailer|set/--query "...")                                |
|   • tfm-tui '/' filter bar (MediaFilter::parseQueryExpr with quoted values)   |
|       │                                                                       |
|       ▼  MediaFilterCriteria  ◄──►  UiViewPrefs::formatCriteriaQuery()        |
|                                     (ui_prefs.json presets w/ auto-quoting)   |
|  [Tier 1: MediaFilter (libs/MediaCore, noexcept, 0-heap per row)]             |
|   • summarizeMovie() / summarizeShow() -> MediaFacetSummary (+ hasTrailer)    |
|   • matchesMovie() / matchesShow() -> AND across all active facets            |
|   • computeMovieCounts() -> FacetCounts (+ missingTrailer, inMovieSet)        |
|       │                                                                       |
|       ▼                                                                       |
|  [Tier 2: MediaFilterProxyModel] -> [Tier 3: MainWindow Movies / TV Shows]    |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    CAT["LibraryWorkspace (Movies / TvShows / DataSources)"] --> COLLECT["MediaFilter::collectMovieFacets / collectShowFacets"]
    COLLECT --> BAR["Qt6 FacetFilterBar (2-Row Collapsible Strip)"]
    CLI["tfm-cli filter flags &amp; --query"] --> DSL["MediaFilter::parseQueryExpr (quoted tokens)"]
    TUI["tfm-tui '/' filter bar"] --> DSL
    PREFS["ui_prefs.json SavedFilterPreset"] <--> FMT["UiViewPrefs::formatCriteriaQuery"]
    FMT <--> DSL
    BAR --> CRIT["MediaFilterCriteria"]
    DSL --> CRIT
    CRIT --> ENGINE["MediaFilter::matchesMovie / matchesShow (0-heap noexcept)"]
    ENGINE --> PROXY["MediaFilterProxyModel (Tier 2)"]
    PROXY --> VIEW["MainWindow Movies &amp; TV Shows Views"]
```

---

## 3. Detailed Component Design

### 3.1 Tier 1 — `MediaFilter` (`libs/MediaCore/MediaFilter.{h,cpp}`)

1. **Additive `MediaFilterCriteria` Fields:**
   - `std::string genre{};` — ASCII case-insensitive substring match against `movie.genres` / `show.genres`.
   - `std::string tag{};` — ASCII case-insensitive substring match against `movie.tags` / `show.tags`.
   - `std::uint64_t dataSourceId{0U};` — `0U` = Any; exact match against `movie.sourceId.value()` / `show.sourceId.value()`.
   - `TriFilter hasTrailer{TriFilter::Any};` — matches `!trailerUrl.empty()` OR any attached `MediaFile` with `kind == MediaFileKind::Trailer`.
   - `TriFilter hasMovieSet{TriFilter::Any};` — Movie-only: `OnlyYes` requires `!movie.setName.empty() || movie.setId.isValid()`; `OnlyNo` requires neither.
   - `std::string movieSet{};` — Movie-only: ASCII case-insensitive substring match against `movie.setName`.
   - Update `MediaFilterCriteria::isDefault()` to include all 6 new fields.

2. **`MediaFacetSummary` & `FacetCounts` Extensions:**
   - Add `bool hasTrailer{false};` to `MediaFacetSummary`.
     - `inspectMediaFiles()` sets `s.hasTrailer = true` when `mf.kind == tfm::file::MediaFileKind::Trailer`.
     - `summarizeMovie()` sets `s.hasTrailer = !movie.trailerUrl.empty()` before `inspectMediaFiles(movie.files, s)`.
     - `summarizeShow()` sets `s.hasTrailer = !show.trailerUrl.empty()` before inspecting episode files.
   - Add `std::size_t missingTrailer{0U};` and `std::size_t inMovieSet{0U};` to `FacetCounts` and populate them in `computeMovieCounts()`.

3. **Zero-Heap Matching (`matchesSummary`, `matchesMovie`, `matchesShow`):**
   - Add a `noexcept` internal helper `anyContainsAsciiCI(const std::vector<std::string>& items, std::string_view needle) noexcept` reused for `genres`, `tags`, and `studios`.
   - In `matchesSummary()`: enforce `matchTri(criteria.hasTrailer, summary.hasTrailer)`.
   - In `matchesMovie()`:
     - Enforce `dataSourceId` (`criteria.dataSourceId == 0U || movie.sourceId.value() == criteria.dataSourceId`).
     - Enforce `genre`, `tag`, `hasMovieSet`, and `movieSet` (zero heap allocations).
   - In `matchesShow()`:
     - Enforce `dataSourceId`, `genre`, and `tag`.
     - Enforce `mediaSource` parity: when `criteria.mediaSource != MediaSource::Unknown`, match if any `Episode` across `show.seasons` has `ep.mediaSource == criteria.mediaSource`.
     - Ignore Movie-only facets (`hasMovieSet`, `movieSet`, `is3D`, `isOffline`, `edition`) when evaluating `TvShow` rows, preserving existing behavior.

4. **Dynamic Facet Option Extractor (`MediaFacetOptions`):**
   - ```cpp
     struct MediaFacetOptions final {
         static constexpr std::size_t kMaxValuesPerFacet{512U};
         std::vector<std::string> genres{};
         std::vector<std::string> tags{};
         std::vector<std::string> certifications{};
         std::vector<std::string> studios{};
         std::vector<std::string> movieSets{};
     };
     ```
   - `[[nodiscard]] static MediaFacetOptions collectMovieFacets(const std::vector<Movie>& movies);`
   - `[[nodiscard]] static MediaFacetOptions collectShowFacets(const std::vector<TvShow>& shows);`
   - Trims leading/trailing ASCII whitespace, skips empty strings, deduplicates case-insensitively (keeping first-seen casing), sorts deterministically by ASCII case-insensitive order, and caps each vector at `kMaxValuesPerFacet`.

5. **Query DSL Parser (`MediaFilter::parseQueryExpr()`):**
   - Upgrade tokenization to support quoted values on `key:"value with spaces"` (single pass, zero `std::regex`, zero recursion):
     - After `key:`, if the next character is `"`, scan until the closing `"` (or end of string if unterminated), yielding the inner `std::string_view` as `val`.
   - Add new token handlers:
     - `missing:trailer` / `has:trailer` -> `outCriteria.hasTrailer`
     - `missing:set` / `has:set` -> `outCriteria.hasMovieSet`
     - `genre:<val>` -> `outCriteria.genre`
     - `tag:<val>` -> `outCriteria.tag`
     - `set:<val>` -> `outCriteria.movieSet`
     - `datasource:<u64>` / `ds:<u64>` -> `outCriteria.dataSourceId` via zero-heap `parseU64()` (rejects `0`, non-digits, and `uint64_t` overflow).

### 3.2 Tier 1 — `UiViewPrefs` (`libs/MediaCore/UiViewPrefs.{h,cpp}`)

- Add `appendKeyVal(std::string& out, std::string_view key, std::string_view val)` that emits `key:val` directly when `val` has no spaces/tabs/quotes, or `key:"val"` (stripping embedded quotes) when whitespace is present.
- Update `UiViewPrefs::formatCriteriaQuery(const MediaFilterCriteria& crit)` to serialize:
  - `missing:trailer` / `has:trailer`
  - `missing:set` / `has:set`
  - `genre:`, `tag:`, `set:`, `datasource:<id>`
  - Auto-quote `cert:`, `studio:`, `genre:`, `tag:`, `set:` when containing whitespace.
- Guarantees lossless `formatCriteriaQuery()` -> `parseQueryExpr()` round-trips for all saved presets in `ui_prefs.json`.

### 3.3 Tier 2 — `FileManagerQt` (`libs/FileManagerQt/FileManagerController.{h,cpp}`)

- `MediaFilterProxyModel` already delegates `filterAcceptsRow()` to `MediaFilter::matchesMovie()` and `MediaFilter::matchesShow()`; no proxy code changes are needed.
- Expose clean adapter helpers on `FileManagerController`:
  - `[[nodiscard]] tfm::media::MediaFacetOptions movieFacetOptions() const;`
  - `[[nodiscard]] tfm::media::MediaFacetOptions showFacetOptions() const;`
  - `[[nodiscard]] QVector<QPair<std::uint64_t, QString>> dataSourceFilterChoices() const;`

### 3.4 Tier 3 — Qt6 `FacetFilterBar` & `MainWindow` (`apps/gui-qt/FacetFilterBar.{h,cpp}`, `MainWindow.{h,cpp}`)

1. **Two-Row Collapsible `FacetFilterBar` Layout:**
   - Replace top-level `QHBoxLayout` with a compact `QVBoxLayout` (`spacing = 2`, `margins = 4,2,4,2`) containing:
     - **Row 1 (Primary):** `No NFO`, `No Art`, `No Subs`, `No Trailer`, `Duplicates`, `Watched`, `Res`, `Codec`, `From`, `To`, `More` (checkable `QPushButton` toggling Row 2), `Clear`, `Presets...`, `Save...`, `Del`, `Showing X / Y`.
     - **Row 2 (`extendedRow_`, hidden by default until toggled or activated by preset):**
       - `genreCombo_` (`Genre: All` + dynamic library genres)
       - `tagCombo_` (`Tag: All` + dynamic library tags)
       - `certCombo_` (`Cert: All` + dynamic library certifications)
       - `studioCombo_` (`Studio: All` + dynamic library studios)
       - `mediaSourceCombo_` (`Media: All`, `Blu-ray`, `UHD Blu-ray`, `DVD`, `WEB-DL`, `WEBRip`, `HDTV`, `VHS`, `LaserDisc`, `TV`, `D-VHS`, `Cam`, `Telesync`)
       - `dataSourceCombo_` (`Source: All` + dynamic workspace data sources storing `sourceId` in `Qt::UserRole`)
       - `movieSetCombo_` (`Set: All`, `In Any Set`, `No Set` + dynamic library movie set names)
2. **State-Preserving Refresh & Preset Sync:**
   - `setFacetOptions(const tfm::media::MediaFacetOptions& opts)` preserves the user's current selection (case-insensitive match) when models reload; if a criterion is active for a value not in the refreshed list, keeps it selectable so presets never silently drop active filters.
   - `setDataSources(const QVector<QPair<std::uint64_t, QString>>& sources)` updates `dataSourceCombo_` without emitting `criteriaChanged`.
   - `applyCriteria()` populates all Row 1 and Row 2 controls (inserting missing dynamic values if needed for a loaded preset), auto-expands `extendedRow_` whenever any Row 2 facet is non-default, and emits `criteriaChanged` once.
   - `clearFilters()` resets both rows back to default.
3. **`MainWindow` Wiring:**
   - Refresh `facetBar_->setFacetOptions(...)` and `setDataSources(...)` when switching between Movies and TV Shows tabs (`selectPage()`) and when `movieModel()`, `tvShowModel()`, or `dataSourceModel()` resets.
   - Update `applyFacetFilter()` so `facetBar_->updateMatchCount()` displays `tvShowProxy_.rowCount() / tvShowModel()->rowCount()` on the TV Shows tab and `movieProxy_.rowCount() / movieModel()->rowCount()` on the Movies tab.

### 3.5 Tier 3 — `tfm-cli` (`apps/cli/CliParser.cpp`, `CliApp.cpp`) & `tfm-tui` (`apps/tui/TuiRenderer.cpp`)

- **`tfm-cli filter`:**
  - Extend `--missing <kind>` to accept `trailer` (`hasTrailer = OnlyNo`) and `set` (`hasMovieSet = OnlyNo`).
  - Add flags: `--genre <val>`, `--tag <val>`, `--cert <val>`, `--studio <val>`, `--source <slug>` (validated via `parseMediaSource`), `--datasource <id>` (validated `> 0`), `--set <val>`.
  - Include `missingTrailer` and `inMovieSet` in `tfm-cli filter --json` summary output.
- **`tfm-tui`:**
  - `TuiActions::applyFacetFilter()` already evaluates `'/'` input via `MediaFilter::parseQueryExpr()` -> `matchesMovie()` / `matchesShow()`, so all 8 extended facets and quoted values work immediately.
  - Update the `'/'` filter bar hint text in `TuiRenderer.cpp` to mention `genre:`, `tag:`, `cert:`, `studio:`, `source:`, `set:`, and `missing:trailer`.

---

## 4. Verification & Edge-Case Test Plan

### 4.1 Step-by-Step Execution & Verification Gates

1. **Step 1 — Tier 1 `MediaFilter` & `UiViewPrefs` (`libs/MediaCore`):**
   - Extend `MediaFilterCriteria`, `MediaFacetSummary`, `FacetCounts`, `MediaFacetOptions`, `matchesMovie`/`matchesShow`, quoted-value `parseQueryExpr()`, and `UiViewPrefs::formatCriteriaQuery()`.
   - *Verify:* `TestMediaCore` builds with zero warnings and new MC/DC + zero-heap tests in `TestMediaFilter.cpp` and `TestUiViewPrefs.cpp` pass.
2. **Step 2 — Tier 2 `FileManagerController` & Tier 3 `FacetFilterBar` / `MainWindow` (`libs/FileManagerQt`, `apps/gui-qt`):**
   - Add controller option helpers, two-row `FacetFilterBar`, and `MainWindow` dynamic refresh + tab-aware match counter.
   - *Verify:* `FileManagerQt`, `tfm-gui`, and `TestFileManagerQt` compile cleanly and pass all new `FacetFilterBar` / proxy / preset tests.
3. **Step 3 — Tier 3 `tfm-cli` & `tfm-tui` (`apps/cli`, `apps/tui`):**
   - Add new `tfm-cli filter` flags, `--missing trailer|set`, JSON counts, and TUI hint update.
   - *Verify:* `tfm-cli`, `tfm-tui`, and `TestCliTui` build cleanly and pass all new CLI/TUI filter tests.
4. **Step 4 — Full Regression & Compliance Gate:**
   - Run full CTest suite (`ctest --test-dir build --output-on-failure`), static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`), and ASan/UBSan (`./scripts/ci_sanitize_runner.sh asan ubsan`).
   - Mark Section 2.8 (**Extended Facet Filters**) in [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md), Section 15/18 in [future_features.md](future_features.md), and Row 14 in [client_feature_parity.md](client_feature_parity.md) as *Implemented* / *Done*.

### 4.2 Edge-Case & MC/DC Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestMediaFilter.cpp` (`MediaCoreTests`) | 1. **Zero-Heap Fast Path (`ZeroHeapGuard`):** `matchesMovie()` and `matchesShow()` perform 0 heap allocations with all 8 extended facets active simultaneously.<br>2. **MC/DC Per Facet:** `genre` (multi-genre hit/miss, CI), `tag` (hit/miss), `dataSourceId` (`0` = any vs exact `sourceId` match/mismatch), `hasTrailer` (`trailerUrl` only, `MediaFileKind::Trailer` sidecar only, neither -> `OnlyNo`/`OnlyYes`), `hasMovieSet` (`setName` only, `setId` only, neither), `movieSet` (substring hit/miss), `TvShow` `mediaSource` across episodes.<br>3. **Quoted DSL & Malformed Input:** `studio:"Warner Bros." set:"The Matrix Collection" genre:"Sci-Fi" datasource:42 missing:trailer`; unterminated quote handled safely without crash; `datasource:0`, `datasource:abc`, and `uint64_t` overflow fall back cleanly to `textQuery`.<br>4. **Dynamic Facet Collector:** `collectMovieFacets()` / `collectShowFacets()` deduplicate case-insensitively, trim whitespace, sort deterministically, and enforce `kMaxValuesPerFacet` cap. |
| `TestUiViewPrefs.cpp` (`MediaCoreTests`) | Lossless round-trip of `formatCriteriaQuery()` -> `parseQueryExpr()` for all 8 extended facets including multi-word values (`"Warner Bros."`, `"The Matrix Collection"`), `datasource:7`, `missing:trailer`, `has:set`. |
| `TestFileManagerQt.cpp` (`FileManagerQtTests`) | 1. `FacetFilterBar` extended controls emit single `criteriaChanged` via `applyCriteria()`, auto-expand Row 2 when loading a preset with extended facets, and reset cleanly on `clearFilters()`.<br>2. `setFacetOptions()` and `setDataSources()` preserve active selection on reload.<br>3. `MediaFilterProxyModel` filters `MovieTableModel` and `TvShowTableModel` accurately by Genre, Tag, Certification, Studio, Media Source, Data Source, Missing Trailer, and Movie Set. |
| `TestCliApp.cpp` & `TestTuiParity.cpp` (`CliTuiTests`) | 1. `tfm-cli filter --genre --tag --cert --studio --source --datasource --set --missing trailer --json` and invalid `--source`/`--datasource` `UsageError` checks.<br>2. `tfm-tui` `'/'` facet filter with quoted `studio:"..."`, `genre:`, `tag:`, `set:`, and `missing:trailer`. |

---

## 5. Phase 2 Expansion: Music, Negation, Numeric Ranges, People & Locale

*Implemented* in [MediaFilter.h](../libs/MediaCore/MediaFilter.h), [MediaFilter.cpp](../libs/MediaCore/MediaFilter.cpp), and [TestMediaFilter.cpp](../tests/MediaCoreTests/TestMediaFilter.cpp):

| Addition | API / DSL Token | Scope |
| :--- | :--- | :--- |
| **Music / `Song` Facets** | `matchesSong()`, `isSongDuplicate()`, `collectSongFacets()` | Text (title/artist/album), year, played (`watched`), duplicate, genre/`!genre`, tag/`!tag`, `dataSourceId`, `audioCodec`, `rating`, `person`/`artist` |
| **Negation Facets** | `excludeGenre` (`!genre:`), `excludeTag` (`!tag:`) | `Movie`, `TvShow`, `Song` |
| **Numeric Ranges** | `minRating`/`maxRating` (`rating:7.5..9.0`, `rating:8.0..`), `minRuntime`/`maxRuntime` (`runtime:90..150`) | Rating `[0.0, 10.0]` on `Movie`/`TvShow`/`Song`; runtime minutes on `Movie` |
| **People & Locale** | `person` (`person:`/`cast:`/`director:`/`artist:`), `language` (`lang:`/`language:`), `country` (`country:`) | Cast/directors/writers (`Movie`/`TvShow`), artist (`Song`), spoken + embedded audio/subtitle languages, production countries |

All Phase 2 evaluations remain strictly `noexcept` with **zero dynamic heap allocations** (verified by `ZeroHeapGuard` in `SupportsSongNegationNumericRangesPeopleAndLanguageZeroHeap`).

