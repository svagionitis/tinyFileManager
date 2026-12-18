# Implementation Plan: Multi-Provider Subtitles (8 Providers)

> Related docs: [subtitle_downloader_plan.md](subtitle_downloader_plan.md) | [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [SubtitleDownloader.h](../libs/ScraperCore/SubtitleDownloader.h) | [OpenSubtitlesScraper.h](../libs/ScraperCore/OpenSubtitlesScraper.h)

## 1. Objective & Scope

Expand `libs/ScraperCore` subtitle support from a single provider (`OpenSubtitlesScraper`) to an **eight-provider aggregated subtitle ecosystem** behind `ISubtitleScraper` (pure C++17, zero Qt, zero `std::regex`, bounded parsers, injectable `IHttpClient` / `RateLimiter` / `ResponseCache`):

1. **OpenSubtitles (`opensubtitles`, existing):** REST API v1 with VLsub 64-bit moviehash-first lookup, title/S/E fallback, and download quota tracking.
2. **Subdl (`subdl`, new):** Official Subdl REST JSON API v1 (`https://api.subdl.com/api/v1/subtitles`) supporting IMDb/TMDb ID, title, year, season/episode, multi-language filtering, and HI filtering.
3. **YIFY Subtitles (`yifysubtitles`, new):** Keyless movie subtitle provider (`https://yifysubtitles.ch`) via bounded zero-`std::regex` HTML table scan (`/movie-imdb/tt...` & `/search?q=...`) and zero-heap ISO-639-1 language mapper.
4. **Podnapisi.net (`podnapisi`, new):** Keyless XML API (`https://www.podnapisi.net/subtitles/search/old?sXML=1&...`) with strong European/English/Greek/Slavic coverage for Movies & TV using `XmlLite`.
5. **Gestdown (`gestdown`, new):** Keyless Addic7ed REST JSON mirror (`https://api.gestdown.info`) specialized for TV Shows & Episodes (`/shows/search/...`, `/subtitles/get/<showId>/<season>/<episode>/<lang>`).
6. **BSPlayer (`bsplayer`, new):** Keyless XML/SOAP API (`http://api.bsplayer-subtitles.com/v1.php`) supporting **keyless 64-bit OpenSubtitles moviehash** matching (`searchSubtitles` via `POST` XML + `XmlLite`).
7. **SubSource (`subsource`, new):** REST JSON API (`https://api.subsource.net/api`) Subscene successor for Movies & TV with wide release-group coverage.
8. **Jimaku (`jimaku`, new):** Official Anime subtitle REST JSON API (`https://jimaku.cc/api`) indexed by `AniList`, `MAL`, and `AniDB` IDs (integrates directly with our anime scrapers).
9. **Multi-Provider Aggregation (`SubtitleDownloader::aggregateSearch`):** Computes the 64-bit moviehash once, queries all active `ISubtitleScraper*` providers, deduplicates candidates, and ranks deterministically via `rankCandidates()`.

---

## 2. Architecture & Data Flow

```text
+-------------------------------------------------------------------------------+
|               8-PROVIDER SUBTITLE SEARCH & DOWNLOAD PIPELINE                  |
|                                                                               |
|  [Caller: tfm-cli subs --provider all|<slug> / Qt SubtitleSearchDialog]       |
|         │                                                                     |
|         ▼                                                                     |
|  [SubtitleDownloader::aggregateSearch()]                                      |
|    • Computes OpenSubtitlesHash once (if searchMode != NameOnly)              |
|    • Dispatches SubtitleQuery across enabled ISubtitleScraper providers:      |
|        ├── OpenSubtitlesScraper  (API v1 JSON, key, hash + name + quota)      |
|        ├── SubdlScraper          (API v1 JSON, key, IMDb/TMDb/name/S/E)       |
|        ├── YifySubtitlesScraper  (Keyless HTML, zero regex, Movies)           |
|        ├── PodnapisiScraper      (Keyless XML, Movies + TV, EU/Greek/Slavic)  |
|        ├── GestdownScraper       (Keyless JSON, Addic7ed TV Episodes)         |
|        ├── BsPlayerScraper       (Keyless XML/SOAP, 64-bit hash match)        |
|        ├── SubSourceScraper      (JSON, key, Movies + TV release groups)      |
|        └── JimakuScraper         (JSON, key, Anime via AniList/MAL/AniDB IDs) |
|         │                                                                     |
|         ▼                                                                     |
|  [Deduplicate + SubtitleDownloader::rankCandidates()]                         |
|    • hashMatched > human > trustedUploader > downloadCount > rating           |
|         │                                                                     |
|         ▼                                                                     |
|  [ISubtitleScraper::downloadSubtitle() -> SubtitleDownloader::saveSidecar()]  |
|    • <= 4 MiB cap, 0 NUL bytes, shared bounded stored-ZIP .srt extractor      |
|    • Atomic write to `<dir>/<stem>.<lang>[.hi].<ext>`                         |
+-------------------------------------------------------------------------------+
```

```mermaid
flowchart TD
    REQ["tfm-cli / Qt Subtitle Request"] --> AGG["SubtitleDownloader::aggregateSearch"]
    AGG --> HASH["OpenSubtitlesHash::compute (once)"]

    subgraph Providers["8 ISubtitleScraper Providers"]
        OS["OpenSubtitles (JSON + Hash)"]
        SUBDL["Subdl (JSON)"]
        YIFY["YIFY Subtitles (Keyless HTML)"]
        POD["Podnapisi (Keyless XML)"]
        GEST["Gestdown / Addic7ed (Keyless JSON TV)"]
        BSP["BSPlayer (Keyless XML + Hash)"]
        SUBS["SubSource (JSON)"]
        JIM["Jimaku (JSON Anime)"]
    end

    AGG --> Providers
    Providers --> RANK["Deduplicate + rankCandidates()"]
    RANK --> DL["downloadSubtitle() (<= 4 MiB, safe ZIP/text)"]
    DL --> SAVE["saveSidecar() -> atomic <stem>.<lang>[.hi].srt"]
```

---

## 3. Provider Comparison Matrix

| Slug | Class | Auth | Media Scope | Wire Format | Lookup Keys | HI Support |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `opensubtitles` | `OpenSubtitlesScraper` | `Api-Key` header | Movies, TV | JSON (`JsonLite`) | 64-bit hash, IMDb, TMDb, title, S/E | Yes |
| `subdl` | `SubdlScraper` | `api_key` param | Movies, TV | JSON (`JsonLite`) | IMDb, TMDb, title, year, S/E | Yes |
| `yifysubtitles` | `YifySubtitlesScraper` | **Keyless** | Movies | HTML (bounded scan) | IMDb (`tt*`), title search | Yes |
| `podnapisi` | `PodnapisiScraper` | **Keyless** | Movies, TV | XML (`XmlLite`) | Title, year, S/E, Podnapisi lang ID | Yes (`flags` `h`) |
| `gestdown` | `GestdownScraper` | **Keyless** | TV Episodes | JSON (`JsonLite`) | Show title / TVDb ID + S/E + lang | Yes (`hearingImpaired`) |
| `bsplayer` | `BsPlayerScraper` | **Keyless** | Movies, TV | XML/SOAP (`POST` + `XmlLite`) | 64-bit moviehash + file size + lang | No |
| `subsource` | `SubSourceScraper` | `apiKey` | Movies, TV | JSON (`JsonLite`) | Title, IMDb, season, lang | Yes (`hi`) |
| `jimaku` | `JimakuScraper` | `Authorization` header | Anime (Movies, TV) | JSON (`JsonLite`) | `AniList`, `MAL`, `AniDB`, title, episode | No |

---

## 4. Detailed Implementation Steps

### Step 1 — Shared Safe Subtitle Payload & Stored-ZIP Helper (`libs/ScraperCore/SubtitleDownloader.{h,cpp}`)
- Add `[[nodiscard]] static bool extractSubtitlePayload(std::string_view rawBytes, std::string& outText);`:
  - Rejects empty or `> kMaxPayloadBytes` (4 MiB).
  - If payload starts with ZIP local-header magic (`PK\x03\x04`), scans bounded ZIP local file headers (method `0` stored entries) for the first `.srt`/`.vtt`/`.ass`/`.sub` file, rejecting `..` path traversal, oversized entries, or NUL bytes in extracted text.
  - Otherwise validates plain UTF-8 text (no NUL bytes) and outputs directly.
- Add `SubtitleDownloader::aggregateSearch(fs, providers, videoPath, query, outRanked)`:
  - Computes `OpenSubtitlesHash` once (when `searchMode != NameOnly` and `query.movieHash.empty()`), dispatches across all non-null `ISubtitleScraper*` providers, deduplicates by `(providerId, downloadUrl, fileId)`, and sorts via `rankCandidates()`.

### Step 2 — Implement All 7 New `ISubtitleScraper` Providers (`libs/ScraperCore/`)
All co-located `.h`/`.cpp` pairs use `IHttpClient`, `RateLimiter`, `ResponseCache`, `JsonLite`/`XmlLite`, zero Qt, zero `std::regex`, and `< 30`-char function names:
1. **`SubdlScraper.{h,cpp}` (`subdl`):**
   - `GET <base>/subtitles?api_key=<key>&...`, parses `subtitles[]`, expands relative `/subtitle/...` to `https://dl.subdl.com/...`, filters by `hiPolicy`, downloads via `extractSubtitlePayload()`.
2. **`YifySubtitlesScraper.{h,cpp}` (`yifysubtitles`):**
   - Keyless; zero-heap `mapLanguageNameToIso()`, resolves `/movie-imdb/<tt>` or `/search?q=...`, scans `<tr data-id="...">`, movie-only (`NotFound` on TV season queries).
3. **`PodnapisiScraper.{h,cpp}` (`podnapisi`):**
   - Keyless; `GET <base>/subtitles/search/old?sXML=1&sK=<title>&sY=<year>&sTS=<S>&sTE=<E>&sJ=<langId>`, parses `<results><subtitle>` via `XmlLite` (`pid`, `release`, `languageId`, `rating`, `downloads`, `flags` containing `h` for HI, `url`).
4. **`GestdownScraper.{h,cpp}` (`gestdown`):**
   - Keyless TV-focused Addic7ed mirror; requires `season` + `episode` (`NotFound` on movies); resolves show via `/shows/search/<title>` (or `/shows/external/tvdb/<id>`), fetches `/subtitles/get/<showId>/<S>/<E>/<iso3>`, downloads `/subtitles/download/<subtitleId>`.
5. **`BsPlayerScraper.{h,cpp}` (`bsplayer`):**
   - Keyless; requires `movieHash` (`NameOnly` or empty hash -> `NotFound`); `POST` SOAP XML `logIn` (optional token) + `searchSubtitles` with 64-bit `movieHash`, `movieSize`, and `languageId`; parses `<item>` (`subDownloadLink`, `subName`, `subLang`, `subFormat`) via `XmlLite` with `hashMatched = true`.
6. **`SubSourceScraper.{h,cpp}` (`subsource`):**
   - `POST <base>/searchMovie` -> `/getMovie` -> parses `subs[]` (`subId`, `releaseName`, `lang`, `hi`, `author`, `link`), downloads via `/downloadSub`.
7. **`JimakuScraper.{h,cpp}` (`jimaku`):**
   - `Authorization: <apiKey>` header; `GET <base>/entries/search?query=<title>&anilist_id=...&mal_id=...`, then `GET <base>/entries/<id>/files?episode=<E>`, parses `[{url, name, size}]` filtering `.srt`/`.ass`/`.vtt` entries, downloads direct URLs via `extractSubtitlePayload()`.

### Step 3 — Registry, CMake & Documentation Wiring
- Add all 7 `.h`/`.cpp` pairs to `libs/ScraperCore/CMakeLists.txt`.
- Register all 7 providers in `ScraperRegistry::registerBuiltins()` (bringing `ScraperCore` to **32 built-in providers**).
- Update [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) Section 2.4 (`Subtitle Providers`) once implemented.

---

## 5. Edge-Case, Security & Regression Test Matrix

| Test Suite | Coverage |
| :--- | :--- |
| [TestSubtitleDownloader.cpp](../tests/ScraperCoreTests/TestSubtitleDownloader.cpp) | **Shared helper:** `extractSubtitlePayload()` plain `.srt`, valid stored ZIP `.srt`, ZIP with `..` path traversal rejected, deflated ZIP rejected cleanly, NUL-byte payload rejected.<br>**All 7 new providers (offline `StubHttp`):** happy-path search + download + HI filtering + language mapping for `SubdlScraper`, `YifySubtitlesScraper`, `PodnapisiScraper`, `GestdownScraper`, `BsPlayerScraper`, `SubSourceScraper`, and `JimakuScraper`.<br>**Fault injection:** missing API key (`Subdl`, `SubSource`, `Jimaku`) -> `InvalidConfig`; HTTP `401`/`404`/`429`/`500`; malformed JSON/XML & XML DTD (`<!DOCTYPE`) -> `ParseError`; movie-only (`YIFY`) vs TV-only (`Gestdown`) vs hash-only (`BSPlayer`) guards.<br>**Aggregation:** `SubtitleDownloader::aggregateSearch()` combines OpenSubtitles + Subdl + YIFY + Podnapisi + BSPlayer, deduplicates, ranks `hashMatched` first, and tolerates partial provider failure. |
| [TestAdditionalScrapers.cpp](../tests/ScraperCoreTests/TestAdditionalScrapers.cpp) | `ScraperRegistry::registerBuiltins()` registers all 32 providers including all 8 subtitle providers. |
| **Full Verification Gate** | Zero-warning RelWithDebInfo build, full CTest suite (`244+` tests, 100% pass), `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`. |
