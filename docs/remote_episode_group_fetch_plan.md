# Implementation Plan: Remote Scraper Episode Group Fetch

> Related docs: [episode_groups_ordering_plan.md](episode_groups_ordering_plan.md) | [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [meta_scraper_tv_shows_plan.md](meta_scraper_tv_shows_plan.md)

## 1. Problem Statement

Tier 1 (`EpisodeOrdering`), Tier 2 (`FileManagerController::compareEpisodeOrder()` / `applyEpisodeOrder()`), and Tier 3 (`MainWindow::openEpisodeOrderDialog()`) are implemented (see [episode_groups_ordering_plan.md](episode_groups_ordering_plan.md)). However:

- [IScraper.h](../libs/ScraperCore/IScraper.h) has no episode-group fetch method on `IMetadataScraper`.
- [TmdbScraper.h](../libs/ScraperCore/TmdbScraper.h) and [TvdbScraper.h](../libs/ScraperCore/TvdbScraper.h) do not query alternate ordering endpoints.
- [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) currently synthesizes `Absolute` numbering locally from non-special episodes; `DVD`, `Streaming`, and `Digital` orders have no remote mapping source.

---

## 2. Target Architecture

### ASCII Diagram: Remote Episode Group Fetch Pipeline

```
+-------------------------------------------------------------------------------+
|  Tier 1 — libs/ScraperCore                                                    |
|                                                                               |
|   ScraperError::NotSupported (additive enum value in ScraperTypes.h)          |
|   IMetadataScraper::fetchEpisodeGroups(extId, lang, outGroups)                |
|     - default impl returns ScraperError::NotSupported (non-breaking)          |
|                                                                               |
|   TmdbScraper::fetchEpisodeGroups()                                           |
|     1) GET /tv/{id}/episode_groups?api_key=...&language=...                   |
|     2) GET /tv/episode_group/{group_id}?api_key=...&language=...              |
|     -> maps type 1..7 -> EpisodeOrder & builds EpisodeGroupEntry[]            |
|                                                                               |
|   TvdbScraper::fetchEpisodeGroups()                                           |
|     1) GET /series/{id}/episodes/default  (baseline aired S/E by episode id)  |
|     2) GET /series/{id}/episodes/{dvd|absolute|alternate}                     |
|     -> joins by episode id -> EpisodeGroupEntry[] (source Aired -> target)    |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  Tier 2 — libs/FileManagerQt/FileManagerController.{h,cpp}                    |
|                                                                               |
|   fetchEpisodeGroups(showRow, outGroups, outError)                            |
|     -> picks TMDb or TVDb ExternalId from TvShow::externalIds                 |
|     -> delegates to configured provider via IHttpClient / scraper registry    |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  Tier 3 — apps/gui-qt/MainWindow.cpp                                          |
|                                                                               |
|   openEpisodeOrderDialog()                                                    |
|     -> adds "Fetch Remote Groups" action                                      |
|     -> populates target combo with fetched EpisodeGroup entries               |
|     -> keeps local Absolute synthesis as offline fallback                     |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Remote Fetch & Fallback Flow

```mermaid
flowchart TD
    UI["MainWindow::openEpisodeOrderDialog()"] --> FETCH["Fetch Remote Groups"]
    FETCH --> CTRL["FileManagerController::fetchEpisodeGroups(showRow)"]
    CTRL --> ID{"TvShow has TMDb or TVDb ID?"}
    ID -->|No| FALLBACK["Local Absolute Fallback"]
    ID -->|TMDb| TMDB["TmdbScraper::fetchEpisodeGroups()"]
    ID -->|TVDb| TVDB["TvdbScraper::fetchEpisodeGroups()"]
    TMDB --> GRPS["std::vector<EpisodeGroup>"]
    TVDB --> GRPS
    GRPS -->|Ok| COMBO["Populate Group Selector"]
    GRPS -->|Error / Offline| FALLBACK
    COMBO --> CMP["compareEpisodeOrder() -> Side-by-Side Diff"]
    CMP --> APPLY["applyEpisodeOrder() -> EpisodeOrdering::remapShow()"]
```

---

## 3. Detailed Component Design

### 3.1 `ScraperTypes.h` (`libs/ScraperCore/ScraperTypes.h`)

Add `NotSupported` at the end of `ScraperError` (additive; existing enumerator values remain unchanged):

```cpp
enum class ScraperError : std::uint8_t {
    Ok = 0U,
    NetworkError,
    RateLimited,
    Unauthorized,
    NotFound,
    ParseError,
    InvalidConfig,
    Canceled,
    NotSupported    ///< Provider does not implement this optional endpoint.
};
```

### 3.2 `IMetadataScraper` (`libs/ScraperCore/IScraper.h`)

Add `#include "EpisodeOrdering.h"` and a non-breaking virtual method with a default implementation:

```cpp
/// @brief Fetch remote alternate episode orderings (DVD, Absolute, Streaming, Digital).
/// @param[in] extId External provider ID for the TV show.
/// @param[in] lang Preferred metadata language.
/// @param[out] outGroups Populated episode groups on ScraperError::Ok.
/// @return ScraperError::Ok on success; ScraperError::NotSupported by default.
[[nodiscard]] virtual ScraperError fetchEpisodeGroups(
    const tfm::media::ExternalId& extId,
    LanguageCode lang,
    std::vector<tfm::media::EpisodeGroup>& outGroups) {
    (void)extId;
    (void)lang;
    outGroups.clear();
    return ScraperError::NotSupported;
}
```

Existing scrapers require zero edits.

### 3.3 `TmdbScraper` (`libs/ScraperCore/TmdbScraper.{h,cpp}`)

- **Endpoints (both routed through `fetchCachedGet()` with `RateLimiter` and `ResponseCache`):**
  1. `GET /tv/{id}/episode_groups?language={lang}&api_key={key}`
     - Cache key: `"tmdb:epgroups:" + langStr + ":" + extId.id`
     - Parses `results[]`: `id`, `name`, `type`.
  2. `GET /tv/episode_group/{group_id}?language={lang}&api_key={key}`
     - Cache key: `"tmdb:epgroup:" + langStr + ":" + groupId`
     - Parses `groups[]` (each has `order` as `targetSeason`, and `episodes[]` where `season_number`/`episode_number` give `sourceSeason`/`sourceEpisode` and `order + 1` gives `targetEpisode`).
- **TMDb `type` -> `EpisodeOrder` mapping:**
  - `1` (Original Air Date) -> `EpisodeOrder::Aired`
  - `2` (Absolute) -> `EpisodeOrder::Absolute`
  - `3` (DVD) -> `EpisodeOrder::Dvd`
  - `4` (Digital) -> `EpisodeOrder::Digital`
  - `5` (Story Arc) / `6` (Production) / `7` (TV) -> `EpisodeOrder::Streaming` (preserves original `name` in `EpisodeGroup::name`).
- **Bounds & safety:**
  - Clamp/validate `season_number`, `episode_number`, and `order + 1` to `[0, 65535]` before `static_cast<std::uint16_t>`.
  - Cap fetched detail groups per show (e.g., `kMaxTmdbEpisodeGroups = 16U`) to bound HTTP calls.
  - Skip malformed group/episode objects safely; return `ScraperError::ParseError` only if the root payload or required array is invalid.
  - If a single group detail fetch fails with `NetworkError`/`RateLimited`, stop early and propagate the error; if `NotFound`, skip that group.

### 3.4 `TvdbScraper` (`libs/ScraperCore/TvdbScraper.{h,cpp}`)

- **Endpoints (using existing `makeAuthReq()` + `fetchCachedGet()`):**
  1. Baseline aired list: `GET /series/{id}/episodes/default`
     - Cache key: `"tvdb:ep:" + extId.id + ":default"`
     - Builds `id -> (seasonNumber, number)` map (`sourceSeason`, `sourceEpisode`).
  2. Alternate orderings:
     - `GET /series/{id}/episodes/dvd` -> `EpisodeOrder::Dvd` (`id = "tvdb:dvd"`, `name = "DVD"`)
     - `GET /series/{id}/episodes/absolute` -> `EpisodeOrder::Absolute` (`id = "tvdb:absolute"`, `name = "Absolute"`)
     - `GET /series/{id}/episodes/alternate` -> `EpisodeOrder::Streaming` (`id = "tvdb:alternate"`, `name = "Alternate"`)
- **Join rule:**
  - For each episode in an alternate list, look up its `id` in the `default` map.
  - Emit `EpisodeGroupEntry{base.season, base.episode, alt.season, alt.episode}` only when present in both maps and values fit in `std::uint16_t`.
  - Omit empty groups (e.g., when a series has no DVD or alternate entries).
- **Pagination note (Phase 1 vs. Phase 2):**
  - Phase 1 parses `data.episodes[]` from the first page (covers most series). Add `page` loop with an explicit upper bound (e.g., `kMaxTvdbPages = 20U`) if `links.next` is non-null.

### 3.5 Tier 2 (`libs/FileManagerQt/FileManagerController.{h,cpp}`)

Add a single method on `FileManagerController`:

```cpp
[[nodiscard]] bool fetchEpisodeGroups(int showRow,
                                      std::vector<tfm::media::EpisodeGroup>& outGroups,
                                      QString& outError) const;
```

- Validates `showRow` against `tvShows_`.
- Looks up `ExternalProvider::Tmdb` (preferred) or `ExternalProvider::Tvdb` in `show.externalIds`.
- Uses the configured scraper/API key (if missing, sets `outError` cleanly and returns `false` so UI falls back to local synthesis).
- Does **not** mutate `tvShows_`; applying a chosen group still goes through `applyEpisodeOrder()`.

### 3.6 Tier 3 (`apps/gui-qt/MainWindow.cpp`)

In `MainWindow::openEpisodeOrderDialog()`:
- Add a `"Fetch Remote Groups"` button next to the target order combo.
- Store the list of `EpisodeGroup` objects backing the combo box (default entries: local `Absolute` plus empty placeholder items if no remote group is loaded yet).
- When remote fetch succeeds, append/select the fetched `EpisodeGroup` items (labeled e.g. `"[DVD] DVD Order (24 eps)"`) and refresh the side-by-side diff immediately.
- When offline, missing API key, or missing external ID, display a concise status message and preserve the local `Absolute` fallback.

---

## 4. Safety & Compliance Invariants

- **Zero Qt in Tier 1 (`ScraperCore`, `MediaCore`).**
- **Explicit `static_cast<std::uint16_t>` with range checks** (`MISRA C++:2023 Rule 7.0.6` / `CERT INT31-C`).
- **No `std::regex` on untrusted JSON payloads; reuse `JsonLite`.**
- **Explicit HTTP bounds:** max `16` detail calls for TMDb; max `20` pages for TVDb.
- **No raw `new`/`delete`; strict `<cstdint>`/`<cstddef>` IWYU.**
- **Existing scrapers and `EpisodeOrdering` APIs remain backward compatible.**

---

## 5. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `ScraperError::NotSupported` in `libs/ScraperCore/ScraperTypes.h` and default `IMetadataScraper::fetchEpisodeGroups()` in `libs/ScraperCore/IScraper.h` | Compiles cleanly with 0 warnings across all scrapers |
| **2** | Implement `TmdbScraper::fetchEpisodeGroups()` in `libs/ScraperCore/TmdbScraper.{h,cpp}` | Mock HTTP unit tests pass (list + detail + type mapping + bounds) |
| **3** | Implement `TvdbScraper::fetchEpisodeGroups()` in `libs/ScraperCore/TvdbScraper.{h,cpp}` | Mock HTTP unit tests pass (default join + DVD/Absolute/Alternate + empty omission) |
| **4** | Wire `FileManagerController::fetchEpisodeGroups()` and `MainWindow::openEpisodeOrderDialog()` | `TestFileManagerQt` + `tfm-gui` build with 0 warnings |
| **5** | Update [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L85) and [episode_groups_ordering_plan.md](episode_groups_ordering_plan.md) | Full CTest + `verify_relative_paths.py --strict` pass |

---

## 6. Edge-Case & Fault-Injection Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestTmdbScraper.cpp` | 1. Missing API key returns `ScraperError::Unauthorized`; empty ID returns `ScraperError::NotFound`.<br>2. List + detail round-trip maps TMDb types `1`/`2`/`3`/`4`/`6` to expected `EpisodeOrder` and `targetEpisode = order + 1`.<br>3. Malformed JSON or missing `results` array returns `ScraperError::ParseError`.<br>4. Out-of-range season/episode numbers (> `65535` or negative) are skipped without wrap-around.<br>5. Detail call count capped at `kMaxTmdbEpisodeGroups`.<br>6. HTTP `429` / `5xx` propagates `RateLimited` / `NetworkError`. |
| `TestTvdbScraper.cpp` | 1. Missing API key returns `ScraperError::Unauthorized`.<br>2. Joins `dvd`/`absolute`/`alternate` against `default` by episode ID; unmatched IDs skipped.<br>3. Empty alternate responses are omitted cleanly.<br>4. Paginated `links.next` respects `kMaxTvdbPages` bound.<br>5. Malformed JSON returns `ScraperError::ParseError`. |
| `TestFileManagerQt.cpp` | 1. `fetchEpisodeGroups()` returns `false` with clear error on invalid row or missing external ID.<br>2. Default `IMetadataScraper::fetchEpisodeGroups()` returns `ScraperError::NotSupported`. |
