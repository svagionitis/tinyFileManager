# Implementation Plan: Wire Existing Scraper Foundations (*Implemented*)

> Parent roadmap: [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md) | Related: [per_field_provider_routing_plan.md](per_field_provider_routing_plan.md) | [gui_scraper_common_tab_plan.md](gui_scraper_common_tab_plan.md) | [secret_store_keychain_plan.md](secret_store_keychain_plan.md)

Detailed, incremental plan for **Section 2.1 ("Wire Existing Foundations")** of [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md): connecting shipped Tier 1 schemas and seams end-to-end across Tier 1, Tier 2, and Tier 3.

---

## 1. Scope (4 Concrete Workstreams)

| # | Workstream | Primary Files | Goal |
| :--- | :--- | :--- | :--- |
| **A** | `buildMetaPolicy(const ScrapeSettings&)` | [FileManagerControllerScrape.cpp](../libs/FileManagerQt/FileManagerControllerScrape.cpp) | Build `MetaPolicy` (including `fieldOrder` from `fieldProviders`) from module `ScrapeSettings`. |
| **B** | Country options in outbound URLs | [TmdbScraper.cpp](../libs/ScraperCore/TmdbScraper.cpp), [ImdbScraper.cpp](../libs/ScraperCore/ImdbScraper.cpp) | Thread `ScrapeOptions::certificationCountry` and `releaseDateCountry` into request URLs and cache keys. |
| **C** | GUI per-field provider dropdowns | [ScraperSettingsDialog.h](../apps/gui-qt/ScraperSettingsDialog.h), [ScraperSettingsDialog.cpp](../apps/gui-qt/ScraperSettingsDialog.cpp) | Let users edit `ScrapeSettings::fieldProviders` directly in the Common tab grid. |
| **D** | OS keychain drivers | `libs/ScraperCore/OsSecretStore.{h,cpp}`, `CMakeLists.txt` | Add `WinSecretStore` (Win32 `CredWriteW`/`CredReadW`/`CredDeleteW`) and opt-in `LibSecretStore` (`-DTFM_ENABLE_LIBSECRET=ON`), returning `NullSecretStore` otherwise. |

---

## 2. Target Architecture

### ASCII Diagram: End-to-End Foundation Wiring

```
+-------------------------------------------------------------------------------+
|  Tier 3: apps/gui-qt (ScraperSettingsDialog Common tab)                       |
|    29-key field grid: [x] Plot  [tmdb v]  |  [x] Certification  [imdb v]      |
|    -> writes ScrapeSettings::fieldProviders                                   |
+-------------------------------------------------------------------------------+
                                       |
                                       v
+-------------------------------------------------------------------------------+
|  Tier 2: libs/FileManagerQt (FileManagerControllerScrape.cpp)                 |
|    - buildMetaPolicy(ScrapeSettings) -> MetaPolicy { core, rating, art, field}|
|    - buildScrapeOpts(ScrapeSettings) -> ScrapeOptions { lang, cert, release } |
|    - Attaches createOsSecretStore() to ScraperConfigStore                     |
+-------------------------------------------------------------------------------+
                                       |
                                       v
+-------------------------------------------------------------------------------+
|  Tier 1: libs/ScraperCore                                                     |
|    - TmdbScraper / ImdbScraper: use opts.releaseDateCountry & certCountry     |
|      (included in cacheKey to avoid cross-country cache pollution)            |
|    - OsSecretStore: WinSecretStore (_WIN32) | LibSecretStore (opt-in) | Null  |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Request & Secret Wiring

```mermaid
flowchart TD
    GUI["ScraperSettingsDialog<br/>fieldProviders dropdowns"] --> SS["ScrapeSettings<br/>(Movies/TvShows/Music)"]
    SS --> TIER2["FileManagerControllerScrape<br/>buildMetaPolicy() &amp; buildScrapeOpts()"]
    TIER2 --> META["MetaScraper<br/>(fieldOrder + coreOrder)"]
    TIER2 --> PROV["TmdbScraper / ImdbScraper<br/>region + certCountry + cacheKey"]
    TIER2 --> STORE["ScraperConfigStore<br/>setSecretStore(osStore)"]
    STORE --> WIN["WinSecretStore (_WIN32)"]
    STORE --> LIN["LibSecretStore (TFM_ENABLE_LIBSECRET)"]
    STORE --> NULL["NullSecretStore (fallback)"]
