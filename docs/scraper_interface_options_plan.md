# Implementation Plan: `IScraperProvider::configSchema() = 0` & `ScrapeOptions` Refactor (*Implemented*)

> Parent plan: [scraper_settings_plan.md](scraper_settings_plan.md) | Related: [module_configs_scrape_settings_plan.md](module_configs_scrape_settings_plan.md)

Clean-slate design and execution plan for **Item 2 of Section 8** in [scraper_settings_plan.md](scraper_settings_plan.md):
1. Make `IScraperProvider::configSchema()` pure virtual (`= 0`) across all 32 built-in providers and test fakes.
2. Remove bare `LanguageCode lang` from `IMetadataScraper`, `IMusicScraper`, `IArtworkScraper`, `ITrailerScraper`, `ScraperQuery`, and `ScraperConfig`, replacing them with unified `ScrapeOptions`.
3. Bridge `ScrapeSettings` (Tier 1 `MediaCore`) -> `ScrapeOptions` + `MetadataMerge` cleanly without violating layer boundaries.

> **Design premise:** Early development — no overload duplication, no backward-compatibility shims, and no legacy `LanguageCode` wrappers. All interfaces, providers, coordinators, and tests update in lockstep.

---

## 1. Current State & Exact Blast Radius

### 1.1 Interface & Type Gaps

