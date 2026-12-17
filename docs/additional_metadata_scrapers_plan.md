# Implementation Plan: Additional Metadata Scrapers

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [IScraper.h](../libs/ScraperCore/IScraper.h) | [ScraperRegistry.h](../libs/ScraperCore/ScraperRegistry.h) | [nfo_schema.md](protocols/nfo_schema.md)

## 1. Objective & Scope

Expand `libs/ScraperCore` from 15 to **24 built-in pure C++17 providers** using the existing `IMetadataScraper`, `IMusicScraper`, and `IArtworkScraper` SPIs over injectable `IHttpClient`, `RateLimiter`, `ResponseCache`, `JsonLite`, and `XmlLite` (zero Qt, zero `std::regex`, bounded parser depth/size):

- **Group A — tinyMediaManager Parity (5 providers):**
  1. **OFDb** (`ofdb`) — German film database (XML).
  2. **AniDB** (`anidb`) — Canonical anime database (XML, strict rate-limiting).
  3. **MyAnimeList** (`mal`) — Anime movies & series (MAL API v2 JSON with keyless Jikan v4 fallback).
  4. **MdbList** (`mdblist`) — Multi-source critic/audience rating aggregator (IMDb, TMDb, Trakt, RT, Metacritic, Letterboxd).
  5. **MPDB.tv** (`mpdb`) — French/European movie metadata & artwork (JSON).
- **Group B — Beyond tinyMediaManager (4 keyless high-value providers):**
  6. **TVMaze** (`tvmaze`) — Keyless TV show metadata, cast, schedules, and IMDb/TVDb lookup (JSON).
  7. **AniList** (`anilist`) — Keyless GraphQL anime metadata, Romaji/English/Native titles, high-res covers/banners, and MAL cross-linking (JSON).
  8. **Apple iTunes Search** (`itunes`) — Keyless multi-domain Movies, TV Shows, and Music (`IMetadataScraper` + `IMusicScraper`) with HD artwork scaling (JSON).
  9. **Deezer** (`deezer`) — Keyless Music Artists, Albums, tracklists, durations, and HD covers (`IMusicScraper`, JSON).

---

## 2. Architecture & Data Flow

```text
+-------------------------------------------------------------------------------+
|                     EXTENDED SCRAPER CORE ARCHITECTURE                        |
|                                                                               |
|  [Callers: MetaScraper / tfm-cli scrape --provider <id> / Qt Adapter]         |
|         │                                                                     |
|         ▼                                                                     |
|  [ScraperRegistry]  (24 Providers indexed by ScraperId)                       |
|    ├── Existing (15): tmdb, tvdb, omdb, imdb, rt, trakt, nextepisode,         |
|    │                  wikipedia, wikidata, fanart, musicbrainz, discogs,      |
|    │                  lastfm, theaudiodb, opensubtitles                       |
|    ├── Group A (5 tMM parity): ofdb, anidb, mal, mdblist, mpdb                |
|    └── Group B (4 beyond tMM): tvmaze, anilist, itunes, deezer                |
|         │                                                                     |
|         ▼                                                                     |
|  [Shared Core Infrastructure (Pure C++17, Zero Qt, Zero std::regex)]          |
|    • IHttpClient (HttpClient / MockHttpClient in tests)                       |
|    • RateLimiter (per-provider token bucket; strict 0.5 req/s for AniDB)      |
|    • ResponseCache (bounded TTL cache to protect upstream quotas)             |
|    • JsonLite (bounded depth/size) & XmlLite (<= 4 MiB, depth <= 32, no DTD)  |
+-------------------------------------------------------------------------------+
```

```mermaid
flowchart TD
    CALL["MetaScraper / tfm-cli / Qt Adapter"] --> REG["ScraperRegistry (24 Providers)"]

    subgraph GroupA["Group A: tMM Parity (5)"]
        OFDB["OfdbScraper (XML)"]
        ANIDB["AniDbScraper (XML)"]
        MAL["MalScraper (JSON: MAL v2 / Jikan)"]
        MDB["MdbListScraper (JSON Ratings)"]
        MPDB["MpdbScraper (JSON + Art)"]
    end

    subgraph GroupB["Group B: Beyond tMM (4 Keyless)"]
        TVM["TvMazeScraper (JSON TV)"]
        ANIL["AniListScraper (GraphQL JSON)"]
        ITUN["ItunesScraper (JSON Movie/TV/Music)"]
        DEEZ["DeezerScraper (JSON Music)"]
    end

    REG --> GroupA
    REG --> GroupB

    GroupA --> INFRA["RateLimiter + ResponseCache + IHttpClient"]
    GroupB --> INFRA
    INFRA --> PARSE["JsonLite / XmlLite (Zero std::regex)"]
```

