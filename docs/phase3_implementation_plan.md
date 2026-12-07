# Phase 3 Implementation Plan — `libs/ScraperCore` (Scraper SPI, Providers & Meta-Scraper)

> Parent roadmap: [implementation_plan.md](implementation_plan.md) | Previous phase: [phase2_implementation_plan.md](phase2_implementation_plan.md)

## 1. Objective & Exit Criteria

Phase 3 delivers the zero-Qt, cross-platform (**Windows + Linux**) `libs/ScraperCore` library implementing tinyMediaManager's pluggable Scraper SPI (`IMetadataScraper`, `IArtworkScraper`, `ISubtitleScraper`, `ITrailerScraper`), a zero-dependency bounded-depth JSON parser (`JsonLite`), pacing/caching infrastructure (`RateLimiter`, `ResponseCache`), nine built-in providers (**TMDb**, **OMDb**, **TVDb**, **IMDb**, **Rotten Tomatoes**, **Trakt.tv**, **next-episode.net**, **Wikipedia**, **Fanart.tv**), and the **Universal Meta-Scraper** (`MetaScraper`).

**Phase 3 is complete only when all exit gates pass:**
1. Clean build with `-DWARNINGS_AS_ERRORS=ON -DENABLE_HARDENING=ON -DTFM_ENABLE_QT=OFF` on Windows MSVC 2022 and Linux GCC/Clang.
2. Full CTest suite (`TestPhase0Smoke` + `TestFileCore` + `TestMediaCore` + `TestScraperCore`) passes 100% offline with 0 failures.
3. Security & DO-178C-inspired verification tests confirm:
   - `JsonLite` rejects recursion depth `> 32`, payloads `> 16 MiB`, and malformed tokens (MC/DC vectors).
   - `ApiKey` never leaks raw secrets into diagnostics/logs.
   - Systematic fault injection (`statusCode = 0`, `401`, `429`, `500`, truncated JSON) produces deterministic `ScraperError` codes without crashing or throwing.
4. Static audits pass with exit code `0`:
   - `verify_iwyu_cstdint.py --strict libs tests`
   - `verify_function_lengths.py libs tests`
   - `verify_type_conversions.py libs tests`
   - `verify_relative_paths.py --strict`
5. Zero regressions in Phase 0–2 tests and zero `#include <Q...>` anywhere in `libs/ScraperCore`.

---

## 2. `libs/ScraperCore` Architecture

### ASCII Diagram: Scraper SPI, Providers & Meta-Scraper

