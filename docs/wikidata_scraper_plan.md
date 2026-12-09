# Wikidata Knowledge-Graph Scraper — Implementation Plan

> Parent roadmap: [implementation_plan.md](implementation_plan.md) | Enhancements: [future_features.md](future_features.md)

## 1. Objective

Add a zero-API-key, multilingual **`WikidataScraper`** to `libs/ScraperCore` implementing both `IMetadataScraper` (Movies, TV Shows) and `IMusicScraper` (Artists, Albums, Songs) using Wikidata's official MediaWiki Action JSON API (`wbsearchentities` and `wbgetentities`).

Unlike plain-text encyclopedic summaries (`WikipediaScraper`), Wikidata exposes structured claims (`P`-properties), enabling `tinyFileManager` to:
1. Extract structured **release years**, **runtimes**, **original titles**, **directors**, **genres**, **performers**, and **Wikimedia Commons artwork** without fragile HTML or prose scraping.
2. Harvest canonical **cross-provider External IDs** (`IMDb`, `TMDb`, `TVDb`, `MusicBrainz`, `Discogs`) in a single lookup, allowing `MetaScraper` to chain-enrich results across other providers automatically.
3. Operate with **zero API key**, full `LanguageCode` localization (`en`, `el`, `de`, `fr`, etc. with `en` fallback), strict rate limiting, caching, and offline testability over `MockHttpClient`.

---

## 2. Architecture

### ASCII Diagram: Wikidata Scraper Request & Enrichment Pipeline

```text
+-------------------------------------------------------------------------------+
|                    WIKIDATA SCRAPER PIPELINE (libs/ScraperCore)               |
|                                                                               |
|  ScraperQuery (title, year, lang, mediaKind)                                  |
|       |                                                                       |
|       v                                                                       |
|  [1. Search: wbsearchentities]                                                |
|       GET /w/api.php?action=wbsearchentities&search=<enc>&language=<lang>     |
|       -> Parses search[] (id="Q83495", label, description)                    |
|       -> Computes MatchScore, returns ranked SearchResult[]                   |
|                                                                               |
|  [2. Entity Fetch: wbgetentities]                                             |
|       Validate Q-ID (strict ^Q[0-9]{1,12}$, zero std::regex)                  |
|       GET /w/api.php?action=wbgetentities&ids=<QID>&languages=<lang>|en       |
|                      &props=labels|descriptions|claims                        |
|       -> Extracts labels, descriptions, dates (P577/P580), runtime (P2047),   |
|          original title (P1476), artwork (P18/P3383), and External IDs        |
|          (P345 IMDb, P4947/P4983 TMDb, P4835 TVDb, P434/P436 MB, P1953/54)    |
|                                                                               |
|  [3. Batched Label Resolution (1 Cached Call, Capped <= 25 Q-IDs)]            |
|       Collect referenced Q-IDs from P57 (director), P136 (genre), P175 (art)  |
|       GET /w/api.php?action=wbgetentities&ids=Q1|Q2|...&props=labels          |
|       -> Hydrates Movie::directors, genres, Album::artistName, etc.           |
|                                                                               |
|  All calls pass through: fetchCachedGet() -> RateLimiter -> ResponseCache     |
|                          -> IHttpClient (MockHttpClient in offline tests)     |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Property Extraction & Cross-Linking

```mermaid
flowchart TD
    QID["Validated Wikidata Q-ID (e.g. Q83495)"] --> GET["wbgetentities (labels, descriptions, claims)"]
    GET --> CORE["Title, Description, Original Title (P1476)"]
    GET --> TIME["ReleaseYear (P577 / P580) & Runtime (P2047)"]
    GET --> IDS["External IDs: P345 IMDb, P4947/P4983 TMDb, P4835 TVDb, P434/P436 MB, P1953/P1954 Discogs"]
    GET --> ART["Wikimedia Commons Artwork (P3383 Poster / P18 Image)"]
    GET --> REFS["Referenced Q-IDs: P57 Director, P136 Genre, P175 Performer"]
    REFS --> BATCH["Single Batched wbgetentities (<= 25 Q-IDs, props=labels)"]
    CORE & TIME & IDS & ART & BATCH --> ENTITY["Hydrated Movie / TvShow / Artist / Album / Song"]
```

---

## 3. Wikidata Property Mapping Table

| Wikidata Property | Meaning | Target `MediaCore` Field | Notes |
| :--- | :--- | :--- | :--- |
| `labels.<lang>` (fallback `en`) | Entity name | `Movie::title`, `TvShow::title`, `Artist::name`, `Album::title`, `Song::title` | Localized via `LanguageCode` |
| `descriptions.<lang>` | Short summary | `Movie::tagline` / `plot`, `TvShow::plot`, `Artist::biography`, `Album::review` | Localized via `LanguageCode` |
| `P1476` | Official title (`monolingualtext`) | `Movie::originalTitle`, `TvShow::originalTitle` | Extracted from `datavalue.value.text` |
| `P577` / `P580` | Publication date / Start time (`time`) | `ReleaseYear` | Parses `+YYYY-...` safely without regex |
| `P2047` | Duration (`quantity`) | `Movie::runtime`, `Song::durationSec` | Converts minutes (`Q7727`) / seconds (`Q11574`) |
| `P3383` / `P18` | Film poster / Image (`string`) | `ArtworkRef` (`Poster`) | Maps to `https://commons.wikimedia.org/wiki/Special:FilePath/<enc>` |
| `P57` | Director (`wikibase-entityid`) | `Movie::directors` | Resolved via batched label fetch |
| `P136` | Genre (`wikibase-entityid`) | `genres` | Resolved via batched label fetch |
| `P175` | Performer (`wikibase-entityid`) | `Album::artistName`, `Song::artistName` | Resolved via batched label fetch |
| `P345` | IMDb ID | `ExternalId{id, ImDb}` | Enables cross-provider chaining |
| `P4947` / `P4983` | TMDb movie / TV ID | `ExternalId{id, Tmdb}` | Enables cross-provider chaining |
| `P4835` | TheTVDB ID | `ExternalId{id, Tvdb}` | Enables cross-provider chaining |
| `P434` / `P436` / `P4404` | MusicBrainz artist / release-group / recording | `ExternalId{id, MusicBrainz}` | Music cross-linking |
| `P1953` / `P1954` | Discogs artist / master ID | `ExternalId{id, Discogs}` | Music cross-linking |

