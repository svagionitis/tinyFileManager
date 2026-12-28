# Implementation Plan: GUI Common Tab Parity (`ScraperSettingsDialog`) (*Implemented*)

> Parent plan: [scraper_settings_plan.md](scraper_settings_plan.md) | Related: [module_configs_scrape_settings_plan.md](module_configs_scrape_settings_plan.md) | [scraper_interface_options_plan.md](scraper_interface_options_plan.md)

Clean-slate implementation plan for **Item 3 of Section 8** in [scraper_settings_plan.md](scraper_settings_plan.md): adding a **Common** tab to [ScraperSettingsDialog](../apps/gui-qt/ScraperSettingsDialog.h) exposing per-module `ScrapeSettings` (`MoviesConfig`, `TvShowsConfig`, `MusicConfig`) alongside the existing dynamic **Providers** tab.

---

## 1. Current State & Exact Gap

### 1.1 Current `ScraperSettingsDialog`

- [ScraperSettingsDialog.cpp](../apps/gui-qt/ScraperSettingsDialog.cpp) currently renders **only** the per-provider dynamic form (no `QTabWidget`).
- There is **no UI** for editing `ScrapeSettings` on `MoviesConfig`, `TvShowsConfig`, or `MusicConfig`.
- `FileManagerController` already provides all required persistence hooks ([FileManagerController.h](../libs/FileManagerQt/FileManagerController.h#L404-L428)):
  - `moviesConfig()` / `updateMoviesConfig(const MoviesConfig&)`
  - `tvShowsConfig()` / `updateTvShowsConfig(const TvShowsConfig&)`
  - `musicConfig()` / `updateMusicConfig(const MusicConfig&)`

### 1.2 Target Field Coverage (from `ScrapeSettings` in `ModuleConfigs.h`)

| Section | Field | Widget | Notes |
| :--- | :--- | :--- | :--- |
| **Module Scope** | *(Movies / TV Shows / Music)* | `QComboBox` (`moduleCombo_`) | Switches which `ScrapeSettings` is loaded/saved |
| **Providers** | `preferredScraper` | `QComboBox` | Populated from `controller_.allScraperIds()` (plus empty entry) |
| | `fallbackScrapers` | `QLineEdit` (comma-separated) | Trimmed, deduplicated slugs |
| | `artworkScrapers` | `QLineEdit` (comma-separated) | Trimmed slugs |
| | `subtitleScrapers` | `QLineEdit` (comma-separated) | Trimmed slugs |
| | `trailerScrapers` | `QLineEdit` (comma-separated) | Trimmed slugs |
| **Localization & Match** | `language` | `QComboBox` (editable) | Common ISO 639-1 list (`en`, `de`, `fr`, `es`, `it`, `ja`, `el`, ...) |
| | `certificationCountry` | `QLineEdit` | ISO 3166-1 alpha-2 (default `"US"`) |
| | `releaseDateCountry` | `QLineEdit` | Optional ISO 3166-1 alpha-2 override |
| | `minMatchScore` | `QDoubleSpinBox` | Range `[0.00, 1.00]`, step `0.05`, default `0.75` |
| | `enableFallback` | `QCheckBox` | Default `true` |
| | `overwritePolicy` | `QComboBox` | `KeepExisting`, `OverwriteSelected`, `ForceOverwrite` |
| **Ratings & Titles** | `fetchAllRatings` | `QCheckBox` | Default `true` |
| | `ratingSources` | `QLineEdit` (comma-separated) | E.g. `imdb, tmdb, rotten_tomatoes, metacritic` |
| | `capitalizeTitles` | `QCheckBox` | Default `false` |
| **Artwork & Subtitles** | `artworkLanguages` | `QLineEdit` (comma-separated) | Default `en` |
| | `preferTextlessFanart` | `QCheckBox` | Default `true` |
| | `subtitleLanguages` | `QLineEdit` (comma-separated) | Default `en` (empty for Music) |
| | `autoDownloadSubtitles` | `QCheckBox` | Default `false` |
| **Enabled Fields** | `enabledFields` | 3-column `QCheckBox` grid | All 29 canonical keys from [MetadataMerge.cpp](../libs/ScraperCore/MetadataMerge.cpp#L316-L347) + `Select All` / `Clear` buttons |

---

## 2. Target UI Architecture

### ASCII Diagram: Tabbed `ScraperSettingsDialog`

```
+-------------------------------------------------------------------------------+
|  Scraper Settings                                                     [x]     |
|  +-----------+---------------+                                                |
|  |  Common   |   Providers   |                                                |
|  +-----------+-------------------------------------------------------------+  |
|  | Module: [ Movies v ]                                                    |  |
|  |                                                                         |  |
|  | [Providers]     Preferred / Fallback / Artwork / Subtitle / Trailer     |  |
|  | [Localization]  Language, Cert Country, Release Country, Match Score,   |  |
|  |                 Enable Fallback, Overwrite Policy                       |  |
|  | [Ratings]       Fetch All Ratings, Rating Sources, Capitalize Titles    |  |
|  | [Media]         Artwork Langs, Prefer Textless Fanart,                  |  |
|  |                 Subtitle Langs, Auto-Download Subtitles                 |  |
|  | [Fields]        [x] Title   [x] Original Title   [x] Plot ... (29 keys) |  |
|  |                 [Select All]  [Clear All]                               |  |
|  +-------------------------------------------------------------------------+  |
|                                     [Reset to Defaults]   [Save]   [Close]    |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Dialog Wiring

```mermaid
flowchart TD
    DLG["ScraperSettingsDialog (QTabWidget)"]
    TAB0["Tab 0: Common"]
    TAB1["Tab 1: Providers"]
    MOD["moduleCombo_<br/>Movies / TV Shows / Music"]
    CTRL["FileManagerController"]
    MC["moviesConfig() / updateMoviesConfig()"]
    TC["tvShowsConfig() / updateTvShowsConfig()"]
    MUC["musicConfig() / updateMusicConfig()"]
    STORE["ScraperConfigStore<br/>load / save / reset"]

    DLG --> TAB0
    DLG --> TAB1
    TAB0 --> MOD
    MOD --> CTRL
    CTRL --> MC & TC & MUC
    TAB1 --> STORE
```

---

## 3. Design & Safety Rules

- **Minimal blast radius:** Modify only [ScraperSettingsDialog.h](../apps/gui-qt/ScraperSettingsDialog.h), [ScraperSettingsDialog.cpp](../apps/gui-qt/ScraperSettingsDialog.cpp), and [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp) (or a dedicated test in `TestMainWindow.cpp`). Zero changes needed to Tier 1 or Tier 2.
- **CSV helper:** Single small anonymous-namespace helper `splitCsv(const QString&)` / `joinCsv(const std::vector<std::string>&)` that trims whitespace, skips empty tokens, and deduplicates preserving order.
- **Uniform item sizes:** Set `setUniformItemSizes(true)` on `providerList_` and any dynamically created `QListWidget` (project performance invariant).
- **Empty `enabledFields` convention:** When **all 29** checkboxes are checked (or when saving with none explicitly restricted), store an explicit list when a subset is selected and empty vector when all are selected (matching `ScrapeSettings` defaults and `MetadataMerge` semantics).
- **Explicit save/reset semantics:**
  - `Save` saves the **active tab**:
    - On **Common**: updates only the currently selected module (`Movies` / `TV Shows` / `Music`) via `controller_.update*Config()`, preserving all non-scrape fields (`dataSources`, `nfo*`, `renamer*`, `scan*`).
    - On **Providers**: existing `saveScraperConfig()` behavior unchanged.
  - `Reset to Defaults`:
    - On **Common**: resets the currently selected module's `scrape` block to `ScrapeSettings::defaultMovies()` / `defaultTvShows()` / `defaultMusic()`, persists via `update*Config()`, and reloads widgets.
    - On **Providers**: existing `resetScraperConfig()` behavior unchanged.
- **Function names `< 30` chars**, `{}` initialization, `[[nodiscard]]` on helpers, ASCII-only comments.

---

## 4. Verifiable Execution Steps (`Step -> verify`)

1. **Add `QTabWidget` shell & Common tab widgets (`ScraperSettingsDialog.{h,cpp}`)**
   - Wrap the existing provider layout inside Tab 1 (`"Providers"`).
   - Add Tab 0 (`"Common"`) inside a `QScrollArea` with all controls from Section 1.2.
   - Add `setUniformItemSizes(true)` to `providerList_` and dynamic multi-select `QListWidget`s.
   - *Verify:* `GuiQtCore` compiles cleanly with zero warnings.

2. **Wire load / save / reset for Common tab (`ScraperSettingsDialog.cpp`)**
   - Implement `loadCommon(int moduleIdx)`, `saveCommon()`, `resetCommon()`, `setAllFields(bool checked)`.
   - Dispatch `onSaveClicked()` / `onResetClicked()` based on `tabs_->currentIndex()`.
   - Update window title to `"Scraper Settings"` and resize to `780 x 560`.
   - *Verify:* `tfm-gui` builds cleanly; switching modules preserves each module's own `ScrapeSettings`.

3. **Add unit & edge-case tests (`tests/FileManagerQtTests/TestMainWindow.cpp`)**
   - Test 1: Dialog exposes both `"Common"` and `"Providers"` tabs; `providerList_` has `uniformItemSizes() == true`.
   - Test 2: Common tab loads defaults for Movies (`"tmdb"`), TV Shows (`"tvdb"`), and Music (`"musicbrainz"`).
   - Test 3: Editing `certificationCountry`, `releaseDateCountry`, `minMatchScore`, `overwritePolicy`, `ratingSources`, `artworkLanguages`, `subtitleLanguages`, and a subset of `enabledFields`, then clicking `Save`, persists cleanly through `controller_.moviesConfig().scrape` without altering unrelated fields (`renamerFolderPattern`, `dataSources`).
   - Test 4: CSV edge cases (`" imdb , , tmdb , imdb "` -> `{"imdb", "tmdb"}`).
   - Test 5: `Reset to Defaults` on Common tab restores `ScrapeSettings::defaultMovies()` and updates UI widgets.
   - *Verify:* `TestFileManagerQt` passes 100%.

4. **Compliance & doc sync**
   - Run `verify_function_lengths.py`, `verify_relative_paths.py --strict`, and mark Section 8 Item 3 complete in [scraper_settings_plan.md](scraper_settings_plan.md).
   - *Verify:* zero errors.

---

## 5. Out of Scope (Tracked Separately)

- Per-field multi-provider routing (`scraper_settings_plan.md` Section 8 Item 4).
- TUI quick toggles (`scraper_settings_plan.md` Section 8 Item 5).
- Optional OS keychain `ISecretStore` (`scraper_settings_plan.md` Section 8 Item 6).
