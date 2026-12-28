# Implementation Plan: Universal / Per-Field Multi-Provider Routing (*Implemented*)

> Parent plan: [scraper_settings_plan.md](scraper_settings_plan.md) | Related: [module_configs_scrape_settings_plan.md](module_configs_scrape_settings_plan.md) | [scraper_interface_options_plan.md](scraper_interface_options_plan.md) | [gui_scraper_common_tab_plan.md](gui_scraper_common_tab_plan.md)

Additive, clean-slate plan for **Item 4 of Section 8** in [scraper_settings_plan.md](scraper_settings_plan.md): extending `MetaPolicy` / `MetaScraper` and `ScrapeSettings` so users can assign an ordered provider list to individual metadata fields (tinyMediaManager Universal Scraper parity, e.g. TMDb for `plot`, IMDb for `ratings`, Fanart for `artwork`).

---

## 1. Current State & Gap

- [MetaScraper.h](../libs/ScraperCore/MetaScraper.h#L19-L23) supports only 3 coarse groups:
  - `MetaPolicy::coreOrder` (title, originalTitle, tagline, plot, year, runtime, genres, directors, cast, ...)
  - `MetaPolicy::ratingOrder` (merged ratings)
  - `MetaPolicy::artworkOrder` (merged artwork)
- [MetaScraper.cpp](../libs/ScraperCore/MetaScraper.cpp#L23-L63) merges core fields strictly in `coreOrder` using first-non-empty semantics — it cannot route `plot` from TMDb while taking `certification` or `cast` from IMDb.
- [ModuleConfigs.h](../libs/MediaCore/ModuleConfigs.h) `ScrapeSettings` has `preferredScraper` / `fallbackScrapers` / `artworkScrapers` / `subtitleScrapers` / `trailerScrapers`, but no per-field override map.

---

## 2. Target Architecture

### ASCII Diagram: Single-Fetch Per-Field Routing

```
+-------------------------------------------------------------------------------+
|  ScrapeSettings (libs/MediaCore/ModuleConfigs.h)                              |
|    fieldProviders: map<fieldKey, vector<providerId>>                          |
|      e.g. { "plot": ["tmdb", "imdb"], "certification": ["imdb"] }             |
+-------------------------------------------------------------------------------+
                                       |
                                       v (Tier 2: buildMetaPolicy)
+-------------------------------------------------------------------------------+
|  MetaPolicy (libs/ScraperCore/MetaScraper.h)                                  |
|    coreOrder, ratingOrder, artworkOrder                                       |
|    fieldOrder: map<fieldKey, vector<providerId>>                              |
+-------------------------------------------------------------------------------+
                                       |
                                       v
+-------------------------------------------------------------------------------+
|  MetaScraper::fetchMovie() / fetchTvShow()                                    |
|    1. Union all referenced provider IDs that exist in idsByProvider           |
|    2. Fetch each unique provider AT MOST ONCE into local cache map            |
|    3. For each canonical field key (from MetadataMerge):                      |
|         pick first non-empty value in fieldOrder[key] -> fallback coreOrder   |
|    4. Merge externalIds across all succeeded providers                        |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Fetch-Once, Route-Many Pipeline

```mermaid
flowchart TD
    POL["MetaPolicy<br/>coreOrder, ratingOrder,<br/>artworkOrder, fieldOrder"]
    UNION["1. Deduplicated Provider Set<br/>intersect idsByProvider"]
    FETCH["2. Fetch Each Provider Once<br/>cache[providerId] = Entity"]
    ROUTE["3. Per-Field Selector<br/>fieldOrder[key] -> coreOrder"]
    OUT["Merged Movie / TvShow<br/>(graceful partial degradation)"]

    POL --> UNION
    UNION --> FETCH
    FETCH --> ROUTE
    ROUTE --> OUT
```

---

## 3. Exact Design Details

### 3.1 `ScrapeSettings::fieldProviders` (`libs/MediaCore/ModuleConfigs.{h,cpp}`)

```cpp
/// @brief Optional per-field ordered provider overrides keyed by ScrapeFieldMask key.
std::map<std::string, std::vector<std::string>, std::less<>> fieldProviders{};
```

- JSON representation inside `"scrape"`:
  ```json
  "fieldProviders": {
    "plot": ["tmdb", "imdb"],
    "ratings": ["imdb", "omdb"],
    "certification": ["imdb"]
  }
  ```
- Bounds on parse: max `64` field entries (`kMaxFieldProviders`), max `16` provider IDs per field (`kMaxProvidersPerField`). Reject non-object or wrong element types cleanly.
- Empty `fieldProviders` omits surprises and preserves existing `preferredScraper` + `fallbackScrapers` behavior.

### 3.2 `MetaPolicy::fieldOrder` (`libs/ScraperCore/MetaScraper.{h,cpp}`)

```cpp
struct MetaPolicy final {
    std::vector<std::string> coreOrder{};
    std::vector<std::string> ratingOrder{};
    std::vector<std::string> artworkOrder{};
    std::map<std::string, std::vector<std::string>, std::less<>> fieldOrder{};
};
```

- **Fetch-once guarantee:** Build a deduplicated `std::vector<std::string>` of provider IDs from `coreOrder`, `ratingOrder`, `artworkOrder`, and all `fieldOrder` values. Call `IMetadataScraper::fetchMovie()` / `fetchTvShow()` **at most once** per provider ID in a single `MetaScraper` invocation.
- **Canonical field keys:** Reuse the exact 29 keys from [MetadataMerge.cpp](../libs/ScraperCore/MetadataMerge.cpp#L316-L347) (`title`, `originalTitle`, `tagline`, `plot`, `year`, `runtime`, `genres`, `directors`, `cast`, `certification`, `studios`, `countries`, `spokenLanguages`, `premiered`, `status`, `ratings`, `artwork`, `externalIds`, ...).
- **Resolution order for field `k`:**
  1. Providers in `fieldOrder[k]` (in order; first non-empty wins).
  2. If still empty (or `fieldOrder` has no entry for `k`), fall back to `coreOrder` (or `ratingOrder` / `artworkOrder` for ratings/artwork).
- **Graceful partial degradation:** Unknown provider IDs, missing `idsByProvider` entries, or provider errors are skipped; return `ScraperError::Ok` if at least one provider succeeded, else last error.
- **Zero duplicate `externalIds`:** Merge external IDs across all succeeded providers regardless of field assignment.

### 3.3 Tier 2 Helper (`libs/FileManagerQt/FileManagerControllerScrape.cpp`)

- Add `buildMetaPolicy(const tfm::media::ScrapeSettings& s)` returning `tfm::scraper::MetaPolicy`:
  - `coreOrder`: `preferredScraper` (if non-empty) followed by `fallbackScrapers`.
  - `artworkOrder`: `artworkScrapers`.
  - `ratingOrder`: `fieldOrder["ratings"]` if present, else `coreOrder`.
  - `fieldOrder`: `s.fieldProviders`.

### 3.4 Optional GUI Integration (`apps/gui-qt/ScraperSettingsDialog.{h,cpp}`)

- In the Common tab's `Enabled Scrape Fields` grid, add an optional compact `QComboBox` (default `"(Default)"` plus `controller_.allScraperIds()`) next to each field checkbox — or a dedicated `"Field Routing"` mini-table. Selecting a provider writes `fieldProviders[key] = {slug}`; selecting `"(Default)"` removes the override.

---

## 4. Verifiable Execution Steps (`Step -> verify`)

1. **Add `fieldProviders` to `ScrapeSettings` (`libs/MediaCore/ModuleConfigs.{h,cpp}`)**
   - Add member, JSON write/read (`kMaxFieldProviders = 64U`, `kMaxProvidersPerField = 16U`), and strict type validation.
   - *Verify:* `TestModuleConfigs` round-trips, rejects malformed `fieldProviders`, and preserves empty-map default.

2. **Implement fetch-once per-field routing (`libs/ScraperCore/MetaScraper.{h,cpp}`)**
   - Add `MetaPolicy::fieldOrder`.
   - Fetch each unique provider ID at most once in `fetchMovie()` and `fetchTvShow()`.
   - Route each field via `resolveFieldOrder(policy, key)` with fallback to `coreOrder` (and `ratingOrder` / `artworkOrder`).
   - *Verify:* existing `TestMetaScraper` tests stay green; new unit tests verify:
     1. `plot` from `tmdb`, `certification` from `imdb`, `title` falling back to `coreOrder`.
     2. Each provider is called **at most once** even when referenced by multiple field keys.
     3. Primary field provider failure degrades gracefully to the second provider in `fieldOrder[key]`, then `coreOrder`.
     4. Unknown provider ID / empty `fieldOrder` preserves legacy merge behavior.
     5. Same routing assertions for `TvShow`.

3. **Tier 2 adapter & optional GUI wiring**
   - Add `buildMetaPolicy()` in `FileManagerControllerScrape.cpp`.
   - (Optional follow-up) Expose per-field provider dropdowns in `ScraperSettingsDialog`.
   - *Verify:* full build + `ctest` + static compliance checks green.

4. **Compliance & doc sync**
   - Run `verify_iwyu_cstdint.py`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.
   - Mark Section 8 Item 4 done in [scraper_settings_plan.md](scraper_settings_plan.md).

---

## 5. Out of Scope (Tracked Separately)

- TUI quick toggles (`scraper_settings_plan.md` Section 8 Item 5).
- Optional OS keychain `ISecretStore` (`scraper_settings_plan.md` Section 8 Item 6).
- Music per-field routing (`fetchAlbum` / `fetchArtist` / `fetchSong`) can reuse the same helper in a follow-up if needed.
