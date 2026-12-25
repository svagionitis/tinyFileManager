# Implementation Plan: TMDb Collection Scraping

> Related docs: [movie_sets_module_plan.md](movie_sets_module_plan.md) | [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [remote_episode_group_fetch_plan.md](remote_episode_group_fetch_plan.md)

## 1. Problem Statement

Section **2.1 (Movie Sets / Collections — TMDb Collection scraping)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L74) notes that while `MovieSet` CRUD and `MovieSetTreeModel` are implemented ([movie_sets_module_plan.md](movie_sets_module_plan.md)):

- [IScraper.h](../libs/ScraperCore/IScraper.h) has no `fetchMovieSet()` method on `IMetadataScraper`.
- [TmdbScraper.h](../libs/ScraperCore/TmdbScraper.h) does not query TMDb's `GET /collection/{id}` endpoint for collection overview, poster/fanart artwork, or member movie list (`parts[]`).
- Member movie list returned by `collection/{id}` is also the foundation for future missing-movies-in-set diffing.

---

## 2. Target Architecture

### ASCII Diagram: TMDb Collection Fetch Pipeline

```
+-------------------------------------------------------------------------------+
|  Tier 1 — libs/ScraperCore                                                    |
|                                                                               |
|   struct MovieSetResult {                                                     |
|     MovieSet set{};                   // name, overview, externalIds, artwork |
|     std::vector<Movie> movies{};      // parts[]: title, year, plot, tmdbId   |
|   }                                                                           |
|                                                                               |
|   IMetadataScraper::fetchMovieSet(extId, lang, outResult)                     |
|     - default impl returns ScraperError::NotSupported (non-breaking)          |
|                                                                               |
|   TmdbScraper::fetchMovieSet()                                                |
|     GET /collection/{id}?language={lang}&api_key={key}                        |
|       - routed through fetchCachedGet() (RateLimiter + ResponseCache)         |
|       - parses name, overview, poster_path, backdrop_path, parts[]            |
|       - caps parts[] at kMaxCollectionMovies (128U)                           |
|       - sorts parts[] by (year, title) deterministically                      |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  Tier 2/3 (Optional Follow-up)                                                |
|    - FileManagerController::fetchMovieSet(collectionId, outResult, outError)  |
|    - MainWindow Sets View context menu: "Scrape Collection..."                |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Collection Scrape Flow

```mermaid
flowchart TD
    REQ["Collection ExternalId (TMDb ID)"] --> SCR["IMetadataScraper::fetchMovieSet()"]
    SCR -->|Default| NS["ScraperError::NotSupported"]
    SCR -->|TmdbScraper| HTTP["GET /collection/{id}?language=...&api_key=..."]
    HTTP -->|429 / 5xx / 404| ERR["RateLimited / NetworkError / NotFound"]
    HTTP -->|200 OK| PARSE["JsonLite::parse()"]
    PARSE --> SET["MovieSet (name, overview, tmdb id, poster, fanart)"]
    PARSE --> PARTS["Movie[] (title, year, plot, poster, tmdb id, setName)"]
    SET --> RES["MovieSetResult"]
    PARTS --> RES
```

---

## 3. Detailed Component Design

### 3.1 `MovieSetResult` (`libs/ScraperCore/ScraperTypes.h`)

```cpp
/// @struct MovieSetResult
/// @brief Collection metadata plus member movies returned by fetchMovieSet().
struct MovieSetResult final {
    tfm::media::MovieSet set{};
    std::vector<tfm::media::Movie> movies{};
};
```

### 3.2 `IMetadataScraper::fetchMovieSet()` (`libs/ScraperCore/IScraper.h`)

Non-breaking virtual method reusing the existing `ScraperError::NotSupported` enum value:

```cpp
/// @brief Fetch collection (MovieSet) metadata, artwork, and member movie list.
/// @param[in] extId External provider ID for the collection.
/// @param[in] lang Preferred metadata language.
/// @param[out] outResult Populated MovieSetResult on ScraperError::Ok.
/// @return ScraperError::Ok on success; ScraperError::NotSupported by default.
[[nodiscard]] virtual ScraperError fetchMovieSet(
    const tfm::media::ExternalId& extId,
    LanguageCode lang,
    MovieSetResult& outResult) {
    (void)extId;
    (void)lang;
    outResult = MovieSetResult{};
    return ScraperError::NotSupported;
}
```

### 3.3 `TmdbScraper::fetchMovieSet()` (`libs/ScraperCore/TmdbScraper.{h,cpp}`)

- **Guard checks:**
  - Empty `config_.apiKey` -> `ScraperError::Unauthorized`.
  - Empty `extId.id` -> `ScraperError::NotFound`.
- **Endpoint & cache key:**
  - `GET {base}/collection/{urlEncode(extId.id)}?language={lang}&api_key={key}`
  - Cache key: `"tmdb:collection:" + langStr + ":" + extId.id`
  - Uses existing `fetchCachedGet()`, `limiter_`, and `cache_`.
- **Parsed fields:**
  - `outResult.set.name` <- `root.getString("name")`
  - `outResult.set.overview` <- `root.getString("overview")`
  - `outResult.set.externalIds` <- `{id, ExternalProvider::Tmdb, true}`
  - `outResult.set.artwork`:
    - `poster_path` (non-empty) -> `{kTmdbImageBase + poster_path, ArtworkKind::Poster}`
    - `backdrop_path` (non-empty) -> `{kTmdbImageBase + backdrop_path, ArtworkKind::Fanart}`
  - `parts[]` (capped at `kMaxCollectionMovies = 128U`):
    - Each object yields a `tfm::media::Movie`: `title`, `originalTitle` (`original_title`), `plot` (`overview`), `year` (`parseYearPrefix(release_date)`), `setName` (set to `outResult.set.name`), `externalIds` (`{id, ExternalProvider::Tmdb, true}`), optional `poster_path` artwork.
    - Skip non-object entries or entries missing `title`/`id`.
    - Sort `outResult.movies` by `(year.value_or(0), title)`.

### 3.4 Tier 2 & 3 Wiring (`FileManagerController`, `MainWindow`)

#### `FileManagerController` (`libs/FileManagerQt/FileManagerController.{h,cpp}`)

Mirror `fetchEpisodeGroups()` using `scraperRegistry_->findById("tmdb")`:

```cpp
/// @brief Fetch TMDb collection metadata, artwork, and member movies by collection ID.
/// @param[in] tmdbCollectionId Numeric TMDb collection ID string (e.g. "2344").
/// @param[out] outResult Populated MovieSetResult on success.
/// @param[out] outError Human-readable diagnostic when returning false.
/// @return True on ScraperError::Ok; false otherwise.
[[nodiscard]] bool fetchMovieSet(const QString& tmdbCollectionId,
                                 tfm::scraper::MovieSetResult& outResult,
                                 QString& outError) const;