```

---

## 3. Exact Design per Workstream

### A. `buildMetaPolicy()` & `buildScrapeOpts()` (`libs/FileManagerQt/FileManagerControllerScrape.cpp`)

- Free helpers in `tfm::qt` anonymous namespace (or tiny static helper exposed for unit testing):
  - `buildMetaPolicy(const tfm::media::ScrapeSettings& s)`:
    - `coreOrder`: `s.preferredScraper` (if non-empty) followed by deduplicated `s.fallbackScrapers`.
    - `artworkOrder`: `s.artworkScrapers`.
    - `ratingOrder`: `s.fieldProviders.at("ratings")` when present and non-empty, else `coreOrder`.
    - `fieldOrder`: `s.fieldProviders`.
  - `buildScrapeOpts(const tfm::media::ScrapeSettings& s)`:
    - `language`: `LanguageCode::create(s.language).value_or(LanguageCode::english())`.
    - `certificationCountry`: `s.certificationCountry`.
    - `releaseDateCountry`: `s.releaseDateCountry`.
- Keep `FileManagerControllerScrape.cpp` creating `ScraperConfigStore` through a single helper `makeConfigStore()` that attaches the controller-owned `osSecretStore_` (if non-null).

### B. Country Options in Outbound URLs (`TmdbScraper.cpp`, `ImdbScraper.cpp`)

- In `TmdbScraper::fetchMovie()`:
  - Resolve `region = opts.releaseDateCountry` (when non-empty).
  - Append `&region=` + `urlEncode(region)` when non-empty.
  - Include `region` in `cacheKey` (`"tmdb:movie:" + langStr + ":" + region + ":" + extId.id`) so `US` and `DE` results never collide in `ResponseCache`.
- In `TmdbScraper::fetchTvShow()` / `search()`:
  - Preserve existing query params; only append `&region=` when `opts.releaseDateCountry` is non-empty and include it in `cacheKey`.
- Validate country code length/ASCII (`2` uppercase ASCII letters or empty) before appending to URLs (rejects injection chars cleanly).

### C. GUI Per-Field Provider Dropdowns (`ScraperSettingsDialog.{h,cpp}`)

- Keep the existing 29-key checkbox grid (`fieldChecks_`).
- Pair each checkbox with a compact `QComboBox` (`fieldProviderCombos_[key]`):
  - Index 0: `"(Default)"` (empty user data).
  - Subsequent entries: `controller_.allScraperIds()`.
- `loadCommon()`: if `s.fieldProviders[key]` is non-empty, select its first provider slug (preserve full priority list when unchanged if user leaves the combo untouched, or replace with `{slug}` on explicit change).
- `saveCommon()`: write `fieldProviders[key] = {slug}` for non-default selections; omit `"(Default)"` entries.
- `objectName`: `field_provider_<key>` for deterministic Qt unit tests.

### D. OS Keychain Drivers (`libs/ScraperCore/OsSecretStore.{h,cpp}`)

- Factory:
  ```cpp
  [[nodiscard]] std::unique_ptr<ISecretStore> createOsSecretStore();
  ```
- **`_WIN32` (`WinSecretStore`):**
  - Uses `<wincred.h>` (`CredReadW`, `CredWriteW`, `CredDeleteW`) with `CRED_TYPE_GENERIC`, target `"tinyFileManager/" + key`, `CRED_PERSIST_LOCAL_MACHINE`.
  - Validates keys with `isValidSecretKey()`, bounds secret length to `4096U` bytes, calls `CredFree()` on read buffers, and links `advapi32` in `libs/ScraperCore/CMakeLists.txt` (`if(WIN32)`).
- **`TFM_ENABLE_LIBSECRET` (opt-in CMake option, default `OFF`):**
  - Uses `libsecret` sync API when explicitly enabled on Linux; otherwise returns `NullSecretStore`.
- **Fallback:** returns `NullSecretStore` cleanly on unsupported platforms.

---

## 4. Verifiable Execution Steps (`Step -> verify`)

1. **Workstream B: `TmdbScraper` country URL + cache key**
   - Update `TmdbScraper.cpp` (`fetchMovie` / `search`), sanitize 2-letter ISO code.
   - *Verify:* `RecordingHttpClient` unit test confirms `&region=DE` is sent and `US` vs `DE` use distinct cache keys; invalid country code (e.g. `"US&evil=1"`) is ignored.

2. **Workstream A: `buildMetaPolicy()` & `buildScrapeOpts()` in `FileManagerControllerScrape.cpp`**
   - Add helpers and `makeConfigStore()`.
   - *Verify:* unit test confirms `preferredScraper` + `fallbackScrapers` dedup order, `ratingOrder` override, `fieldOrder` copy, and `ScrapeOptions` country/language mapping.

3. **Workstream C: GUI per-field provider dropdowns in `ScraperSettingsDialog.{h,cpp}`**
   - Add `fieldProviderCombos_` and wire load/save/reset.
   - *Verify:* `ScraperSettingsDialog` test verifies selecting `"imdb"` for `certification` persists `fieldProviders["certification"] == {"imdb"}` and reset clears it.

4. **Workstream D: `OsSecretStore.{h,cpp}` (`WinSecretStore` + `NullSecretStore` fallback)**
   - Implement factory, register in `libs/ScraperCore/CMakeLists.txt`, link `advapi32` on `WIN32`.
   - *Verify:* unit tests verify `isValidSecretKey()` rejection on `WinSecretStore` and `createOsSecretStore()` returns non-null cleanly on all platforms.

5. **Static compliance & doc sync**
   - Run `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.
   - Mark Section 2.1 items complete in [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md).

---

## 5. Out of Scope

- Circuit breaker, `Retry-After`, persistent/negative cache, and parallel fan-out (`scraper_enhancements_roadmap.md` Section 2.2).
- `baseUrl` SSRF guard, secret zeroize, and POSIX `0600` mode (`scraper_enhancements_roadmap.md` Section 2.3).