---

## 3. Provider Specification Matrix

| Slug | Class | SPI Interfaces | Media Types | Auth | Wire Format | Default Base URL | Key Differentiator |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `ofdb` | `OfdbScraper` | `IMetadataScraper` | Movies | None | XML (`XmlLite`) | `https://www.ofdb.de` (gateway/override) | German titles, synopses, FSK, IMDb cross-links |
| `anidb` | `AniDbScraper` | `IMetadataScraper` | Anime Movies, TV | `apiKey` (`client` name) | XML (`XmlLite`) | `http://api.anidb.net:9001` | Canonical `aid`, Japanese/English titles, permanent ratings |
| `mal` | `MalScraper` | `IMetadataScraper` | Anime Movies, TV | Optional `X-MAL-CLIENT-ID` | JSON (`JsonLite`) | `https://api.myanimelist.net/v2` (or `https://api.jikan.moe/v4` when keyless) | Official MAL v2 + keyless Jikan v4 fallback |
| `mdblist` | `MdbListScraper` | `IMetadataScraper` | Movies, TV | `apiKey` | JSON (`JsonLite`) | `https://mdblist.com/api` | Aggregated ratings: IMDb, TMDb, Trakt, RT, Metacritic, Letterboxd |
| `mpdb` | `MpdbScraper` | `IMetadataScraper`, `IArtworkScraper` | Movies | `apiKey` | JSON (`JsonLite`) | `https://mpdb.tv/api/v1` | French/European metadata & posters/fanart |
| `tvmaze` | `TvMazeScraper` | `IMetadataScraper` | TV Shows | **Keyless** | JSON (`JsonLite`) | `https://api.tvmaze.com` | Zero-auth TV search, cast, status, IMDb/TVDb lookup |
| `anilist` | `AniListScraper` | `IMetadataScraper`, `IArtworkScraper` | Anime Movies, TV | **Keyless** | GraphQL JSON (`POST`) | `https://graphql.anilist.co` | Zero-auth anime metadata, HD cover/banner, `idMal` link |
| `itunes` | `ItunesScraper` | `IMetadataScraper`, `IMusicScraper` | Movies, TV, Music | **Keyless** | JSON (`JsonLite`) | `https://itunes.apple.com` | Zero-auth cross-domain Movie/TV/Music + 1200px artwork |
| `deezer` | `DeezerScraper` | `IMusicScraper` | Artists, Albums, Songs | **Keyless** | JSON (`JsonLite`) | `https://api.deezer.com` | Zero-auth HD album covers, tracklists, durations, genres |

---

## 4. Detailed Implementation Steps

### Step 1 — Additive `ExternalProvider` Enum & Slug Mapping (`libs/MediaCore/MediaValueObjects.{h,cpp}`)
- Append new provider enum values **after** `Custom` (preserving existing integer ordinals `0..6` for 100% SQLite/snapshot backward compatibility):
  - `Ofdb`, `AniDb`, `Mal`, `MdbList`, `Mpdb`, `TvMaze`, `AniList`, `Itunes`, `Deezer`.
- Update `providerSlug()` and `parseProvider()` (both `noexcept`, zero-heap, `STR37-C` compliant) so NFO `<uniqueid type="anidb">`, `<uniqueid type="mal">`, `<uniqueid type="tvmaze">`, etc. round-trip cleanly with zero changes to `NfoCodec`.
- Verify: `providerSlug()` / `parseProvider()` round-trip for all 16 providers under `ZeroHeapGuard`.

### Step 2 — Group A Scrapers (`libs/ScraperCore/`)
Implement co-located `.h`/`.cpp` pairs adhering to all safety invariants (`[[nodiscard]]`, `{}` initialization, `< 30`-char function names, strict IWYU `<cstdint>`, explicit `static_cast`, zero `std::regex`):
1. **`OfdbScraper.{h,cpp}`:**
   - `search()`: `GET <base>/ofdbgw/search/<encodedTitle>` -> parses `<ofdbgw><resultat><eintrag>` (`id`, `titel`, `titel_orig`, `jahr`, `bild`).
   - `fetchMovie()`: `GET <base>/ofdbgw/movie/<id>` -> parses `<ofdbgw><resultat>` (`titel`, `alternativ`, `jahr`, `beschreibung`, `bewertung/note`, `genre/titel`, `regie/person/name`, `besetzung/person`, `imdbid`, `bild`).
   - `fetchTvShow()`: returns `ScraperError::NotFound` (OFDb is movie-focused).