```

- **Guard checks:**
  - `scraperRegistry_ == nullptr` -> `outError = "No scraper registry configured"`, return `false`.
  - Empty/trimmed `tmdbCollectionId` -> `outError = "Enter a TMDb collection ID"`, return `false`.
  - Missing `"tmdb"` provider or non-`IMetadataScraper` -> `outError = "TMDb scraper is not registered"`, return `false`.
- **Execution:** Calls `scraper->fetchMovieSet({idStd, ExternalProvider::Tmdb, true}, LanguageCode::english(), outResult)`. On non-`Ok`, formats error code into `outError` and returns `false`.
- **Non-destructive:** Does not mutate `movieModel_`; caller decides how to present or persist overview/artwork/missing movies.

#### `MainWindow` (`apps/gui-qt/MainWindow.cpp`)

In `movieSetTreeView_`'s `customContextMenuRequested` handler (next to `Rename Set...` and `Delete Set (Keep Movies)`):
- Add action `"Scrape Collection..."`.
- Prompt for TMDb collection ID via `QInputDialog::getText()` (pre-filling the set's TMDb ID if present in `MovieSet::externalIds`).
- Call `controller_.fetchMovieSet(colId, res, err)`.
- On failure, show `QMessageBox::warning()` with `err`.
- On success, display a concise summary dialog (`QMessageBox::information()` or `QDialog`) showing the collection name, overview, artwork count (posters/fanart), and sorted member movie list (`title (year)`).

---

## 4. Safety & Compliance Invariants

- **Zero Qt in Tier 1 (`ScraperCore`).**
- **No `std::regex` on untrusted JSON payloads; reuse `JsonLite`.**
- **Explicit bound:** `kMaxCollectionMovies = 128U`.
- **Backward compatible:** Default `fetchMovieSet()` returns `ScraperError::NotSupported`; zero changes needed in other scrapers.
- **Strict `<cstdint>`/`<cstddef>` IWYU, `{}` on all `if`, function names `< 30` chars.**

---

## 5. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | *(Done)* Add `MovieSetResult` in `ScraperTypes.h` and default `IMetadataScraper::fetchMovieSet()` in `IScraper.h` | `ScraperCore` compiles cleanly with 0 warnings |
| **2** | *(Done)* Implement `TmdbScraper::fetchMovieSet()` in `TmdbScraper.{h,cpp}` | `TestScraperCore` compiles with 0 warnings |
| **3** | *(Done)* Add edge-case & fault-injection tests in `tests/ScraperCoreTests/TestProviders.cpp` | Fixture parse, artwork, sorting, `NotSupported`, `429`/`5xx`, malformed JSON, and `128`-item cap pass |
| **4** | Add `FileManagerController::fetchMovieSet()` in `libs/FileManagerQt/FileManagerController.{h,cpp}` | `FileManagerQt` compiles cleanly with 0 warnings |
| **5** | Add `"Scrape Collection..."` context menu action in `apps/gui-qt/MainWindow.cpp` `Sets View` | `tfm-gui` compiles cleanly with 0 warnings |
| **6** | Add `FetchMovieSetEdgeCases` in `tests/FileManagerQtTests/TestFileManagerQt.cpp` and update [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L74) | Full `TestFileManagerQt` + static checks + `verify_relative_paths.py --strict` pass |

---

## 6. Edge-Case & Fault-Injection Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestProviders.cpp` | *(Done)* 1. Missing API key returns `Unauthorized`; empty ID returns `NotFound`.<br>2. Default `OmdbScraper::fetchMovieSet()` returns `ScraperError::NotSupported`.<br>3. Valid fixture parses `name`, `overview`, `poster_path`, `backdrop_path`, TMDb external ID, and sorts `parts[]` by `(year, title)` with `setName` populated.<br>4. Malformed JSON returns `ParseError`; HTTP `429` / `5xx` propagates `RateLimited` / `NetworkError`.<br>5. `parts[]` exceeding `128` entries is capped cleanly at `128`.<br>6. Missing `poster_path` / `backdrop_path` / `parts` omits artwork/movies without failing. |
| `TestFileManagerQt.cpp` | 1. `fetchMovieSet()` returns `false` with clear error when `scraperRegistry_` is null.<br>2. Empty/whitespace collection ID returns `false` with clear error.<br>3. Missing `"tmdb"` provider in registry returns `false` cleanly. |