```
+-------------------------------------------------------------------------------+
|                       libs/ScraperCore (tfm::scraper)                         |
|                                                                               |
|   [Value Objects & SPI]                                                       |
|     ScraperId  LanguageCode  MatchScore  ApiKey (<REDACTED>)                  |
|     IScraperProvider -> IMetadataScraper | IArtworkScraper | ISubtitleScraper |
|     ScraperRegistry  -> provider lookup & capability discovery                |
|               │                                                               |
|               ▼                                                               |
|   [Universal Meta-Scraper]                                                    |
|     MetaScraper (per-field provider priority + graceful partial fallback)     |
|       ├──► TmdbScraper           (IMetadataScraper + IArtworkScraper)         |
|       ├──► OmdbScraper           (IMetadataScraper: IMDb/RT/Metacritic)       |
|       ├──► TvdbScraper           (IMetadataScraper + IArtworkScraper)         |
|       ├──► ImdbScraper           (IMetadataScraper: JSON-LD + suggestions)    |
|       ├──► RottenTomatoesScraper (IMetadataScraper: critic/audience scores)   |
|       ├──► TraktScraper          (IMetadataScraper: Trakt v2 REST API)        |
|       ├──► NextEpisodeScraper    (IMetadataScraper: TV schedule/status/dates) |
|       ├──► WikipediaScraper      (IMetadataScraper: REST v1 + MediaWiki JSON) |
|       └──► FanartScraper         (IArtworkScraper: ClearLogo, Banner, Disc)   |
|               │                                                               |
|               ▼                                                               |
|   [Transport & Parsing Pipeline]                                              |
|     RateLimiter (token bucket) -> ResponseCache (bounded LRU/TTL)             |
|     -> IHttpClient (HTTPS / MockHttpClient) -> JsonLite (depth <= 32)         |
|                                                                               |
|   Depends on: libs/MediaCore + libs/FileCore (Tier 1, strictly zero Qt)       |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: ScraperCore Dependencies

```mermaid
flowchart TD
    FC["libs/FileCore<br/>(AsciiUtils, CancelToken)"]
    MC["libs/MediaCore<br/>(Movie, TvShow, ArtworkRef, ExternalId)"]
    VO["ScraperValueObjects &amp; ScraperTypes"]
    SPI["IScraper SPI &amp; ScraperRegistry"]
    JSON["JsonLite (Bounded Depth <= 32)"]
    HTTP["IHttpClient, RateLimiter &amp; ResponseCache"]
    PROV["Providers: Tmdb / Omdb / Tvdb / Imdb /<br/>RottenTomatoes / Trakt / NextEpisode / Fanart"]
    META["MetaScraper (Field-Level Merge)"]

    VO --> FC & MC
    SPI --> VO & MC
    JSON --> FC
    HTTP --> VO & FC
    PROV --> SPI & JSON & HTTP
    META --> SPI & PROV
```

---

## 3. Deliverables & Exact File List

All headers (`.h`) and implementations (`.cpp`) are co-located directly inside `libs/ScraperCore/`.

| Step | Production Files (`libs/ScraperCore/`) | Companion Tests (`tests/ScraperCoreTests/`) |
| :--- | :--- | :--- |
| **3.1** | `ScraperValueObjects.{h,cpp}`, `ScraperTypes.h`, `IScraper.h`, `ScraperRegistry.{h,cpp}` | `TestScraperValueObjects.cpp` |
| **3.2** | `JsonLite.{h,cpp}` | `TestJsonLite.cpp` |
| **3.3** | `IHttpClient.h`, `RateLimiter.{h,cpp}`, `ResponseCache.{h,cpp}` | `TestRateLimiterAndCache.cpp` |
| **3.4** | `TmdbScraper.{h,cpp}`, `OmdbScraper.{h,cpp}`, `TvdbScraper.{h,cpp}`, `ImdbScraper.{h,cpp}`, `RottenTomatoesScraper.{h,cpp}`, `TraktScraper.{h,cpp}`, `NextEpisodeScraper.{h,cpp}`, `WikipediaScraper.{h,cpp}`, `FanartScraper.{h,cpp}` | `TestProviders.cpp` |
| **3.5** | `MetaScraper.{h,cpp}` | `TestMetaScraper.cpp` |
| **3.6** | `libs/ScraperCore/CMakeLists.txt` + root `CMakeLists.txt` | `tests/ScraperCoreTests/CMakeLists.txt` + `tests/CMakeLists.txt` |

---

## 4. Detailed Step-by-Step Plan (Verifiable Goals)

### Step 3.1 — Value Objects, Types, SPI Interfaces & Registry
- **`ScraperValueObjects.{h,cpp}`**:
  - `ScraperId`: validated lowercase ASCII slug `[a-z0-9_-]`, length `[1, 32]`.
  - `LanguageCode`: validated ISO 639-1 2-letter lowercase ASCII (`"en"`, `"de"`, `"el"`).
  - `MatchScore`: finite float bounded `[0.0f, 1.0f]` (rejects NaN/Inf).
  - `ApiKey`: non-logging credential wrapper (`empty()`, `raw()`, `redacted() -> "<REDACTED>"`).
- **`ScraperTypes.h`**:
  - `ScraperError` (`Ok`, `NetworkError`, `RateLimited`, `Unauthorized`, `NotFound`, `ParseError`, `InvalidConfig`, `Canceled`).
  - `ScraperMediaKind` (`Movie`, `TvShow`, `Episode`), `ScraperCaps` bitmask (`Metadata`, `Artwork`, `Subtitles`, `Trailers`).
  - `ScraperQuery`, `SearchResult`, `SubtitleResult`, `TrailerResult`, `ScraperConfig`.
- **`IScraper.h`** & **`ScraperRegistry.{h,cpp}`**:
  - `IScraperProvider`, `IMetadataScraper`, `IArtworkScraper`, `ISubtitleScraper`, `ITrailerScraper`.
  - `ScraperRegistry` stores registered providers by `ScraperId` and supports capability-filtered discovery.
- **Verify:** `TestScraperValueObjects` validates MC/DC boundary conditions for `ScraperId`, `LanguageCode`, `MatchScore`, `ApiKey::redacted()`, and `ScraperRegistry` lookup.

### Step 3.2 — Bounded-Depth `JsonLite` Parser
- **`JsonLite.{h,cpp}`**:
  - Zero external deps, zero `std::regex`.
  - Enforces `kMaxDepth = 32U` **inside** recursive `parseValue(depth)` and `kMaxPayloadBytes = 16 MiB`.
  - Full RFC 8259 support: `Null`, `Bool`, `Number`, `String` (including `\n`, `\"`, `\\`, `\uXXXX` + UTF-16 surrogate pairs), `Array`, `Object`.
  - Safe typed accessors: `find(key)`, `asString()`, `asNumber()`, `asInt64()`, `asBool()`, `asArray()`, `asObject()`.