2. **`AniDbScraper.{h,cpp}`:**
   - Requires `config_.apiKey` (AniDB client identifier; returns `ScraperError::InvalidConfig` if empty).
   - `search()`: queries `<base>/search?q=<title>` (title-list/search endpoint) -> parses `<anime aid="..."><title>...</title><year>...</year></anime>`.
   - `fetchMovie()` / `fetchTvShow()`: `GET <base>/httpapi?request=anime&client=<key>&clientver=1&protover=1&aid=<id>` -> parses `<anime>` (`<titles>`, `<startdate>`, `<description>`, `<ratings><permanent count="...">`, `<tags><tag><name>`, `<picture>`).
   - Respects `RateLimiter` and `ResponseCache` on every call; maps `<error code="500">` (AniDB banned) to `ScraperError::RateLimited`.
3. **`MalScraper.{h,cpp}`:**
   - Dual-mode: when `config_.apiKey` is non-empty, uses official MAL API v2 (`<base>/anime?q=...`, header `X-MAL-CLIENT-ID: <key>`); when `config_.apiKey` is empty, automatically switches to keyless Jikan v4 (`https://api.jikan.moe/v4/anime?q=...` and `/anime/<id>`).
   - Parses `data[]` search entries and single anime objects (`mal_id`/`id`, `title`, `title_english`/`alternative_titles.en`, `synopsis`, `score`/`mean`, `scored_by`/`num_scoring_users`, `genres`, `year`/`start_date`, `images.jpg.large_image_url`/`main_picture.large`, `status`).
4. **`MdbListScraper.{h,cpp}`:**
   - Requires `config_.apiKey` (returns `ScraperError::InvalidConfig` if empty).
   - `search()`: `GET <base>/?apikey=<key>&s=<query>&m=movie|show` -> parses `search[]` (`title`, `year`, `imdbid`, `tmdbid`, `score`).
   - `fetchMovie()` / `fetchTvShow()`: `GET <base>/?apikey=<key>&i=<id>` (or `&tm=<id>` for TMDb) -> parses `title`, `year`, `description`, `runtime`, `genres`, `poster`, `imdbid`, `tmdbid`, `tvdbid`, `traktid`, and `ratings[]` array normalizing each source (`imdb`, `tmdb`, `trakt`, `tomatoes`, `tomatoesaudience`, `metacritic`, `letterboxd`, `rogerebert`) from `0..100` or `0..5` to `[0.0, 10.0]` via `RatingScore::create()`.
5. **`MpdbScraper.{h,cpp}`:**
   - Implements `IMetadataScraper` + `IArtworkScraper`; requires `config_.apiKey`.
   - `search()`: `GET <base>/search?apikey=<key>&q=<title>` -> parses `movies[]`.
   - `fetchMovie()`: `GET <base>/movie/<id>?apikey=<key>` -> parses French title, original title, synopsis, year, runtime, rating, genres, directors, cast, posters/fanart, and IMDb/TMDb cross-links.
   - `fetchArtwork()` / `fetchArtworkCandidates()`: extracts poster/fanart URLs with dimensions & language `"fr"`.

### Step 3 — Group B Keyless Scrapers Beyond tinyMediaManager (`libs/ScraperCore/`)
6. **`TvMazeScraper.{h,cpp}`:**
   - Keyless `IMetadataScraper` (TV-focused; `fetchMovie()` returns `ScraperError::NotFound`).
   - `search()`: `GET <base>/search/shows?q=<title>` -> parses `[{score, show: {id, name, premiered, summary, image, externals}}]`, stripping HTML `<p>`/`<b>` tags safely without `std::regex`.
   - `fetchTvShow()`: supports `TvMaze` numeric ID (`/shows/<id>?embed=cast`) OR direct `Imdb`/`Tvdb` lookup (`/lookup/shows?imdb=...` / `?thetvdb=...`). Populates genres, status, rating, cast (`_embedded.cast`), poster, and `externals` (`imdb`, `thetvdb`).
7. **`AniListScraper.{h,cpp}`:**
   - Keyless `IMetadataScraper` + `IArtworkScraper` using `http_.post(url, graphqlJsonBody, headers)`.
   - `search()`: GraphQL `Page(perPage: 10) { media(search: $q, type: ANIME) { id idMal title { romaji english native } startDate { year } description coverImage { large } averageScore } }`.
   - `fetchMovie()` / `fetchTvShow()`: GraphQL `Media(id: $id, type: ANIME)` -> populates titles, synopsis, `averageScore / 10.0f` rating, genres, tags, `idMal` cross-link, poster (`coverImage.extraLarge`), and fanart (`bannerImage`).
