# Implementation Plan: Expose & Display Provider Default Base URLs (*Implemented*)

> Parent roadmap: [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md) | Related: [imgui_scraper_app_plan.md](imgui_scraper_app_plan.md) | [scraper_settings_plan.md](scraper_settings_plan.md)

Detailed plan to expose each provider's canonical default API endpoint via `IScraperProvider::defaultBaseUrl()` and display it in every UI (`tfm-scraper-gui`, `tfm-gui`, `tfm-cli`) instead of showing a blank **Base URL** input.

---

## 1. Current State & Problem

- All 32 providers under `libs/ScraperCore/` already define an internal `constexpr std::string_view kDefault*Base` constant (e.g. `https://api.themoviedb.org/3`, `https://api4.thetvdb.com/v4`, `https://www.omdbapi.com/`).
- [IScraperProvider](../libs/ScraperCore/IScraper.h) does **not** expose that default URL.
- As a result, `ScraperConfig::baseUrl` is `""` by default and every UI (`tfm-scraper-gui`, `ScraperSettingsDialog`, `tfm-cli scraper show`) shows a blank field — users cannot tell which URL will actually be called without reading source code.

---

## 2. Design & Storage Semantics

### SPI Addition (`libs/ScraperCore/IScraper.h`)

Add one backward-compatible virtual accessor to `IScraperProvider` (default `{}` so custom/test mocks continue compiling unchanged):

```cpp
/// @brief Return canonical default API base URL used when ScraperConfig::baseUrl is empty.
[[nodiscard]] virtual std::string_view defaultBaseUrl() const noexcept { return {}; }
```

### Single-Source-of-Truth Rule

- Each provider's `.cpp` keeps its `constexpr std::string_view kDefault*Base{...}` (or moves it to `kDefaultBaseUrl` inside the header/anonymous namespace) and returns it from `defaultBaseUrl()`.
- **No duplication** in UI code, JSON schemas, or lookup tables.

### Pre-Populated Display vs. Clean Persistence

| User Action | What UI Shows | What Gets Saved in `ScraperConfig::baseUrl` |
| :--- | :--- | :--- |
| Fresh / default provider | `defaultBaseUrl()` (e.g. `https://api.themoviedb.org/3`) | `""` (empty override — inherits future default updates) |
| User edits URL to custom mirror | Custom URL (e.g. `https://mirror.example/v3`) | `"https://mirror.example/v3"` |
| User clears box or restores exact `defaultBaseUrl()` | `defaultBaseUrl()` | `""` (normalized back to default) |
| User clicks **Reset Defaults** | `defaultBaseUrl()` | `""` |

This satisfies both UX ("never leave it blank — show the actual URL") and clean config semantics (never pins an old default URL in JSON on disk if a provider migrates e.g. from `v3` to `v4`).

---

## 3. Target Architecture

### ASCII Diagram: Default URL Flow

```
+-------------------------------------------------------------------------------+
|                     libs/ScraperCore (Single Source of Truth)                 |
|  IScraperProvider::defaultBaseUrl() noexcept -> std::string_view              |
|    • TmdbScraper      -> "https://api.themoviedb.org/3"                       |
|    • TvdbScraper      -> "https://api4.thetvdb.com/v4"                        |
|    • OpenSubtitles    -> kDefaultBaseUrl                                      |
|    • ... (all 32 built-in providers)                                          |
+-------------------------------------------------------------------------------+
            │                        │                        │
            ▼                        ▼                        ▼
   [tfm-scraper-gui]        [tfm-gui Qt6]            [tfm-cli]
   apps/scraper-imgui       ScraperSettingsDialog    CliAppScrape.cpp
   • Pre-fill Base URL      • Pre-fill Base URL      • `scraper show <id>`
     input with effective     input with effective     prints effective URL
     URL (no blank box)       URL + "(default)" tip    and override flag
   • Normalize == default   • Normalize == default
     back to "" on save       back to "" on save
```

### Mermaid Diagram: Load / Save Normalization

```mermaid
flowchart TD
    LOAD["Load provider config"] --> CHK{"cfg.baseUrl.empty()?"}
    CHK -->|Yes| DEF["Display provider.defaultBaseUrl()"]
    CHK -->|No| CUST["Display cfg.baseUrl"]
    DEF & CUST --> SAVE["User clicks Save"]
    SAVE --> NORM{"input.empty() OR<br/>input == defaultBaseUrl()?"}
    NORM -->|Yes| STORE_EMPTY["Save cfg.baseUrl = ''<br/>(re-display defaultBaseUrl())"]
    NORM -->|No| SSRF["validateBaseUrl(input, allowPrivate)"]
    SSRF -->|Ok| STORE_CUST["Save cfg.baseUrl = input"]
    SSRF -->|Blocked| ERR["Reject &amp; show error"]
```

---

## 4. Provider Inventory (32 Built-In Providers)

Implement `defaultBaseUrl()` in every provider class in `libs/ScraperCore/` returning its existing constant:

`AniDbScraper`, `AniListScraper`, `BsPlayerScraper`, `DeezerScraper`, `DiscogsScraper`, `FanartScraper`, `GestdownScraper`, `HdTrailersScraper`, `ImdbScraper`, `ItunesScraper`, `JimakuScraper`, `LastFmScraper`, `MalScraper`, `MdbListScraper`, `MpdbScraper`, `MusicBrainzScraper`, `NextEpisodeScraper`, `OfdbScraper`, `OmdbScraper`, `OpenSubtitlesScraper`, `PodnapisiScraper`, `RottenTomatoesScraper`, `SubdlScraper`, `SubSourceScraper`, `TheAudioDbScraper`, `TmdbScraper`, `TraktScraper`, `TvdbScraper`, `TvMazeScraper`, `WikidataScraper`, `WikipediaScraper`, `YifySubtitlesScraper`.

