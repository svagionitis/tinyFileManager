# Scraper Settings Architecture & Implementation Plan

> Related docs: [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md) | [module_configs_scrape_settings_plan.md](module_configs_scrape_settings_plan.md) | [scraper_interface_options_plan.md](scraper_interface_options_plan.md) | [gui_scraper_common_tab_plan.md](gui_scraper_common_tab_plan.md) | [per_field_provider_routing_plan.md](per_field_provider_routing_plan.md) | [tui_scraper_settings_plan.md](tui_scraper_settings_plan.md) | [secret_store_keychain_plan.md](secret_store_keychain_plan.md) | [module_json_configs_plan.md](module_json_configs_plan.md) | [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [additional_metadata_scrapers_plan.md](additional_metadata_scrapers_plan.md) | [meta_scraper_tv_shows_plan.md](meta_scraper_tv_shows_plan.md) | [subtitle_providers_plan.md](subtitle_providers_plan.md)

Clean-slate design and implementation plan for **tinyMediaManager-style 3-layer scraping settings** across Tier 1 (`libs/ScraperCore`, `libs/MediaCore`), Tier 2 (`libs/FileManagerQt`), and Tier 3 (`apps/cli`, `apps/tui`, `apps/gui-qt`).

> **Design premise:** Early development — **no backward-compatibility shims, no legacy config fallbacks, and no migration paths**. Existing structs, interfaces, JSON schemas, and callers are refactored directly to the target design in lockstep.

---

## 1. Target 3-Layer Architecture

```
+-------------------------------------------------------------------------------+
|                     3-LAYER SCRAPER SETTINGS ARCHITECTURE                     |
|                                                                               |
|  [Layer 1: Global & Module Settings (libs/MediaCore)]                         |
|    - AppConfig (config.json): httpProxyUrl, httpTimeoutMs                     |
|    - MoviesConfig / TvShowsConfig / MusicConfig:                              |
|        Single ScrapeSettings block (no duplicate top-level scraper fields)    |
|        (preferred, fallbacks, artwork, subtitles, language, certCountry,      |
|         releaseDateCountry, minMatchScore, overwritePolicy, fetchAllRatings,  |
|         ratingSources, fieldMask, artworkLanguages, preferTextlessFanart)     |
|                                                                               |
|  [Layer 2: Runtime Request Options (libs/ScraperCore)]                        |
|    - ScrapeOptions (language, certCountry, releaseDateCountry, fieldMask)     |
|    - Passed uniformly to IMetadataScraper / IArtworkScraper /                 |
|      ISubtitleScraper / ITrailerScraper / IMusicScraper                       |
|                                                                               |
|  [Layer 3: Per-Provider Dynamic Settings (libs/ScraperCore)]                  |
|    - ScraperOptionDef (schema: key, label, description, type, default,        |
|                        choices, minInt/maxInt, visible)                       |
|    - ScraperConfig (providerId, baseUrl, timeoutMs, apiKey, options{})        |
|    - Pure virtual IScraperProvider::configSchema() = 0                        |
|    - ScraperConfigStore -> atomic JSON (data/scrapers/<id>.json)              |
+-------------------------------------------------------------------------------+
                                       |
                                       v
+-------------------------------------------------------------------------------+
|  [Tier 2: FileManagerQt]                                                      |
|    - Owns ScraperConfigStore (<configDir>/scrapers/)                          |
|    - Exposes schema + config + module ScrapeSettings to clients               |
+-------------------------------------------------------------------------------+
                                       |
                                       v
+-------------------------------------------------------------------------------+
|  [Tier 3: Clients]                                                            |
|    - apps/gui-qt: ScraperSettingsPanel (Common tab + schema-driven Providers) |
|    - apps/cli:    tfm-cli scraper list|config show|set|reset                  |
|    - apps/tui:    Settings summary + quick overwritePolicy / language toggles |
+-------------------------------------------------------------------------------+
```

```mermaid
flowchart TD
    subgraph L1["Layer 1: Global &amp; Module (MediaCore)"]
        APP["AppConfig (config.json)<br/>httpProxyUrl, httpTimeoutMs"]
        MOD["MoviesConfig / TvShowsConfig / MusicConfig<br/>ScrapeSettings (single unified block)"]
    end

    subgraph L2["Layer 2: Runtime (ScraperCore)"]
        OPT["ScrapeOptions<br/>lang, certCountry, releaseCountry, fieldMask"]
    end

    subgraph L3["Layer 3: Per-Provider (ScraperCore)"]
        SCHEMA["IScraperProvider::configSchema() = 0<br/>ScraperOptionDef[]"]
        CFG["ScraperConfig<br/>providerId, baseUrl, timeoutMs, apiKey, options"]
        STORE["ScraperConfigStore<br/>data/scrapers/&lt;id&gt;.json"]
    end

    APP --> CFG
    MOD --> OPT
    SCHEMA --> STORE
    STORE --> CFG
    CFG --> PROV["Provider configure() &amp; execute()"]
    OPT --> PROV
    OPT --> MERGE["MetadataMerge"]

    SCHEMA --> GUI["apps/gui-qt<br/>Dynamic Form"]
    STORE --> CLI["apps/cli<br/>tfm-cli scraper config"]
```

---

## 2. Tier 1 Core Design (`libs/ScraperCore`)

Pure C++17, zero Qt, `#pragma once`, co-located `.h`/`.cpp`, explicit `<cstdint>`/`std::`, `{}` initialization, `[[nodiscard]]`, explicit `static_cast`, zero `std::regex`.

### 2.1 Schema & Typed Option Values (`libs/ScraperCore/ScraperConfigSchema.h` / `.cpp`)

```cpp
enum class ScraperOptionType : std::uint8_t {
    Text = 0U,      ///< Free-form UTF-8 string.
    Secret,         ///< Redacted credential (API key, PIN, password).
    Bool,           ///< Boolean toggle.
    Int,            ///< Signed 64-bit integer bounded by [minInt, maxInt] when min < max.
    Select,         ///< Single string choice from choices[].
    MultiSelect,    ///< Deduplicated subset of choices[].
    SectionLabel    ///< UI/CLI grouping header only (not persisted).
};

struct ScraperOptionValue final {
    ScraperOptionType type{ScraperOptionType::Text};
    std::string textValue{};
    bool boolValue{false};
    std::int64_t intValue{0};
    std::vector<std::string> listValue{};
};

struct ScraperOptionDef final {
    std::string key{};                  ///< ASCII [a-zA-Z0-9_.-], length 1..64.
    std::string label{};                ///< Concise UI label.
    std::string description{};          ///< Short help text.
    ScraperOptionType type{ScraperOptionType::Text};
    ScraperOptionValue defaultValue{};
    std::vector<std::string> choices{}; ///< Allowed values for Select / MultiSelect.
    std::int64_t minInt{0};
    std::int64_t maxInt{0};
    bool visible{true};
};
```

Validation rules (strict, no silent guesswork):
- `key`: ASCII `[a-zA-Z0-9_.-]`, length `1..64`.
- `Select`: value must be in `choices[]`; rejected on invalid input (or reset to `defaultValue` during load).
- `MultiSelect`: deduplicate; drop values not in `choices[]`.
- `Int`: enforce `[minInt, maxInt]` when `minInt < maxInt`.
- Hard caps: max `64` defs per provider, max `128` choices per select, max `4096` bytes per text/secret value.

### 2.2 Clean `ScraperConfig` (`libs/ScraperCore/ScraperTypes.h`)

Remove `language` from `ScraperConfig` (language is a **runtime per-request option** in `ScrapeOptions`, not static provider state) and make `ScraperConfig` strictly provider identity/transport/settings:

```cpp
struct ScraperConfig final {
    std::string providerId{};                                         ///< Matches IScraperProvider::id().
    ApiKey apiKey{};                                                  ///< Primary API key / token (redacted).
    std::string baseUrl{};                                            ///< Optional custom base URL override.
    std::uint32_t timeoutMs{10000U};                                  ///< HTTP timeout in milliseconds.
    std::map<std::string, ScraperOptionValue, std::less<>> options{}; ///< Provider-specific typed options.

    [[nodiscard]] bool getBool(std::string_view key, bool fallback = false) const noexcept;
    [[nodiscard]] std::int64_t getInt(std::string_view key, std::int64_t fallback = 0) const noexcept;
    [[nodiscard]] std::string_view getString(std::string_view key, std::string_view fallback = {}) const noexcept;
    [[nodiscard]] const std::vector<std::string>* getList(std::string_view key) const noexcept;
};
```

- `getBool` / `getInt` / `getString` / `getList` are `noexcept` with **zero heap allocation** (CERT `ERR55-CPP`).

### 2.3 Unified `ScrapeOptions` & `ScrapeFieldMask` (`libs/ScraperCore/ScrapeFieldMask.h`, `ScraperTypes.h`)

Replace bare `LanguageCode lang` parameters on `IMetadataScraper`, `IMusicScraper`, `IArtworkScraper`, and `ITrailerScraper` with a single `ScrapeOptions` struct (matching tinyMediaManager's `MediaSearchAndScrapeOptions`):

```cpp
enum class ScrapeField : std::uint64_t {
    Ids           = 1ULL << 0U,
    Title         = 1ULL << 1U,
    OriginalTitle = 1ULL << 2U,
    EnglishTitle  = 1ULL << 3U,
    Tagline       = 1ULL << 4U,
    Plot          = 1ULL << 5U,
    Year          = 1ULL << 6U,
    ReleaseDate   = 1ULL << 7U,
    Ratings       = 1ULL << 8U,
    Top250        = 1ULL << 9U,
    Runtime       = 1ULL << 10U,
    Certification = 1ULL << 11U,
    Genres        = 1ULL << 12U,
    Languages     = 1ULL << 13U,
    Countries     = 1ULL << 14U,
    Studios       = 1ULL << 15U,
    Tags          = 1ULL << 16U,
    Collection    = 1ULL << 17U,
    Status        = 1ULL << 18U,
    SeasonDetails = 1ULL << 19U,
    Actors        = 1ULL << 20U,
    Crew          = 1ULL << 21U,
    Poster        = 1ULL << 22U,
    Fanart        = 1ULL << 23U,
    Banner        = 1ULL << 24U,
    ClearArt      = 1ULL << 25U,
    Thumb         = 1ULL << 26U,
    ClearLogo     = 1ULL << 27U,
    DiscArt       = 1ULL << 28U,
    KeyArt        = 1ULL << 29U,
    Trailer       = 1ULL << 30U,
    All           = 0x7FFFFFFFULL
};

struct ScrapeOptions final {
    LanguageCode language{LanguageCode::english()};    ///< Preferred metadata language.
    std::string certificationCountry{"US"};            ///< ISO 3166-1 alpha-2 cert country.
    std::string releaseDateCountry{};                  ///< Optional release-date country override.
    std::uint64_t fieldMask{static_cast<std::uint64_t>(ScrapeField::All)}; ///< Explicit bitmask.
};
```

- Pure inline bitmask helpers (`hasField()`, `setField()`, `clearField()`) — zero heap allocation.
- `serializeFieldMask()` / `parseFieldMask()` use explicit field names (no `"empty == All"` magic).
- `ScraperQuery` embeds `ScrapeOptions options{};` instead of duplicating `language`.

### 2.4 Pure Virtual `IScraperProvider::configSchema()` (`libs/ScraperCore/IScraper.h`)

Require **every** provider to declare its config schema explicitly:

```cpp
/// @brief Return declarative schema describing provider-specific configurable options.
[[nodiscard]] virtual std::vector<ScraperOptionDef> configSchema() const = 0;
```

Also update `IMetadataScraper::fetchMovie/fetchTvShow/fetchEpisodeGroups/fetchMovieSet`, `IMusicScraper::fetchArtist/fetchAlbum/fetchSong`, `IArtworkScraper::fetchArtwork/fetchArtworkCandidates`, and `ITrailerScraper::fetchTrailers/fetchTrailersForKind` directly to accept `const ScrapeOptions& opts`. No overload duplication.

### 2.5 `ScraperConfigStore` (`libs/ScraperCore/ScraperConfigStore.h` / `.cpp`)

Persists each provider's settings independently to `data/scrapers/<providerId>.json`:

```json
{
  "version": 1,
  "providerId": "tmdb",
  "baseUrl": "",
  "timeoutMs": 10000,
  "apiKey": "...",
  "options": {
    "alternateServer": false,
    "includeAdult": false,
    "scrapeLanguageNames": true,
    "titleFallback": false,
    "titleFallbackLanguage": "en-US",
    "localReleaseDate": true,
    "includePremiereDate": true,
    "fetchPersonIds": false
  }
}
```

- Filename built strictly from validated `ScraperId` (`[a-z0-9_-]`, length `1..32`) -> prevents `CWE-22` path traversal.
- Atomic writes via `IFileSystem::writeAtomic()`, POSIX `0600` permissions on files containing secrets.
- `kMaxConfigBytes = 64 KiB`, strict `JsonLite` nesting depth cap, zero `std::regex`.
- `loadForProvider()` validates strictly against `provider.configSchema()`, populates defaults for missing keys, and rejects malformed JSON with an explicit error code.
- `toRedactedJson()` masks `apiKey` and every `ScraperOptionType::Secret` entry with `<REDACTED>` / `<EMPTY>`.
- No hardcoded static AES key/salt/IV (unlike tMM's `MediaProviderConfig`). OS keychain integration can be added behind a separate `ISecretStore` seam later if needed.

---

## 3. Unified Common Module Settings (`libs/MediaCore/ModuleConfigs.h`)

Replace the scattered top-level scraper fields on `MoviesConfig`, `TvShowsConfig`, and `MusicConfig` with a single `ScrapeSettings` struct (`"scrape"` JSON object):

```cpp
enum class ScrapeOverwritePolicy : std::uint8_t {
    KeepExisting = 0U,   ///< Only fill empty fields (safe default).
    OverwriteSelected,   ///< Overwrite fields enabled in fieldMask.
    ForceOverwrite       ///< Replace all fields unconditionally.
};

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
    std::vector<std::string> enabledFields{}; ///< Explicit ScrapeField list (populated with defaults).

    std::vector<std::string> artworkLanguages{"en"};
    bool preferTextlessFanart{true};
    std::vector<std::string> subtitleLanguages{"en"};
    bool autoDownloadSubtitles{false};
};
```

- Remove the old duplicate top-level fields (`preferredScraper`, `fallbackScrapers`, `artworkScrapers`, `subtitleScrapers`, `subtitleLanguages`, `autoDownloadSubtitles`) from `MoviesConfig`, `TvShowsConfig`, and `MusicConfig` — detailed plan in [module_configs_scrape_settings_plan.md](module_configs_scrape_settings_plan.md).
- `AppConfig` (`config.json`) already has global `httpProxyUrl` (`""`) and `httpTimeoutMs` (`10000U`) in [AppConfig.h](../libs/MediaCore/AppConfig.h#L42-L43).
- `MediaCore` does not link `ScraperCore`; mapping `ScrapeSettings` -> `tfm::scraper::ScrapeOptions` belongs in Tier 2 (`FileManagerQt`) or `ScraperCore`, not in `ModuleConfigs.h`.

---

## 4. Per-Provider `configSchema()` Definitions (`libs/ScraperCore`)

Mapped directly to all 32 providers registered in [ScraperRegistry.cpp](../libs/ScraperCore/ScraperRegistry.cpp):

| Provider ID | Key | Type | Default | Notes |
| :--- | :--- | :--- | :--- | :--- |
| **`tmdb`** | `alternateServer` | `Bool` | `false` | Alternate API endpoint |
| | `includeAdult` | `Bool` | `false` | Include adult results |
| | `scrapeLanguageNames` | `Bool` | `true` | Localized names vs ISO |
| | `titleFallback` | `Bool` | `false` | Enable fallback title language |
| | `titleFallbackLanguage` | `Select` | `"en-US"` | `["en-US","de-DE","fr-FR","es-ES","it-IT","ja-JP","el-GR"]` |
| | `localReleaseDate` | `Bool` | `true` | Prefer `releaseDateCountry` |
| | `includePremiereDate` | `Bool` | `true` | Fall back to premiere date |
| | `fetchPersonIds` | `Bool` | `false` | Include TMDB/IMDb person IDs |
| | `saveSeriesTypeToTags` | `Bool` | `false` | TV show type as tag |
| **`tvdb`** | `pin` | `Secret` | `""` | Subscriber PIN |
| | `scrapeLanguageNames` | `Bool` | `true` | Localized names vs ISO |
| | `fallbackLanguage` | `Select` | `"en"` | Fallback ISO 639-1 language |
| **`imdb`** | `includeTvMovie` | `Bool` | `false` | Include TV movies in search |
| | `includeShort` | `Bool` | `false` | Include shorts |
| | `includeVideoGame` | `Bool` | `false` | Include video games |
| | `includeAdult` | `Bool` | `false` | Include adult titles |
| | `includeMetacritic` | `Bool` | `true` | Scrape Metacritic score |
| | `localReleaseDate` | `Bool` | `true` | Prefer `releaseDateCountry` |
| | `includePremiereDate` | `Bool` | `true` | Fall back to premiere date |
| | `scrapeUncreditedActors` | `Bool` | `true` | Keep uncredited cast |
| | `scrapeKeywordsPage` | `Bool` | `false` | Fetch full keywords page |
| | `maxKeywordCount` | `Int` | `5` | Range `[0, 100]` |
| **`anidb`** | `numberOfTags` | `Int` | `15` | Range `[0, 100]` |
| | `minimumTagsWeight` | `Int` | `200` | Range `[0, 1000]` |
| | `characterImage` | `Bool` | `false` | Fetch character thumbs |
| **`fanart`** | `clientKey` | `Secret` | `""` | Personal fanart.tv key |
| | `fetchOldClearLogo` | `Bool` | `false` | Include legacy clearlogo |
| **`mpdb`** | `username` | `Text` | `""` | Account username |
| | `aboKey` | `Secret` | `""` | Subscription key |
| **`trakt`** | `clientId` | `Secret` | `""` | Trakt app client ID |
| **`opensubtitles`** | `username` | `Text` | `""` | Account username |
| | `password` | `Secret` | `""` | Account password |
| | `trustedSources` | `Bool` | `false` | Trusted uploaders only |
| | `aiTranslated` | `Bool` | `false` | Include AI translations |
| | `machineTranslated` | `Bool` | `false` | Include machine translations |
| | `subtitleFormat` | `Select` | `"srt"` | `["srt", "sub"]` |
| **`omdb`**, **`subdl`**, **`mdblist`** | *(uses `apiKey`)* | — | — | Returns `{}` from `configSchema()`; uses `ScraperConfig::apiKey` |
| All other 21 built-in providers (`ofdb`, `tvmaze`, `hdtrailers`, `yifysubtitles`, `podnapisi`, `gestdown`, `bsplayer`, `subsource`, `jimaku`, `anilist`, `mal`, `wikidata`, `wikipedia`, `nextepisode`, `rottentomatoes`, `musicbrainz`, `discogs`, `lastfm`, `theaudiodb`, `itunes`, `deezer`) | *(none)* | — | — | Returns `{}` from `configSchema()` |

---

## 5. Tier 2 & Tier 3 Integration

### Tier 2 — `libs/FileManagerQt`
- Update `FileManagerControllerScrape.cpp`:
  - Own `ScraperConfigStore` bound to `<configDir>/scrapers/`.
  - On startup/reload, load `ScraperConfig` for every provider in `ScraperRegistry` and call `configure()`.
  - Expose: `scraperConfigSchema(id)`, `loadScraperConfig(id)`, `saveScraperConfig(id, cfg)`, `resetScraperConfig(id)`, and `saveScrapeSettings(moduleKind, settings)`.
  - Pass `ScrapeOptions` from module `ScrapeSettings` into all metadata/music/artwork/trailer calls.

### Tier 3 — Applications
- **`apps/gui-qt`:** `ScraperSettingsPanel` (inside `ScanSettingsDialog` or standalone dialog):
  - **Common tab:** language, certification country, release-date country, match threshold slider, overwrite policy combo, `ScrapeField` checkbox grid, rating sources, artwork/subtitle languages.
  - **Providers tab:** provider list on left; auto-generated form on right from `configSchema()` (`QLineEdit`, password `QLineEdit`, `QCheckBox`, `QSpinBox`, `QComboBox`, checkable list, bold section label) + `Reset to Defaults`.
- **`apps/cli` (`tfm-cli`):**
  - `tfm-cli scraper list`
  - `tfm-cli scraper config show <id>` (secrets redacted)
  - `tfm-cli scraper config set <id> <key> <value>`
  - `tfm-cli scraper config reset <id>`
- **`apps/tui` (`tfm-tui`):**
  - Read-only provider config summary + quick toggles for `overwritePolicy` and `language`.

---

## 6. Execution Plan (`Step -> verify`)

1. **Core schema & types (`libs/ScraperCore`) — *Implemented (core)***
   - Added [ScraperConfigSchema.h](../libs/ScraperCore/ScraperConfigSchema.h)/[ScraperConfigSchema.cpp](../libs/ScraperCore/ScraperConfigSchema.cpp) (`ScraperOptionType`, `ScraperOptionValue`, `ScraperOptionDef`, `isValidOptionKey`, `validateOptionVal`, `normalizeOptVal`, `validateSchema`).
   - Reused existing `ScrapeFieldMask` and `OverwriteMode` in [MetadataMerge.h](../libs/ScraperCore/MetadataMerge.h) (avoided duplicating field-mask types).
   - Extended `ScraperConfig` in [ScraperTypes.h](../libs/ScraperCore/ScraperTypes.h) with `providerId`, `options{}`, and zero-heap `noexcept` getters (`getBool`, `getInt`, `getString`, `getList`).
   - Added `IScraperProvider::configSchema()` in [IScraper.h](../libs/ScraperCore/IScraper.h) (default `{}` until remaining cleanup pass makes it `= 0` and replaces bare `LanguageCode` params with `ScrapeOptions`).
   - *Verify:* [TestScraperConfig.cpp](../tests/ScraperCoreTests/TestScraperConfig.cpp) covers key boundaries, schema validation, clamping/dedup, zero-heap getters, and `MetadataMerge` mask/overwrite modes.

2. **`ScraperConfigStore` persistence (`libs/ScraperCore`) — *Implemented***
   - Added [ScraperConfigStore.h](../libs/ScraperCore/ScraperConfigStore.h)/[ScraperConfigStore.cpp](../libs/ScraperCore/ScraperConfigStore.cpp) with atomic JSON `<dir>/<providerId>.json` load/save/reset/redaction over `IFileSystem`, `ScraperId` traversal rejection, `64 KiB` cap, and `JsonLite` depth bounds.
   - *Verify:* round-trip, redaction (`<REDACTED>`/`<EMPTY>`), traversal, corrupt/oversized/fault-injection tests pass.

3. **Unified `ScrapeSettings` & `MetadataMerge` (`libs/MediaCore` + `libs/ScraperCore`) — *Partially implemented***
   - Done: replaced duplicate top-level scraper/subtitle fields in `MoviesConfig`, `TvShowsConfig`, and `MusicConfig` with unified `ScrapeSettings scrape{...}` (`"scrape"` JSON object), added default factories and `clampMatchScore()`, updated `TestModuleConfigs.cpp` and `TestController.cpp` (detailed plan: [module_configs_scrape_settings_plan.md](module_configs_scrape_settings_plan.md)).
   - Done: `AppConfig` `httpProxyUrl` / `httpTimeoutMs` already added in [AppConfig.h](../libs/MediaCore/AppConfig.h#L42-L43).
   - Pending: refactor `MetadataMerge` / `IScraper` signatures to take `ScrapeOptions` directly.
   - *Verify:* `TestModuleConfigs` (9/9) and `TestController` pass; add MC/DC vectors for `KeepExisting` / `OverwriteSelected` / `ForceOverwrite` x `ScrapeFieldMask` when refactoring `MetadataMerge`.

4. **All 32 providers declare `configSchema()` (`libs/ScraperCore`) — *Implemented***
   - Implemented declarative `configSchema()` in `TmdbScraper`, `TvdbScraper`, `ImdbScraper`, `AniDbScraper`, `FanartScraper`, `MpdbScraper`, `TraktScraper`, and `OpenSubtitlesScraper`; remaining 24 providers return `{}`.
   - Wired outbound HTTP/filter options across all 8 configurable providers (`TmdbScraper`, `TvdbScraper`, `ImdbScraper`, `AniDbScraper`, `FanartScraper`, `MpdbScraper`, `TraktScraper`, `OpenSubtitlesScraper`) plus `AppConfig` (`httpProxyUrl`, `httpTimeoutMs`).
   - *Verify:* [TestScraperConfig.cpp](../tests/ScraperCoreTests/TestScraperConfig.cpp) validates all 32 schemas, round-trips/redacts/clamps all 8 configurable providers, asserts outbound HTTP URL/header/filter behavior via `RecordingHttpClient`, and tests `AppConfig` proxy/timeout round-trip & clamping.

5. **Tier 2 & Tier 3 wiring — *Implemented***
   - Tier 2: added `allScraperIds()`, `scraperConfigSchema()`, `loadScraperConfig()`, `saveScraperConfig()`, and `resetScraperConfig()` in [FileManagerControllerScrape.cpp](../libs/FileManagerQt/FileManagerControllerScrape.cpp) backed by `ScraperConfigStore` at `<dataDir>/scrapers`.
   - Tier 3 CLI: added `tfm-cli scraper list|show|set|reset` in [CliAppScrape.cpp](../apps/cli/CliAppScrape.cpp) with strict schema validation and redacted output.
   - Tier 3 GUI: added dynamic schema-driven [ScraperSettingsDialog.h](../apps/gui-qt/ScraperSettingsDialog.h)/[ScraperSettingsDialog.cpp](../apps/gui-qt/ScraperSettingsDialog.cpp) wired to `Tools -> Scraper Settings...` in [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp).
   - Common types: added `ScrapeSettings` / `ScrapeOverwritePolicy` to [ModuleConfigs.h](../libs/MediaCore/ModuleConfigs.h) and `ScrapeOptions` to [ScraperTypes.h](../libs/ScraperCore/ScraperTypes.h).
   - *Verify:* [TestCliApp.cpp](../tests/CliTuiTests/TestCliApp.cpp) tests `scraper list|show|set|reset`, redaction, and invalid input rejection; full `ctest --test-dir build --output-on-failure` green.

6. **Compliance & sanitizer gate — *Verified***
   - All static compliance scripts (`verify_iwyu_cstdint.py`, `verify_type_conversions.py`, `verify_function_lengths.py`, `verify_relative_paths.py`) pass with 0 errors.
   - Fixed pre-existing `-Wparentheses-equality` in [RenamerRenderer.cpp](../libs/FileCore/RenamerRenderer.cpp) and unused field `SubSourceScraper::cache_` in [SubSourceScraper.h](../libs/ScraperCore/SubSourceScraper.h) to unblock Clang 14 ASan `-Werror` builds.

---

## 7. Safety & Verification Checklist

- **Path traversal (`CWE-22`):** filenames strictly derived from validated `ScraperId` (`[a-z0-9_-]`, `1..32`).
- **Secret leakage:** `ApiKey` and `ScraperOptionType::Secret` are always redacted in `toRedactedJson()`, logs, and CLI output; `0600` file mode on POSIX.
- **Untrusted JSON:** `64 KiB` cap, `JsonLite` recursion depth cap, zero `std::regex`.
- **Zero-heap `noexcept` fast paths (`ERR55-CPP`):** `ScraperConfig::get*()` and `hasField()` perform zero heap allocations.
- **DO-178C-inspired coverage:** MC/DC vectors for `ScrapeOverwritePolicy` x `ScrapeFieldMask` and option validation guards; I/O fault injection for missing, unreadable, truncated, and corrupt JSON.

---

## 8. Remaining Incomplete Items (tMM Parity Gap)

Compared against tinyMediaManager (`MediaProviderConfig`, `MediaSearchAndScrapeOptions`, **Settings -> Movies/TV Shows -> Scraper**, and the Universal Scraper):

1. ~~**Duplicate top-level fields in [ModuleConfigs.h](../libs/MediaCore/ModuleConfigs.h):**~~ *Done* — replaced flat fields on `MoviesConfig`, `TvShowsConfig`, and `MusicConfig` with unified `ScrapeSettings scrape{...}` (`"scrape"` JSON object) and expanded unit/edge-case tests ([module_configs_scrape_settings_plan.md](module_configs_scrape_settings_plan.md)).
2. ~~**`IScraperProvider::configSchema()` & `ScrapeOptions` refactor:**~~ *Done* — `configSchema()` is now pure virtual `= 0` across all 32 providers and test fakes; `ScraperConfig::language` removed; `ScraperQuery::language` replaced with `ScrapeOptions options{}`; all 11 SPI `fetch*()` methods accept `const ScrapeOptions& opts` ([scraper_interface_options_plan.md](scraper_interface_options_plan.md)).
3. ~~**GUI Common tab parity:**~~ *Done* — [ScraperSettingsDialog.cpp](../apps/gui-qt/ScraperSettingsDialog.cpp) now exposes a **Common** tab alongside **Providers** covering module scope, provider lists, language, `certificationCountry`, `releaseDateCountry`, `minMatchScore`, `enableFallback`, `overwritePolicy`, ratings/titles, artwork/subtitle languages, and the 29-key `ScrapeFieldMask` checkbox grid ([gui_scraper_common_tab_plan.md](gui_scraper_common_tab_plan.md)).
4. ~~**Universal / per-field multi-provider routing:**~~ *Done* — added bounded `ScrapeSettings::fieldProviders` (`ModuleConfigs.{h,cpp}`) and fetch-once `MetaPolicy::fieldOrder` routing (`MetaScraper.{h,cpp}`) with graceful degradation and unit tests ([per_field_provider_routing_plan.md](per_field_provider_routing_plan.md)).
5. ~~**TUI parity:**~~ *Done* — extended `TuiModalKind::ScanSettings` with quick `overwritePolicy` / `language` cycling and a redacted read-only provider config summary (`TuiActions::showScraperCfg`) with unit tests ([tui_scraper_settings_plan.md](tui_scraper_settings_plan.md)).
6. ~~**Optional OS keychain (`ISecretStore`):**~~ *Core seam done* — added `ISecretStore.h` (`SecretError`, `NullSecretStore`, `isValidSecretKey()`, `kKeychainSentinel`), integrated optional `setSecretStore()` into `ScraperConfigStore.{h,cpp}` with fail-closed `save()`, sentinel resolution, and `reset()` erasure, and added `TestSecretStore.cpp` (optional OS drivers `WinSecretStore`/`LibSecretStore` remain opt-in follow-up; see [secret_store_keychain_plan.md](secret_store_keychain_plan.md)).