---

## 4. Deliverables & Exact File List

| Step | Production Files | Companion Tests |
| :--- | :--- | :--- |
| **1** | `libs/ScraperCore/WikidataScraper.{h,cpp}`, `libs/ScraperCore/CMakeLists.txt` | `tests/ScraperCoreTests/TestWikidataScraper.cpp`, `tests/ScraperCoreTests/CMakeLists.txt` |
| **2** | `apps/cli/CliApp.cpp` (register `"wikidata"` in `runScrape` provider lookup) | `tests/CliTuiTests/TestCliApp.cpp` |
| **3** | `docs/future_features.md` (mark Section 8 complete) | Full CTest + static compliance scripts |

---

## 5. Step-by-Step Implementation Plan (Verifiable Goals)

### Step 1 — Implement `WikidataScraper` (`libs/ScraperCore`, Zero Qt)
- **`WikidataScraper.{h,cpp}`:**
  - Inherits `IMetadataScraper` and `IMusicScraper`; `id()` returns `"wikidata"`; `displayName()` returns `"Wikidata"`; `capabilities()` sets `metadata = true`, `music = true`, `artwork = true`.
  - **Strict Q-ID validation (`isValidQid`):** Accepts only `'Q'`/`'q'` followed by 1..12 ASCII digits (zero `std::regex`, prevents URL injection). Rejects invalid IDs with `ScraperError::NotFound`.
  - **Search (`search` / `searchMusic`):** Calls `wbsearchentities` with `language` + `uselang`, parses `search[]` via `JsonLite`, extracts `id`, `label`, `description`, optional year from `description`, computes `MatchScore`, returns `SearchResult[]`.
  - **Entity fetch (`fetchMovie`, `fetchTvShow`, `fetchArtist`, `fetchAlbum`, `fetchSong`):**
    1. Calls `wbgetentities` (`props=labels|descriptions|claims`, `languages=<lang>|en`) via `fetchCachedGet` with `User-Agent: tinyFileManager/1.0`.
    2. Extracts localized label/description, `P1476` original title, `P577`/`P580` year, `P2047` duration, `P3383`/`P18` Wikimedia Commons artwork URLs, and all cross-provider External IDs (`P345`, `P4947`, `P4983`, `P4835`, `P434`, `P436`, `P4404`, `P1953`, `P1954`).
    3. Collects up to `kMaxBatchQids = 25U` unique referenced Q-IDs (`P57`, `P136`, `P175`) and resolves their localized labels in **one** batched `wbgetentities?props=labels` request (gracefully degrades if batch call fails).
- **Verify:** `TestWikidataScraper` (over `MockHttpClient`) verifies:
  - `search` & `searchMusic` ranking and caching
  - `fetchMovie` extracting title, originalTitle, year, runtime, director, genre, Wikimedia poster URL, and IMDb/TMDb external IDs
  - `fetchTvShow` extracting TVDb/TMDb TV IDs and start year (`P580`)
  - `fetchArtist`, `fetchAlbum`, `fetchSong` extracting MusicBrainz/Discogs IDs and performer labels
  - Negative/MC/DC cases: invalid Q-ID (`../etc`, `Q`, `Q123456789012345`), malformed JSON, HTTP 429 rate-limit handling, missing claims, and `MetaScraper` merge integration.

### Step 2 — CLI Integration (`apps/cli`)
- Wire `"wikidata"` in `CliApp::runScrape()` so `tfm-cli scrape --title "The Matrix" --provider wikidata --json` works out of the box (and include `WikidataScraper` in `--provider meta`).
- **Verify:** `TestCliApp` verifies `tfm-cli scrape --provider wikidata` over `MockHttpClient`.

### Step 3 — Full Verification Gate & Docs
- Mark Section 8 in [future_features.md](future_features.md) as *Done*.
- Run full CTest suite (`scripts/Build.ps1 -Config RelWithDebInfo -RunTests`) + `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.

---

## 6. Key Safety & Compliance Guardrails

- **Zero `std::regex`:** All Q-ID validation, `+YYYY-MM-DD` date parsing, and numeric duration parsing use hand-written bounded ASCII loops.
- **No Unbounded Fan-Out:** Batched label resolution is hard-capped at `25` Q-IDs and runs as a single HTTP request (never N+1 per-claim requests).
- **Zero Qt in Tier 1:** `WikidataScraper` lives in `libs/ScraperCore` (`enforce_zero_qt`).
- **Wikimedia API Etiquette:** Always sends an identifying `User-Agent` header and routes through `RateLimiter` and `ResponseCache`.
