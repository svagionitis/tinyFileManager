# Implementation Plan: Consolidate Duplicate Top-Level Fields in `ModuleConfigs.h` (*Implemented*)

> Parent plan: [scraper_settings_plan.md](scraper_settings_plan.md) | Related: [module_json_configs_plan.md](module_json_configs_plan.md)

Detailed, clean-slate plan to resolve **Item 1 of Section 8** in [scraper_settings_plan.md](scraper_settings_plan.md): replacing duplicate top-level scraper and subtitle fields in `MoviesConfig`, `TvShowsConfig`, and `MusicConfig` ([ModuleConfigs.h](../libs/MediaCore/ModuleConfigs.h)) with a single unified `ScrapeSettings` member (`"scrape"` JSON object).

> **Design premise:** Early development — no backward-compatibility shims, no legacy flat-key fallbacks, and no migration paths. Existing structs, JSON schemas, and callers are refactored in lockstep.

---

## 1. Current State & Exact Blast Radius

### 1.1 Current Gap in `libs/MediaCore/ModuleConfigs.h`

- `ScrapeSettings` exists but omits provider selection, `enabledFields`, and subtitle fields.
- `MoviesConfig`, `TvShowsConfig`, and `MusicConfig` do **not** contain a `ScrapeSettings scrape{};` member.
- Legacy top-level fields remain duplicated across structs and flat JSON keys in [ModuleConfigs.cpp](../libs/MediaCore/ModuleConfigs.cpp):
  - `MoviesConfig`: `preferredScraper`, `fallbackScrapers`, `artworkScrapers`, `subtitleScrapers`, `subtitleLanguages`, `autoDownloadSubtitles`
  - `TvShowsConfig`: `preferredScraper`, `fallbackScrapers`, `artworkScrapers`, `subtitleScrapers`, `subtitleLanguages`, `autoDownloadSubtitles`
  - `MusicConfig`: `preferredScraper`, `fallbackScrapers`, `artworkScrapers`