*(Note: verify `MalScraper` — switches between `kMalApiBase` and `kJikanApiBase` depending on API key; return `kMalApiBase` or the active mode's URL.)*

---

## 5. Tier 3 UI Integration

| Client | File | Change |
| :--- | :--- | :--- |
| **`SchemaFormModel`** (`ScraperUiCore`) | [SchemaFormModel.h](../apps/scraper-imgui/SchemaFormModel.h) / `.cpp` | Store `defaultBaseUrl_`; `load()` accepts `defaultBaseUrl`; `effectiveBaseUrl()` returns `baseUrl_.empty() ? defaultBaseUrl_ : baseUrl_`; `toConfig()` normalizes `baseUrl_ == defaultBaseUrl_` -> `""`. |
| **`tfm-scraper-gui`** | [apps/scraper-imgui/main.cpp](../apps/scraper-imgui/main.cpp) | Pre-fill `baseUrlBuf` with `form.effectiveBaseUrl()`. On **Reset Defaults**, refill with `defaultBaseUrl()`. |
| **`tfm-gui` (Qt6)** | [ScraperSettingsDialog.cpp](../apps/gui-qt/ScraperSettingsDialog.cpp) | Expose `defaultBaseUrl(providerId)` on `FileManagerController`; pre-fill `baseUrlEdit_` with effective URL; normalize back to `""` on save when equal to default. |
| **`tfm-cli`** | [CliAppScrape.cpp](../apps/cli/CliAppScrape.cpp) | In `scraper show <id>` (text + `--json`), include `defaultBaseUrl` and `effectiveBaseUrl` (never blank). |

---

## 6. Verifiable Implementation Steps

1. **Add `IScraperProvider::defaultBaseUrl()` in [IScraper.h](../libs/ScraperCore/IScraper.h):**
   - Virtual `const noexcept` returning `std::string_view` with default `{}`.
   - Verify: existing mocks and callers compile without changes.
2. **Override `defaultBaseUrl()` in all 32 providers (`libs/ScraperCore/*Scraper.{h,cpp}`):**
   - Each returns its existing `kDefault*Base` constant verbatim (zero URL duplication).
   - Verify: unit test iterates `ScraperRegistry::listAll()` and asserts every provider returns a non-empty valid `http://` or `https://` URL passing `validateBaseUrl()` (with zero heap allocations).
3. **Update `SchemaFormModel` + `tfm-scraper-gui` (`apps/scraper-imgui/`):**
   - Add `effectiveBaseUrl()` and normalize-on-save (`input == defaultBaseUrl` -> `""`).
   - Pre-fill `baseUrlBuf` on provider load and **Reset Defaults**.
   - Verify: `TestScraperImGui` covers default display, custom override persistence, editing back to default normalizing to `""`, and reset restoring `defaultBaseUrl()`.
4. **Update `tfm-cli` (`scraper show`) & `tfm-gui` (`ScraperSettingsDialog`):**
   - Print `defaultBaseUrl` / `effectiveBaseUrl` in CLI text + JSON output.
   - Pre-fill `baseUrlEdit_` in `ScraperSettingsDialog` and normalize on save.
   - Verify: `TestCliApp` covers `scraper show tmdb --json` containing `defaultBaseUrl`.
5. **Full compliance & regression gate:**
   - Verify: full `ctest`, `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.

---

## 7. Edge-Case Test Matrix

| Area | Case | Expected Result |
| :--- | :--- | :--- |
| **Registry audit** | Loop all 32 built-in providers | Every `defaultBaseUrl()` is non-empty, passes `validateBaseUrl()`, and is zero-heap/`noexcept` |
| **Load default** | `cfg.baseUrl == ""` for `tmdb` | `effectiveBaseUrl() == "https://api.themoviedb.org/3"` |
| **Save unchanged** | User saves without editing Base URL | Saved `cfg.baseUrl == ""` (not pinned to hardcoded URL) |
| **Save custom** | User sets `https://mirror.example/v3` | Saved `cfg.baseUrl == "https://mirror.example/v3"` |
| **Revert to default** | User clears box OR pastes exact `defaultBaseUrl()` | Saved `cfg.baseUrl == ""` and UI displays `defaultBaseUrl()` |
| **Reset defaults** | User clicks **Reset Defaults** | UI displays `defaultBaseUrl()`; saved `cfg.baseUrl == ""` |
| **CLI `scraper show`** | `tfm-cli scraper show tmdb --json` | Includes `"defaultBaseUrl":"https://api.themoviedb.org/3"` and `"effectiveBaseUrl"` |
| **Invalid override** | User enters `http://127.0.0.1` without `allowPrivate` | Rejected by `validateBaseUrl()` |

---

## 8. Out of Scope / Deferred

- **Secondary image/download CDNs** (e.g. `kTmdbImageBase`, `kCoverArtBase`): `defaultBaseUrl()` exposes the primary API endpoint only.
- **Migrating existing saved JSON configs:** Existing files with empty `baseUrl` automatically display `defaultBaseUrl()` with zero migration needed.