- **Verify:** `TestJsonLite` validates nested objects/arrays, Unicode escapes, depth `> 32` rejection (`JsonError::DepthLimitExceeded`), oversized payload rejection, and malformed-syntax MC/DC vectors.

### Step 3.3 — `IHttpClient` Seam, `RateLimiter` & `ResponseCache`
- **`IHttpClient.h`**:
  - Pure virtual seam `get(const HttpRequest&, HttpResponse&)` + `urlEncode(std::string_view)` (ASCII-safe, zero `<cctype>`).
  - `HttpRequest` (`url`, `headers`, `timeoutMs`, `maxBodyBytes`) and `HttpResponse` (`statusCode`, `body`, `transportError`).
- **`RateLimiter.{h,cpp}`**:
  - Per-`ScraperId` token bucket with injectable monotonic millisecond clock (`ClockFn`) for 0ms deterministic tests and HTTP `429` retry-after cooldown.
- **`ResponseCache.{h,cpp}`**:
  - Bounded-capacity (`maxEntries`) TTL cache with LRU eviction; never stores or logs raw `ApiKey` headers.
- **Verify:** `TestRateLimiterAndCache` verifies token replenishment, burst cap, `429` cooldown, TTL expiry, and bounded LRU eviction using a synthetic clock.

### Step 3.4 — Built-In Scrapers (8 Providers)
- **`TmdbScraper.{h,cpp}`** (`IMetadataScraper` + `IArtworkScraper`):
  - Parses TMDb `/search/movie`, `/movie/{id}`, `/movie/{id}/images`, `/search/tv`, `/tv/{id}` JSON responses.
  - Computes deterministic `MatchScore` from title match + release year delta.
- **`OmdbScraper.{h,cpp}`** (`IMetadataScraper`):
  - Parses OMDb search and IMDb-ID detail payloads (`imdbRating`, `imdbVotes`, `Runtime`, `Genre`, `Director`, `Actors`, `Plot`).
- **`TvdbScraper.{h,cpp}`** (`IMetadataScraper` + `IArtworkScraper`):
  - Parses TVDb v4 `/search`, `/series/{id}/extended`, and artwork lists.