- `AppConfig` already has `httpProxyUrl` and `httpTimeoutMs` ([AppConfig.h](../libs/MediaCore/AppConfig.h#L42-L43)); no change is needed there.
- `MediaCore` links only `FileCore` (not `ScraperCore`, see [CMakeLists.txt](../libs/MediaCore/CMakeLists.txt)). Therefore `toScrapeOptions()` cannot live in `ModuleConfigs.h`; it belongs in Tier 2 (`FileManagerControllerScrape.cpp`) or a `ScraperCore` adapter.

### 1.2 Verified Code References

| File | Current Usage | Required Change |
| :--- | :--- | :--- |
| [ModuleConfigs.h](../libs/MediaCore/ModuleConfigs.h) | Flat scraper/subtitle fields on all 3 configs; incomplete `ScrapeSettings` | Expand `ScrapeSettings`, add module default factories, replace flat fields with `ScrapeSettings scrape{...}` |
| [ModuleConfigs.cpp](../libs/MediaCore/ModuleConfigs.cpp) | Flat `toJson()` / `fromJson()` keys for all 3 configs | Add `overwritePolicy` slug helpers, `appendScrapeSettings()`, `parseScrapeObject()`, and switch all 3 configs to `"scrape"` |
| [TestModuleConfigs.cpp](../tests/MediaCoreTests/TestModuleConfigs.cpp) | Lines 83-86, 91, 96, 132, 134, 140, 146, 167-169, 173, 198-200 | Update to `scrape.*`; add round-trip, default-factory, clamping, and corrupt `"scrape"` tests |
| [TestController.cpp](../tests/FileManagerQtTests/TestController.cpp) | Lines 310, 546, 548, 551, 553 | Update `.preferredScraper` to `.scrape.preferredScraper` |

Zero references exist under `apps/`.

---

## 2. Target Architecture & Data Model

### ASCII Diagram: Unified Module Config Layout

```
+-------------------------------------------------------------------------------+
|                     MODULE CONFIGS (libs/MediaCore)                           |
|                                                                               |
|  MoviesConfig (movies.json)                                                   |
|    +-- version, dataSources[], nfo*, renamer*, poster/fanart/trailer, scan*   |
|    +-- scrape: ScrapeSettings (defaultMovies())                               |
|                                                                               |
|  TvShowsConfig (tvShows.json)                                                 |
|    +-- version, dataSources[], nfo*, renamer*, poster/fanart, scan*           |
|    +-- scrape: ScrapeSettings (defaultTvShows())                              |
|                                                                               |
|  MusicConfig (music.json)                                                     |
|    +-- version, dataSources[], parseNfoOnScan, renamer*, cover, scan*         |
|    +-- scrape: ScrapeSettings (defaultMusic())                                |
|                                                                               |
|  Shared JSON helpers in ModuleConfigs.cpp:                                    |
|    overwriteToSlug() / slugToOverwrite() / appendScrapeObject() / parseScrape |
+-------------------------------------------------------------------------------+
                                       |
                                       v (Tier 2: FileManagerQt)
+-------------------------------------------------------------------------------+
|  Layer boundary preserved: MediaCore -> FileCore (zero ScraperCore dep)       |
|  Tier 2 maps ScrapeSettings -> tfm::scraper::ScrapeOptions                    |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Struct & JSON Consolidation

```mermaid
flowchart TD
    subgraph MediaCore["libs/MediaCore (Zero Qt, Zero ScraperCore)"]
        SS["ScrapeSettings<br/>preferredScraper, fallbackScrapers,<br/>artworkScrapers, subtitleScrapers,<br/>trailerScrapers, language, certCountry,<br/>releaseDateCountry, minMatchScore,<br/>enableFallback, overwritePolicy,<br/>fetchAllRatings, ratingSources,<br/>capitalizeTitles, enabledFields,<br/>artworkLanguages, preferTextlessFanart,<br/>subtitleLanguages, autoDownloadSubtitles"]
        M["MoviesConfig<br/>scrape = defaultMovies()"]
        T["TvShowsConfig<br/>scrape = defaultTvShows()"]
        MU["MusicConfig<br/>scrape = defaultMusic()"]
        JH["Shared Helpers<br/>appendScrapeObject / parseScrapeObject"]
    end

    subgraph Tier2["libs/FileManagerQt"]
        CONV["Map ScrapeSettings -> ScrapeOptions"]
    end

    SS --> M
    SS --> T
    SS --> MU
    JH --> M
    JH --> T
    JH --> MU
    M & T & MU --> CONV
```

### 2.1 `ScrapeSettings` Struct (`libs/MediaCore/ModuleConfigs.h`)

```cpp
struct ScrapeSettings final {
    std::string preferredScraper{};
    std::vector<std::string> fallbackScrapers{};
    std::vector<std::string> artworkScrapers{};
    std::vector<std::string> subtitleScrapers{};
    std::vector<std::string> trailerScrapers{};

    std::string language{"en"};
    std::string certificationCountry{"US"};
    std::string releaseDateCountry{};
    double minMatchScore{0.75};
    bool enableFallback{true};
    ScrapeOverwritePolicy overwritePolicy{ScrapeOverwritePolicy::KeepExisting};

    bool fetchAllRatings{true};
    std::vector<std::string> ratingSources{};
    bool capitalizeTitles{false};
    std::vector<std::string> enabledFields{};

    std::vector<std::string> artworkLanguages{"en"};
    bool preferTextlessFanart{true};
    std::vector<std::string> subtitleLanguages{"en"};
    bool autoDownloadSubtitles{false};

    /// @brief Clamp match score into [0.0, 1.0] (NaN -> 0.75).
    [[nodiscard]] static double clampMatchScore(double score) noexcept;

    /// @brief Default ScrapeSettings for MoviesConfig.
    [[nodiscard]] static ScrapeSettings defaultMovies();

    /// @brief Default ScrapeSettings for TvShowsConfig.
    [[nodiscard]] static ScrapeSettings defaultTvShows();

    /// @brief Default ScrapeSettings for MusicConfig.
    [[nodiscard]] static ScrapeSettings defaultMusic();
};
```

### 2.2 Per-Module Default Factories

| Field | `defaultMovies()` | `defaultTvShows()` | `defaultMusic()` |
| :--- | :--- | :--- | :--- |
| `preferredScraper` | `"tmdb"` | `"tvdb"` | `"musicbrainz"` |
| `fallbackScrapers` | `{"omdb", "imdb", "wikidata"}` | `{"tmdb", "nextepisode"}` | `{"theaudiodb", "discogs", "lastfm"}` |
| `artworkScrapers` | `{"tmdb", "fanart"}` | `{"tvdb", "fanart", "tmdb"}` | `{"theaudiodb", "fanart"}` |
| `subtitleScrapers` | `{"opensubtitles"}` | `{"opensubtitles"}` | `{}` |
| `trailerScrapers` | `{}` | `{}` | `{}` |
| `language` / `certificationCountry` | `"en"` / `"US"` | `"en"` / `"US"` | `"en"` / `"US"` |
| `minMatchScore` / `enableFallback` | `0.75` / `true` | `0.75` / `true` | `0.75` / `true` |
| `overwritePolicy` | `KeepExisting` | `KeepExisting` | `KeepExisting` |
| `artworkLanguages` / `subtitleLanguages` | `{"en"}` / `{"en"}` | `{"en"}` / `{"en"}` | `{"en"}` / `{}` |
| `preferTextlessFanart` / `autoDownloadSubtitles` | `true` / `false` | `true` / `false` | `true` / `false` |

### 2.3 Canonical `"scrape"` JSON Schema

```json
"scrape": {
  "preferredScraper": "tmdb",
  "fallbackScrapers": ["omdb", "imdb", "wikidata"],
  "artworkScrapers": ["tmdb", "fanart"],
  "subtitleScrapers": ["opensubtitles"],
  "trailerScrapers": [],
  "language": "en",
  "certificationCountry": "US",
  "releaseDateCountry": "",
  "minMatchScore": 0.75,
  "enableFallback": true,
  "overwritePolicy": "keep_existing",
  "fetchAllRatings": true,
  "ratingSources": [],
  "capitalizeTitles": false,
  "enabledFields": [],
  "artworkLanguages": ["en"],
  "preferTextlessFanart": true,
  "subtitleLanguages": ["en"],
  "autoDownloadSubtitles": false
}
```

- `overwritePolicy` slugs: `"keep_existing"` (default), `"overwrite_selected"`, `"force_overwrite"`.
- Case-insensitive slug parsing via `tfm::file::equalsIgnoreCase` (CERT `STR37-C`).
- `parseScrapeObject()` returns `false` if `"scrape"` is present and not a JSON object, or if any array exceeds `kMaxArrayItems` (`4096U`).
- Out-of-range `minMatchScore` (including `< 0.0`, `> 1.0`, or `NaN`) is clamped via `ScrapeSettings::clampMatchScore()`.
- `JsonLite` nesting depth cap remains `kConfigMaxDepth` (`16U`); file size cap remains `kMaxConfigBytes` (`1 MiB`).

---

## 3. C++17 & Safety Compliance Notes

- Keep `<cstdint>` and `<cstddef>` explicitly included; qualify `std::uint8_t`, `std::size_t`.
- Initialize all fields and locals with `{}`.
- Mark pure helpers `noexcept` and returning values `[[nodiscard]]`.
- Reuse `JsonValue::readNum` / `readStr` / `readBool` / `readStrArr` (confirm `readDouble` helper exists in `JsonLite.h`; if absent, add a small checked `readDouble` helper in `ModuleConfigs.cpp` using `isNumber()` + finite check).
- Function names strictly `< 30` characters (`appendScrapeObject`, `parseScrapeObject`, `overwriteToSlug`, `slugToOverwrite`, `clampMatchScore`).
- Zero `std::regex`, zero raw `new`/`delete`, zero Qt includes.

---

## 4. Verifiable Execution Steps (`Step -> verify`)

1. **Baseline check**
   - Run `ctest --test-dir build --output-on-failure` (or `.\scripts\Build.ps1` target) to confirm green baseline.
   - *Verify:* existing `TestModuleConfigs` and `TestController` pass.

2. **Expand `ScrapeSettings` & replace duplicate fields in `ModuleConfigs.h`**
   - Add missing members, `clampMatchScore()`, `defaultMovies()`, `defaultTvShows()`, and `defaultMusic()`.
   - Replace the 6/6/3 flat scraper/subtitle fields on `MoviesConfig`, `TvShowsConfig`, and `MusicConfig` with `ScrapeSettings scrape{ScrapeSettings::defaultMovies()};` (and `defaultTvShows()` / `defaultMusic()`).
   - *Verify:* header compiles cleanly with zero Qt and zero `ScraperCore` includes.

3. **Implement `"scrape"` JSON serialization & parsing in `ModuleConfigs.cpp`**
   - Add `overwriteToSlug()`, `slugToOverwrite()`, `appendScrapeObject()`, `parseScrapeObject()`, and `ScrapeSettings::clampMatchScore()` / default factories.
   - Update `MoviesConfig`, `TvShowsConfig`, and `MusicConfig` `toJson()` / `fromJson()` to emit/read `"scrape"` and remove flat keys.
   - *Verify:* `MediaCore` builds cleanly with `-Wall -Wextra -pedantic -Werror` / `/W4`.

4. **Update callers & expand tests**
   - Update [TestModuleConfigs.cpp](../tests/MediaCoreTests/TestModuleConfigs.cpp) and [TestController.cpp](../tests/FileManagerQtTests/TestController.cpp) to use `.scrape.*`.
   - Add targeted tests for:
     1. Default factory values across Movies, TV Shows, and Music.
     2. Full `"scrape"` round-trip for every field (including `overwritePolicy` slugs, `trailerScrapers`, `enabledFields`, `ratingSources`, `artworkLanguages`).
     3. Boundary clamping of `minMatchScore` (`-0.5 -> 0.0`, `1.5 -> 1.0`, `NaN -> 0.75`).
     4. Corrupt `"scrape"` (non-object value, wrong element types, oversized array) rejected cleanly and recovered to defaults via `ModuleConfigStore::loadAll()`.
     5. Case-insensitive `overwritePolicy` parsing and unknown-slug fallback to `KeepExisting`.
   - *Verify:* full `ctest --test-dir build --output-on-failure` green.

5. **Static compliance & doc sync**
   - Run `verify_iwyu_cstdint.py`, `verify_type_conversions.py`, `verify_function_lengths.py`, and `verify_relative_paths.py --strict`.
   - Mark **Step 3** (`ModuleConfigs.h` portion) and **Section 8 Item 1** complete in [scraper_settings_plan.md](scraper_settings_plan.md).
   - *Verify:* zero compliance errors.

---

## 5. Out of Scope (Tracked Separately)

- `IScraperProvider::configSchema() = 0` and bare `LanguageCode` -> `ScrapeOptions` refactor (`scraper_settings_plan.md` Section 8 Item 2).
- `ScraperSettingsDialog` Common tab UI controls (`scraper_settings_plan.md` Section 8 Item 3).
- Per-field multi-provider routing (`scraper_settings_plan.md` Section 8 Item 4).
- TUI quick toggles (`scraper_settings_plan.md` Section 8 Item 5).
