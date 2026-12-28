# Implementation Plan: TUI Scraper Settings Parity (`tfm-tui`) (*Implemented*)

> Parent plan: [scraper_settings_plan.md](scraper_settings_plan.md) | Related: [module_configs_scrape_settings_plan.md](module_configs_scrape_settings_plan.md) | [gui_scraper_common_tab_plan.md](gui_scraper_common_tab_plan.md)

Focused, minimal plan for **Item 5 of Section 8** in [scraper_settings_plan.md](scraper_settings_plan.md): adding quick `overwritePolicy` / `language` toggles and a **redacted read-only provider config summary** to `tfm-tui`'s existing settings modal (`TuiModalKind::ScanSettings`).

---

## 1. Current State & Exact Gap

- [TuiState.cpp](../apps/tui/TuiState.cpp#L736-L747) opens `TuiModalKind::ScanSettings` on `c` with 7 rows (`0..6`): compare variant, concurrency mode, `probeMediaOnScan`, and `NfoDialect`.
- [TuiActions.cpp](../apps/tui/TuiActions.cpp#L851-L860) `TuiActions::saveSettings()` persists `scanSettings`, `mediaScanSettings`, and `MoviesConfig::nfoFormat` — it does **not** touch `MoviesConfig::scrape.overwritePolicy` or `MoviesConfig::scrape.language`.
- [TuiApp.cpp](../apps/tui/TuiApp.cpp#L91-L92) loads `scanSettings` and `mediaScanSettings` from `workspace_` on startup, but does not seed `overwritePolicy` or `scrapeLanguage`.
- There is no read-only view of configured scraper providers inside `tfm-tui`.

---

## 2. Target Design

### ASCII Diagram: Extended `ScanSettings` Modal & Redacted Summary

```
+-------------------------------------------------------------------------------+
|  [Scan Settings modal] (hotkey 'c')                                           |
|    0. Compare: File Time and Size                                             |
|    1. Compare: File Size Only                                                 |
|    2. Compare: File Content (SHA-256)                                         |
|    3. Threads: Auto by Device                                                 |
|    4. Threads: Fixed                                                          |
|    5. Probe Media on Scan: ON/OFF                                             |
|    6. Cycle NFO Dialect (Kodi17/Kodi16/Jellyfin/Plex/MediaPortal)             |
|    7. Cycle Overwrite Policy: keep_existing | overwrite_selected | force      |
|    8. Cycle Scrape Language: en -> de -> fr -> es -> it -> ja -> el -> en     |
|    9. Provider Config Summary (read-only, secrets redacted)                   |
+-------------------------------------------------------------------------------+
                                       |
         +-----------------------------+-----------------------------+
         v (Rows 7 & 8)                                              v (Row 9)
+-----------------------------------------+    +--------------------------------+
|  TuiPendingAction::SaveSettings         |    |  TuiPendingAction::ShowScrapers|
|    -> TuiActions::saveSettings()        |    |    -> TuiActions::listScrapers |
|    -> mc.scrape.overwritePolicy         |    |    -> Read-only Diagnostics    |
|    -> mc.scrape.language                |    |       modal (<SET> / <EMPTY>)  |
+-----------------------------------------+    +--------------------------------+
```

### Mermaid Diagram: TUI Settings & Summary Flow

```mermaid
flowchart TD
    KEY["Hotkey 'c'"] --> MODAL["TuiModalKind::ScanSettings<br/>Rows 0..9"]
    MODAL -->|Row 7| POL["Cycle overwritePolicy<br/>keep_existing / overwrite_selected / force_overwrite"]
    MODAL -->|Row 8| LANG["Cycle scrapeLanguage<br/>en/de/fr/es/it/ja/el"]
    MODAL -->|Row 9| SUM["TuiPendingAction::ShowScrapers"]
    POL & LANG --> SAVE["TuiActions::saveSettings()<br/>workspace->setMoviesConfig(mc)"]
    SUM --> LIST["TuiActions::showScraperCfg()<br/>Redacted provider lines"]
```

---

## 3. Exact Edits & Safety Rules

- **Zero Qt, pure C++17**, function names `< 30` chars, `{}` initialization, `[[nodiscard]]`.
- **No secret leakage:** The provider summary prints only `id`, schema option count, `apiKey=<SET|EMPTY>`, and `baseUrl` (when non-empty). Never print raw `apiKey` or `ScraperOptionType::Secret` values.
- **Exact files touched:**
  1. [TuiTypes.h](../apps/tui/TuiTypes.h):
     - Add `tfm::media::ScrapeOverwritePolicy overwritePolicy{tfm::media::ScrapeOverwritePolicy::KeepExisting};` and `std::string scrapeLanguage{"en"};` to `TuiState`.
     - Add `ShowScrapers` to `TuiPendingAction`.
  2. [TuiApp.cpp](../apps/tui/TuiApp.cpp):
     - On workspace load, seed `state_.overwritePolicy` and `state_.scrapeLanguage` from `workspace_->moduleConfigs().movies.scrape`.
     - Dispatch `TuiPendingAction::ShowScrapers` to `TuiActions::showScraperCfg(state_, actionCtx_)`.
  3. [TuiState.cpp](../apps/tui/TuiState.cpp):
     - Append rows 7, 8, and 9 to `TuiModalKind::ScanSettings`.
     - Row 7 cycles `KeepExisting -> OverwriteSelected -> ForceOverwrite -> KeepExisting` and triggers `SaveSettings`.
     - Row 8 cycles `{"en", "de", "fr", "es", "it", "ja", "el"}` (unknown current value resets cleanly to `"en"`) and triggers `SaveSettings`.
     - Row 9 triggers `TuiPendingAction::ShowScrapers`.
  4. [TuiActions.h](../apps/tui/TuiActions.h) / [TuiActions.cpp](../apps/tui/TuiActions.cpp):
     - Update `saveSettings()` to write `mc.scrape.overwritePolicy` and `mc.scrape.language`.
     - Add `showScraperCfg(TuiState&, TuiActionContext&)` populating a read-only `TuiModalKind::Diagnostics` modal with one redacted summary line per registered provider (plus `ScraperConfigStore` `<SET>`/`<EMPTY>` status when `dataDir` is set).
  5. [TestTuiParity.cpp](../tests/CliTuiTests/TestTuiParity.cpp):
     - Add unit & edge-case tests verifying:
       1. Row 7 cycles all 3 `overwritePolicy` values and persists to `MoviesConfig::scrape.overwritePolicy`.
       2. Row 8 cycles `scrapeLanguage` (including unknown initial value -> `"en"`) and persists to `MoviesConfig::scrape.language`.
       3. Row 9 opens read-only provider summary with **secrets redacted** (raw API key never appears in `modalLines`).
       4. Missing `workspace` / `scraperRegistry` produces a safe status message without crashing.

---

## 4. Verifiable Execution Steps (`Step -> verify`)

1. **Extend `TuiTypes.h` & seed state in `TuiApp.cpp`**
   - *Verify:* `TuiCore` compiles cleanly.
2. **Add rows 7..9 in `TuiState.cpp` and actions in `TuiActions.{h,cpp}`**
   - *Verify:* `tfm-tui` compiles cleanly with zero warnings.
3. **Add unit & edge-case tests in `TestTuiParity.cpp`**
   - *Verify:* `ctest --test-dir build -C RelWithDebInfo --output-on-failure -R "TestTui"` passes 100%.
4. **Compliance & doc sync**
   - Run `verify_iwyu_cstdint.py`, `verify_function_lengths.py`, `verify_relative_paths.py --strict`.
   - Mark Section 8 Item 5 done in [scraper_settings_plan.md](scraper_settings_plan.md).

---

## 5. Out of Scope (Tracked Separately)

- Optional OS keychain `ISecretStore` (`scraper_settings_plan.md` Section 8 Item 6).
- Full interactive editing of per-provider options in TUI (handled by `tfm-cli scraper config set` and `tfm-gui` `ScraperSettingsDialog`).