- **`ImdbScraper.{h,cpp}`** (`IMetadataScraper`):
  - Parses IMDb suggestion JSON (`v3.sg.media-imdb.com/suggestion/...`) for search and embedded JSON-LD (`<script type="application/ld+json">`) for title details, ratings, votes, genres, directors, and cast (bounded `std::string_view` scan + `JsonLite`, zero `std::regex`).
- **`RottenTomatoesScraper.{h,cpp}`** (`IMetadataScraper`):
  - Parses Rotten Tomatoes JSON-LD / structured search payloads into critic (`rottentomatoes`) and audience (`rottentomatoes_audience`) `RatingEntry` values (normalized to `[0.0f, 10.0f]`), synopsis, and release year.
- **`TraktScraper.{h,cpp}`** (`IMetadataScraper`):
  - Implements Trakt.tv v2 REST API (`/search/movie`, `/search/show`, `/movies/{id}?extended=full`, `/shows/{id}?extended=full` with `trakt-api-version: 2` and `trakt-api-key` headers) extracting ratings, votes, runtime, genres, status, and cross-linked TMDb/IMDb/TVDb IDs.
- **`NextEpisodeScraper.{h,cpp}`** (`IMetadataScraper`):
  - Parses `next-episode.net` TV show pages/responses (bounded `std::string_view` scan, zero `std::regex`) for show status (`Continuing`/`Ended`), overview, next/previous episode air dates, and episode numbering.
- **`WikipediaScraper.{h,cpp}`** (`IMetadataScraper`):
  - Uses Wikipedia's official multilingual JSON APIs (`<lang>.wikipedia.org/w/api.php?action=query&list=search` and `/api/rest_v1/page/summary/<title>`) with zero API key required, extracting title, synopsis, release year, and lead artwork (extensible with Wikidata `P345`/`P4947` structured IDs).
- **`FanartScraper.{h,cpp}`** (`IArtworkScraper`):
  - Parses Fanart.tv `/v3/movies/{id}` and `/v3/tv/{id}` into `Poster`, `Fanart`, `Banner`, `ClearLogo`, `DiscArt`.
- **Verify:** `TestProviders` runs 100% offline against recorded fixtures for all 8 providers via a mock `IHttpClient`, plus fault-injection tests for HTTP `0`, `401`, `429`, `500`, and truncated/malformed payloads.

### Step 3.5 — Universal `MetaScraper`
- **`MetaScraper.{h,cpp}`**:
  - Configurable `MetaPolicy` specifying ordered `ScraperId` priority lists per field group:
    - `coreOrder` (title, originalTitle, year, plot, runtime, genres, cast)
    - `ratingOrder` (merges multi-provider ratings without duplicates)
    - `artworkOrder` (merges posters/fanart/clearlogo/banner across providers)
  - Graceful partial degradation: if one provider fails (`RateLimited` / `NetworkError`), `MetaScraper` retains fields from healthy providers.
- **Verify:** `TestMetaScraper` verifies TMDb + OMDb + Fanart.tv field merging, priority ordering, deduplication, and fault-injected partial degradation.

### Step 3.6 — CMake Wiring & Full Verification Gate
- Add `libs/ScraperCore/CMakeLists.txt`, register `add_subdirectory(libs/ScraperCore)` in root `CMakeLists.txt`, add `tests/ScraperCoreTests/CMakeLists.txt`, and wire `tests/CMakeLists.txt`.
- **Verify:**
  - `cmake --build build --config RelWithDebInfo --parallel` -> 0 warnings, 0 errors.
  - `ctest --test-dir build -C RelWithDebInfo --output-on-failure --parallel` -> 100% pass (Phase 0 + Phase 1 + Phase 2 + Phase 3).
  - `verify_iwyu_cstdint.py --strict libs tests`, `verify_function_lengths.py libs tests`, `verify_type_conversions.py libs tests`, and `verify_relative_paths.py --strict` all exit `0`.

---

## 5. Key Risks & Guardrails

