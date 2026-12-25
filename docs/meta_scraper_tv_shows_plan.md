# Implementation Plan: Universal MetaScraper for TV Shows

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [additional_metadata_scrapers_plan.md](additional_metadata_scrapers_plan.md) | [interactive_scrape_match_plan.md](interactive_scrape_match_plan.md)

## 1. Problem Statement

Section **2.2 (TV Show & Episode Management — Universal MetaScraper for TV Shows)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L88) notes that [MetaScraper.h](../libs/ScraperCore/MetaScraper.h#L39-L60) implements `fetchMovie()`, `fetchAlbum()`, `fetchArtist()`, and `fetchSong()`, while `IMetadataScraper::fetchTvShow()` already exists in [IScraper.h](../libs/ScraperCore/IScraper.h#L62-L64) with no multi-provider merge coordinator for TV shows.

---

## 2. Target Architecture

### ASCII Diagram: Multi-Provider TV Show Merge

```
+-------------------------------------------------------------------------------+
|  MetaScraper::fetchTvShow(idsByProvider, lang, outShow)                       |
|                                                                               |
|   1. coreOrder    -> IMetadataScraper::fetchTvShow()                          |
|        First non-empty wins for: title, originalTitle, plot, status, year,    |
|        genres, cast, certification, studios, countries, spokenLanguages,      |
|        premiered, trailerUrl; merges unique ExternalIds and Season/Episode    |
|        lists by (seasonNumber, episodeNumber)                                 |
|   2. ratingOrder  -> collects & deduplicates RatingEntry by provider source   |
|   3. artworkOrder -> IArtworkScraper::fetchArtwork(TvShow) (deduped URL/path) |
|                                                                               |
|   Returns ScraperError::Ok if >= 1 provider succeeded; last error otherwise.  |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Graceful Partial Degradation Flow

```mermaid
flowchart TD
    IN["idsByProvider + LanguageCode + MetaPolicy"] --> CORE["Loop policy.coreOrder<br/>IMetadataScraper::fetchTvShow()"]
    CORE --> MERGE["Merge Core Fields, ExternalIds &amp; Seasons/Episodes"]
    MERGE --> RAT["Loop policy.ratingOrder<br/>Merge Unique RatingEntry Sources"]
    RAT --> ART["Loop policy.artworkOrder<br/>IArtworkScraper::fetchArtwork(TvShow)"]
    ART --> OK{"anyOk?"}
    OK -->|Yes| RET1["Return ScraperError::Ok + Merged TvShow"]
    OK -->|No| RET2["Return Last ScraperError"]
```

---

## 3. Detailed Component Design

### 3.1 `MetaScraper::fetchTvShow()` (`libs/ScraperCore/MetaScraper.{h,cpp}`)

```cpp
[[nodiscard]] ScraperError fetchTvShow(
    const std::map<std::string, tfm::media::ExternalId, std::less<>>& idsByProvider,
    LanguageCode lang,
    tfm::media::TvShow& outShow) const;
```

- Mirrors `MetaScraper::fetchMovie()` exactly:
  - Uses per-call `std::map` cache so providers appearing in both `coreOrder` and `ratingOrder` are queried only once.
  - Fills empty scalar/list fields (`title`, `originalTitle`, `plot`, `status`, `year`, `genres`, `cast`, `certification`, `studios`, `countries`, `spokenLanguages`, `premiered`, `trailerUrl`) in `coreOrder` priority.
  - Merges `externalIds` deduplicated by `(provider, id)`.
  - Merges `seasons` / `episodes` by `(seasonNumber, episodeNumber)` so a secondary provider fills missing episode titles/plots/aired dates without duplicating episodes.
  - Merges `ratings` deduplicated by lowercase ASCII `source` (reusing existing `mergeRatings()` helper).
  - Queries `IArtworkScraper::fetchArtwork(..., ScraperMediaKind::TvShow, ...)` for `artworkOrder` providers and deduplicates by `urlOrPath`.
  - Gracefully degrades when a subset of providers fails or lacks an ID.

### 3.2 Safety & Compliance Invariants

- **Zero Qt in Tier 1:** Lives in `libs/ScraperCore`.
- **Zero `std::regex`**, CERT STR37-C (`AsciiUtils`), strict `<cstdint>`/`<cstddef>` IWYU, `{}` on all `if`.
- **Backward compatible:** Zero changes to existing `fetchMovie`/`fetchAlbum`/`fetchArtist`/`fetchSong` behavior.

---

## 4. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Declare and implement `MetaScraper::fetchTvShow()` in `libs/ScraperCore/MetaScraper.{h,cpp}` | `ScraperCore` compiles with 0 warnings |
| **2** | Add unit & degradation tests in `tests/ScraperCoreTests/TestMetaScraper.cpp` | Priority merge, episode merge, ratings/artwork dedup, partial failure, and all-fail tests pass |
| **3** | Run `TestScraperCore`, static compliance checks, and mark row *Implemented* in [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L88) | All checks pass |

---

## 5. Edge-Case Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestMetaScraper.cpp` | 1. Merges TV core fields across primary/secondary providers (`coreOrder` priority respected).<br>2. Merges `seasons`/`episodes` by `(S, E)` filling missing title/plot/aired without duplicates.<br>3. Deduplicates `externalIds`, `ratings` (by source), and `artwork` (by URL/path).<br>4. Graceful degradation when primary fails (secondary succeeds -> `ScraperError::Ok`).<br>5. Returns last error when all configured providers fail or have no matching ID. |