| File | Current State | Target State |
| :--- | :--- | :--- |
| [IScraper.h](../libs/ScraperCore/IScraper.h#L35-L37) | `configSchema()` defaults to `return {};` | Pure virtual `= 0` |
| [IScraper.h](../libs/ScraperCore/IScraper.h#L60-L225) | 11 `fetch*()` methods take bare `LanguageCode lang` | Accept `const ScrapeOptions& opts` |
| [IScraper.h](../libs/ScraperCore/IScraper.h#L186-L194) | `ISubtitleScraper::searchByQuery` writes `legacy.language` | Write `legacy.options.language` |
| [ScraperTypes.h](../libs/ScraperCore/ScraperTypes.h#L62) | `ScraperConfig::language` duplicates runtime options | Remove `language` from `ScraperConfig` |
| [ScraperTypes.h](../libs/ScraperCore/ScraperTypes.h#L125) | `ScraperQuery::language` is bare `LanguageCode` | Replace with `ScrapeOptions options{};` |
| [MetadataMerge.h](../libs/ScraperCore/MetadataMerge.h) | Uses `ScrapeFieldMask` (29 bools) + `OverwriteMode` | Keep canonical; add `ScrapeOptions` helper bridge |

### 1.2 Provider Coverage (32 Built-In Providers)

- **Already override `configSchema()` (8):** `AniDbScraper`, `FanartScraper`, `ImdbScraper`, `MpdbScraper`, `OpenSubtitlesScraper`, `TmdbScraper`, `TraktScraper`, `TvdbScraper`.
- **Missing explicit `configSchema()` override (24):**
  - Metadata (10): `AniListScraper`, `ItunesScraper`, `MalScraper`, `MdbListScraper`, `NextEpisodeScraper`, `OfdbScraper`, `OmdbScraper`, `RottenTomatoesScraper`, `TvMazeScraper`, `WikidataScraper`, `WikipediaScraper` (11 total).
  - Music (4): `DeezerScraper`, `DiscogsScraper`, `LastFmScraper`, `MusicBrainzScraper`, `TheAudioDbScraper` (5 total).
  - Artwork (0 additional — `Fanart`, `Mpdb`, `Tvdb` already done; `AniList`, `TheAudioDb` covered above).
  - Subtitles (6): `BsPlayerScraper`, `GestdownScraper`, `JimakuScraper`, `PodnapisiScraper`, `SubdlScraper`, `SubSourceScraper`, `YifySubtitlesScraper` (7 total).
  - Trailers (1): `HdTrailersScraper`.
  - Total = `8 + (11 + 5 + 7 + 1) = 32`.

### 1.3 Coordinator, Tier 2/3 & Test Callers

- **Coordinators (`libs/ScraperCore`):** `MetaScraper.{h,cpp}`, `ScrapeMatchSession.{h,cpp}`, `ArtworkDownloader.cpp`.
- **Tier 2 (`libs/FileManagerQt`):** `FileManagerController.h`, `FileManagerControllerScrape.cpp`, `FileManagerControllerSets.cpp`.
- **Tier 3 (`apps/`):** `apps/gui-qt/EpisodeOrderDialog.cpp`, `apps/gui-qt/MainWindowPages.cpp`, `apps/tui/TuiApp.cpp`.
- **Tests (`tests/`):**
  - `ScraperCoreTests`: `TestAdditionalScrapers.cpp`, `TestArtworkDownloader.cpp`, `TestMetaScraper.cpp`, `TestMusicScrapers.cpp`, `TestProviders.cpp`, `TestScrapeMatch.cpp` (`FakeMetaProvider`, `FakeMusicProvider`), `TestScraperConfig.cpp`, `TestWikidataScraper.cpp`.
  - `CliTuiTests`: `TestTuiApp.cpp`, `TestTuiParity.cpp`.
  - `FileManagerQtTests`: `TestQtHelpers.h`, `TestController.cpp`.

---

## 2. Target Architecture

### ASCII Diagram: Unified `ScrapeOptions` Flow

```
+-------------------------------------------------------------------------------+
|  Tier 1: MediaCore                                                            |
|    MoviesConfig / TvShowsConfig / MusicConfig                                 |
|      +-- scrape: ScrapeSettings (language, certCountry, releaseDateCountry,   |
|                  overwritePolicy, enabledFields[])                            |
+-------------------------------------------------------------------------------+
                                       |
                                       v (Tier 2: FileManagerControllerScrape)
+-------------------------------------------------------------------------------+
|  buildScrapeOpts(const ScrapeSettings&) -> tfm::scraper::ScrapeOptions        |
|  toMergeMask(const std::vector<std::string>&) -> ScrapeFieldMask              |
|  toOverwriteMode(ScrapeOverwritePolicy) -> OverwriteMode                      |
+-------------------------------------------------------------------------------+
                                       |
                                       v
+-------------------------------------------------------------------------------+
|  Tier 1: ScraperCore                                                          |
|    IScraperProvider::configSchema() = 0   (all 32 providers + test fakes)     |
|    ScraperConfig: providerId, apiKey, baseUrl, timeoutMs, options{}           |
|    ScraperQuery:  title, year, externalId, options: ScrapeOptions, mediaKind  |
|    IMetadataScraper / IMusicScraper / IArtworkScraper / ITrailerScraper:      |
|      all fetch*() take (const ExternalId&, ..., const ScrapeOptions&, out)    |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Refactor Dependency Flow

```mermaid
flowchart TD
    SS["MediaCore::ScrapeSettings"] --> AD["Tier 2 Adapter<br/>buildScrapeOpts()"]
    AD --> OPT["ScraperCore::ScrapeOptions<br/>language, certCountry,<br/>releaseDateCountry, fieldMask"]
    OPT --> Q["ScraperQuery.options"]
    OPT --> IF["IMetadata / IMusic /<br/>IArtwork / ITrailer fetch*()"]
    OPT --> MS["MetaScraper &amp;<br/>ScrapeMatchSession"]
    SCH["IScraperProvider::configSchema() = 0"] --> P32["All 32 Providers + Fakes"]
```

---

## 3. Exact Design Decisions

1. **Zero-heap `ScrapeOptions` helpers (`libs/ScraperCore/ScraperTypes.h`):**
   - Keep `ScrapeOptions` fields: `language`, `certificationCountry`, `releaseDateCountry`, `fieldMask`.
   - Add inline `noexcept` helper `ScrapeOptions::withLanguage(LanguageCode lang)` (constructs default `ScrapeOptions` with `language = lang` — keeps test call sites readable and one-line).
2. **Avoid duplicating `ScrapeFieldMask`:**
   - Reuse existing `ScrapeFieldMask` (29 bool flags) and `OverwriteMode` in [MetadataMerge.h](../libs/ScraperCore/MetadataMerge.h).
   - Map `ScrapeSettings::enabledFields` directly via `ScrapeFieldMask::setByKey()` inside Tier 2 (empty `enabledFields` -> `ScrapeFieldMask::all()`).
   - Add `MetadataMerge::toOverwriteMode` semantics in Tier 2: `KeepExisting` -> `FillEmptyOnly`; `OverwriteSelected` / `ForceOverwrite` -> `OverwriteAll` (with `ForceOverwrite` using `ScrapeFieldMask::all()`).
3. **Remove `ScraperConfig::language`:**
   - Language is strictly per-request runtime state in `ScrapeOptions`.
   - Check any provider reading `config.language` during `configure()` and move it to read `opts.language` on the request path.
4. **Providers returning empty schema:**
   - The 24 providers without provider-specific options implement an inline override in their header:
     ```cpp
     /// @copydoc IScraperProvider::configSchema
     [[nodiscard]] std::vector<ScraperOptionDef> configSchema() const override { return {}; }
     ```
   - Keeps diff minimal without 24 extra `.cpp` stubs.
5. **Respect `certificationCountry` / `releaseDateCountry` where already supported:**
   - `TmdbScraper` and `ImdbScraper` can immediately read `opts.certificationCountry` / `opts.releaseDateCountry` (falling back to existing provider config/default when empty). Other providers simply read `opts.language`.

---

## 4. Verifiable Execution Steps (`Step -> verify`)

1. **Update core SPI & types (`IScraper.h`, `ScraperTypes.h`)**
   - Make `IScraperProvider::configSchema() = 0`.
   - Remove `ScraperConfig::language`; replace `ScraperQuery::language` with `ScrapeOptions options{};`.
   - Update all 11 `fetch*()` signatures across `IMetadataScraper`, `IMusicScraper`, `IArtworkScraper`, `ITrailerScraper` to accept `const ScrapeOptions& opts`.
   - Update `ISubtitleScraper::searchByQuery` default adapter to set `legacy.options.language`.
   - Add `ScrapeOptions::withLanguage(LanguageCode)` convenience factory.
   - *Verify:* header syntax is clean, zero Qt includes, explicit `<cstdint>`/`std::`.

2. **Add `configSchema()` overrides & update all 32 providers (`libs/ScraperCore`)**
   - Add inline `configSchema() const override { return {}; }` to the 24 remaining provider headers.
   - Update every provider's `search*()` / `fetch*()` declarations and definitions from `LanguageCode lang` to `const ScrapeOptions& opts` (reading `opts.language`, plus `opts.certificationCountry` / `opts.releaseDateCountry` in `TmdbScraper` / `ImdbScraper`).
   - Remove any remaining `config.language` reads inside `configure()`.
   - *Verify:* `ScraperCore` compiles cleanly with `-Wall -Wextra -pedantic -Werror` / `/W4`.

3. **Update coordinators (`MetaScraper`, `ScrapeMatchSession`, `ArtworkDownloader`)**
   - Pass `const ScrapeOptions& opts` end-to-end instead of `LanguageCode`.
   - *Verify:* zero `LanguageCode` parameter drift between coordinators and SPI.

4. **Update Tier 2 & Tier 3 callers**
   - Add `buildScrapeOpts(const tfm::media::ScrapeSettings&)` helper in `FileManagerControllerScrape.cpp` (and map `ScrapeOverwritePolicy` -> `OverwriteMode` + `ScrapeFieldMask`).
   - Update `FileManagerController.h`, `FileManagerControllerScrape.cpp`, `FileManagerControllerSets.cpp`, `apps/gui-qt/EpisodeOrderDialog.cpp`, `apps/gui-qt/MainWindowPages.cpp`, and `apps/tui/TuiApp.cpp`.
   - *Verify:* full solution (`tfm-cli`, `tfm-tui`, `tfm-gui`) compiles cleanly with zero warnings.

5. **Update test fakes & expand regression tests**
   - Add `configSchema() const override { return {}; }` to all test fakes (`TestScrapeMatch.cpp`, `TestMetaScraper.cpp`, `TestTuiApp.cpp`, `TestTuiParity.cpp`, `TestQtHelpers.h`).
   - Update call sites across the 12 test files listed in Section 1.3 using `ScrapeOptions::withLanguage(...)` where only language varies.
   - Add targeted tests:
     1. `TmdbScraper` / `ImdbScraper` honor `opts.certificationCountry` and `opts.releaseDateCountry` in outbound URLs/filters via `RecordingHttpClient`.
     2. `ScraperQuery::options` propagates cleanly through `ISubtitleScraper::searchByQuery` and `MetaScraper`.
     3. MC/DC vectors for `KeepExisting` / `OverwriteSelected` / `ForceOverwrite` x `ScrapeFieldMask` via `buildScrapeOpts` / `MetadataMerge`.
   - *Verify:* full `ctest --test-dir build -C RelWithDebInfo --output-on-failure` passes 100%.

6. **Static compliance & doc sync**
   - Run `verify_iwyu_cstdint.py`, `verify_type_conversions.py`, `verify_function_lengths.py`, and `verify_relative_paths.py --strict`.
   - Update [scraper_settings_plan.md](scraper_settings_plan.md) Step 1, Step 3, and Section 8 Item 2 to *Implemented*.
   - *Verify:* zero compliance errors.

---

## 5. Out of Scope (Tracked Separately)

- `ScraperSettingsDialog` Common tab UI controls (`scraper_settings_plan.md` Section 8 Item 3).
- Per-field multi-provider routing (`scraper_settings_plan.md` Section 8 Item 4).
- TUI quick toggles (`scraper_settings_plan.md` Section 8 Item 5).
- Optional OS keychain `ISecretStore` (`scraper_settings_plan.md` Section 8 Item 6).