8. **`ItunesScraper.{h,cpp}`:**
   - Keyless `IMetadataScraper` + `IMusicScraper`.
   - `search()`: `GET <base>/search?term=<q>&media=movie|tvShow&limit=10`.
   - `fetchMovie()` / `fetchTvShow()`: `GET <base>/lookup?id=<trackId|collectionId>`.
   - `searchMusic()` / `fetchArtist()` / `fetchAlbum()` / `fetchSong()`: `GET <base>/search?term=<q>&media=music&entity=musicArtist|album|song` and `/lookup?id=<id>&entity=song` (populates album tracklist, duration, genre, release year, and upscaled `1200x1200bb.jpg` artwork).
9. **`DeezerScraper.{h,cpp}`:**
   - Keyless `IMusicScraper`.
   - `searchMusic()`: `GET <base>/search/artist|album|track?q=<q>`.
   - `fetchArtist()`: `GET <base>/artist/<id>` (`name`, `picture_xl`).
   - `fetchAlbum()`: `GET <base>/album/<id>` (`title`, `artist.name`, `release_date`, `genres.data[]`, `cover_xl`, `tracks.data[]` with `track_position` and `duration`).
   - `fetchSong()`: `GET <base>/track/<id>` (`title`, `artist.name`, `album.title`, `duration`, `track_position`).

### Step 4 — Build, Registry, CLI & Documentation Wiring
- **`libs/ScraperCore/CMakeLists.txt`:** add all 9 new `.h`/`.cpp` pairs to `ScraperCore`.
- **`libs/ScraperCore/ScraperRegistry.{h,cpp}`:** add optional static helper `ScraperRegistry::registerDefaults(IHttpClient&, RateLimiter*, ResponseCache*)` (or register in `CliApp::runScrape()`) so `tfm-cli scrape --provider <slug>` can invoke all 24 providers seamlessly, including the new keyless ones (`tvmaze`, `anilist`, `itunes`, `deezer`, `mal` via Jikan, `ofdb`) and key-authenticated ones (`anidb`, `mdblist`, `mpdb`).
- **`docs/tinymediamanager_gap_analysis.md`:** update Section 2.4 (`Additional Metadata Scrapers`) to record all 9 newly added providers.

---

## 5. Edge-Case, Fault-Injection & Regression Test Matrix

All tests run deterministically offline via `MockHttpClient` fixtures (zero live network I/O):

| Test Suite | Coverage |
| :--- | :--- |
| `tests/ScraperCoreTests/TestAdditionalScrapers.cpp` (new) | **Group A (5 providers):** happy-path search & fetch for `OfdbScraper`, `AniDbScraper`, `MalScraper` (both MAL v2 with API key and keyless Jikan v4 fallback), `MdbListScraper` (multi-source rating normalization from `0..100`, `0..5`, and `0..10` + all cross-IDs), and `MpdbScraper` (metadata + artwork).<br>**Group B (4 providers):** happy-path search & fetch for `TvMazeScraper` (search, IMDb/TVDb lookup, HTML tag stripping, cast), `AniListScraper` (GraphQL POST search/fetch + artwork + `idMal` cross-link), `ItunesScraper` (Movie, TvShow, Artist, Album tracklist, Song + artwork URL scaling), and `DeezerScraper` (Artist, Album tracklist, Song).<br>**Fault-Injection & Boundary Cases:** missing API key -> `InvalidConfig` (`AniDb`, `MdbList`, `Mpdb`); HTTP `401`/`403` -> `Unauthorized`; HTTP `404` -> `NotFound`; HTTP `429` + AniDB `<error code="500">` -> `RateLimited`; HTTP `500` / transport error -> `NetworkError`; malformed JSON/XML & XML DTD (`<!DOCTYPE`) -> `ParseError`; empty search results; `ResponseCache` hit avoids duplicate HTTP calls; `RateLimiter` throttling. |
| [TestMediaValueObjects.cpp](../tests/MediaCoreTests/TestMediaValueObjects.cpp) | `providerSlug()` / `parseProvider()` round-trip for all 16 `ExternalProvider` values under `ZeroHeapGuard` (CERT `ERR55-CPP` + `STR37-C`). |
| [TestCliApp.cpp](../tests/CliTuiTests/TestCliApp.cpp) | `tfm-cli scrape --provider tvmaze|mal|anilist|mdblist|ofdb|anidb|mpdb|itunes|deezer` resolves cleanly from registry. |
| **Full Verification Gate** | Zero-warning RelWithDebInfo build, full CTest suite (100% pass), `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`. |