- **Untrusted API JSON & HTML Payloads:** All provider JSON responses pass through `JsonLite` with strict depth (`<= 32`) and size (`<= 16 MiB`) limits; HTML/JSON-LD extraction for IMDb, Rotten Tomatoes, and next-episode.net uses bounded `std::string_view` scans (zero `std::regex`) and returns `ScraperError::ParseError` cleanly if upstream markup changes.
- **Credential Hygiene:** `ApiKey` values are passed in HTTP headers/query parameters only inside `IHttpClient` calls and must never be written to cache keys, error messages, or logs.
- **Offline Determinism:** Zero tests in `tests/ScraperCoreTests/` make live network calls; all HTTP responses and rate-limiter timestamps are injected deterministically.

---

## 6. Additive Extension — Phase 3B (Music & Songs Scrapers)

Extending `libs/ScraperCore` additively to scrape **Artists, Albums, and Songs** without modifying any existing video scraper contracts:

### Step 3B.1 — `IMusicScraper` SPI & Media Kinds
- Add `ScraperMediaKind::Artist`, `ScraperMediaKind::Album`, `ScraperMediaKind::Song` and `ScraperCaps::music{false}` in `ScraperTypes.h`.
- Add `IMusicScraper` in `IScraper.h`:
  - `searchMusic(const ScraperQuery&, std::vector<SearchResult>&)`
  - `fetchArtist(const ExternalId&, LanguageCode, Artist&)`
  - `fetchAlbum(const ExternalId&, LanguageCode, Album&)`
  - `fetchSong(const ExternalId&, LanguageCode, Song&)`

### Step 3B.2 — Music & Song Providers (5 Providers)
- **`WikipediaScraper` (extended with `IMusicScraper`):**
  - Uses Wikipedia's official multilingual JSON APIs (`<lang>.wikipedia.org/w/api.php?action=query&list=search` with `" musician"`, `" album"`, `" song"` query hints, and `/api/rest_v1/page/summary/<title>`) with **zero API key required** to populate artist biographies, album summaries, song descriptions, release years, and lead images.
- **`MusicBrainzScraper.{h,cpp}`** (`IMusicScraper`):
  - Uses MusicBrainz WS/2 JSON API (`musicbrainz.org/ws/2/artist`, `/release`, `/recording` with `fmt=json`, **zero API key required**, strict 1 req/sec `RateLimiter` + `User-Agent` header) for canonical MBIDs, album tracklists, durations, and Cover Art Archive URLs (`coverartarchive.org/release/<mbid>/front`).
- **`DiscogsScraper.{h,cpp}`** (`IMusicScraper`):
  - Uses Discogs REST JSON API (`/database/search`, `/artists/{id}`, `/releases/{id}`) for discographies, genres/styles, tracklists, and artwork.
- **`LastFmScraper.{h,cpp}`** (`IMusicScraper`):
  - Uses Last.fm 2.0 JSON API (`artist.getInfo`, `album.getInfo`, `track.getInfo`) for biographies, tags, duration, and album tracklists.
- **`TheAudioDbScraper.{h,cpp}`** (`IMusicScraper` + `IArtworkScraper`):
  - Uses TheAudioDB JSON API (`search.php`, `album.php`, `track.php`) for artist/album/song metadata and Kodi-compatible music artwork (artist fanart, clearlogo, album cover, CD discart).

### Step 3B.3 — `MetaScraper` Music Merge & Tests
- Add `MetaScraper::fetchArtist`, `MetaScraper::fetchAlbum`, and `MetaScraper::fetchSong` merging across `MusicBrainz` + `Wikipedia` + `Discogs` + `Last.fm` + `TheAudioDB` with graceful partial degradation.
- Add `tests/ScraperCoreTests/TestMusicScrapers.cpp` covering offline fixtures for all 5 music/song providers, HTTP `429`/`500`/malformed JSON fault injection, and `MetaScraper` music merging.
- **Verify:** All 50 existing CTest tests + new music scraper tests pass with 0 warnings and 100% IWYU compliance.
