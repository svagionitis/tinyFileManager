# Implementation Plan: Fix Missing Providers in `tfm-gui` Scraper Settings (*Implemented*)

> Related: [qt_gui_parity_plan.md](qt_gui_parity_plan.md) | [scraper_ui_parity_and_gaps.md](scraper_ui_parity_and_gaps.md)

---

## 1. Root Cause Analysis

In [apps/gui-qt/main.cpp](../apps/gui-qt/main.cpp), **`tfm::scraper::ScraperRegistry` is never instantiated, populated, or attached to `FileManagerController`:**

```cpp
tfm::qt::FileManagerController controller{fs};
if (http) {
    controller.setHttpClient(http.get());
}
// MISSING: ScraperRegistry registry{};
//          registry.registerBuiltins(*http, ...);
//          controller.setScraperRegistry(&registry);
```

Because `FileManagerController::scraperRegistry_` stays `nullptr` for the entire lifetime of `tfm-gui`:
- [FileManagerControllerScrape.cpp](../libs/FileManagerQt/FileManagerControllerScrape.cpp): `allScraperIds()` immediately returns `{}` when `scraperRegistry_ == nullptr`.
- [ScraperSettingsDialog.cpp](../apps/gui-qt/ScraperSettingsDialog.cpp):
  - **Providers** tab: `providerList_->addItems(controller_.allScraperIds())` is completely empty.
  - **Common** tab: `preferredCombo_` and per-field provider dropdowns are empty.
  - **Doctor** tab: `runScraperDoctor()` emits `(0, 0)` immediately (`No providers available`).
- Interactive scraping, `fetchEpisodeGroups()`, `fetchMovieSet()`, artwork search, subtitle search, and trailer search are all non-functional.

**Why existing tests did not catch this:** All tests under `tests/FileManagerQtTests/` construct `FileManagerController` directly and call `ctrl.setScraperRegistry(&reg)` manually — `apps/gui-qt/main.cpp` startup wiring is never exercised.

### Secondary Startup Wiring Gaps Found in `apps/gui-qt/main.cpp`

1. **`NullHttpClient` fallback missing:** If built with `-DTFM_ENABLE_CURL=OFF` (or no HTTP backend), `makeHttpClient()` returns `nullptr`. Calling `registry.registerBuiltins(*http, ...)` requires a non-null `IHttpClient&`; falling back to `NullHttpClient` ensures all 32 providers still register and display cleanly in the UI.
2. **`HttpClientConfig::onLog` not wired:** The **HTTP Log** tab added in [qt_gui_parity_plan.md](qt_gui_parity_plan.md) stays empty until `onLog` forwards redacted `HttpLogEvent`s to `controller.recordHttpLog(ev)` via `QPointer` + `Qt::QueuedConnection`.
3. **Persistent HTTP cache not attached:** `controller.attachHttpCache(...)` is not called at startup (`<configDir>/http_cache.sqlite`), unlike `tfm-tui` and `tfm-scraper-gui`.
4. **Saved provider configs not loaded at startup:** `registerBuiltins()` constructs providers with default config; `ScraperSettingsDialog` loads each provider's config when selected, and doctor/scraping should also work with saved configs from `dataDir/scrapers`.

---

## 2. Target Startup & Lifetime Architecture

### ASCII Diagram: Correct Object Construction & Teardown Order

```
+-------------------------------------------------------------------------------+
|  [apps/gui-qt/main.cpp]                                                       |
|                                                                               |
|  1. QApplication app                                                          |
|  2. LocalFileSystem fs                                                        |
|  3. QPointer<FileManagerController> ctrlRef  (assigned in step 6)             |
|  4. std::unique_ptr<IHttpClient> http                                         |
|       • onLog -> if (ctrlRef) QMetaObject::invokeMethod(..., QueuedConnection)|
|       • fallback to NullHttpClient if makeHttpClient() returns nullptr        |
|  5. ScraperRegistry registry                                                  |
|       • registry.registerBuiltins(*http, nullptr, &controller.responseCache())|
|         (or register with ResponseCache owned alongside registry)             |
|  6. FileManagerController controller{fs}                                      |
|       • ctrlRef = &controller                                                 |
|       • controller.setHttpClient(http.get())                                  |
|       • controller.setScraperRegistry(&registry)                              |
|       • controller.attachHttpCache(configDir + "/http_cache.sqlite")          |
|  7. MainWindow window{controller} -> window.show() -> app.exec()              |
|  8. Teardown (before registry/http unwind):                                   |
|       • controller.setScraperRegistry(nullptr)                                |
|       • controller.setHttpClient(nullptr)                                     |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Call Path After Fix

```mermaid
flowchart TD
    MAIN["apps/gui-qt/main.cpp"] --> HTTP["makeHttpClient(httpCfg)<br/>(fallback: NullHttpClient)"]
    MAIN --> REG["ScraperRegistry::registerBuiltins(*http, nullptr, &amp;cache)"]
    MAIN --> CTRL["FileManagerController"]
    REG -->|"setScraperRegistry(&amp;registry)"| CTRL
    HTTP -->|"setHttpClient(http.get())"| CTRL
    CTRL -->|"allScraperIds() -> 32 slugs"| DLG["ScraperSettingsDialog"]
    DLG --> PROV["Providers Tab (all 32 listed)"]
    DLG --> COMM["Common Tab (preferred &amp; field combos)"]
    DLG --> DOC["Doctor Tab (Check All -> 32 rows)"]
    HTTP -.->|"onLog (QueuedConnection)"| LOG["HTTP Log Tab"]
```

---

## 3. Minimal Code Changes

### 3.1 `apps/gui-qt/main.cpp`
- Include `"NullHttpClient.h"`, `"PlatformPaths.h"`, `"ResponseCache.h"`, `"ScraperRegistry.h"`, `"SqliteResponseCacheStore.h"`, `<QMetaObject>`, `<QPointer>`, `<QString>`.
- Construct `httpLog` callback via `QPointer<tfm::qt::FileManagerController>` (copied safely into `onLog`, invoking `recordHttpLog(ev)` with `Qt::QueuedConnection` so background libcurl threads never mutate Qt containers directly).
  - **Safety invariant:** Copy `HttpLogEvent` strings into `std::string` / `QString` *before* posting the queued lambda, because `ev.method`, `ev.host`, and `ev.error` are non-owning `std::string_view`s!
- Fall back to `std::make_unique<tfm::scraper::NullHttpClient>()` if `makeHttpClient()` returns `nullptr`.
- Construct `tfm::scraper::ResponseCache responseCache{}` + `SqliteResponseCacheStore` (`configDir + "/http_cache.sqlite"`), open and attach if available.
- Construct `tfm::scraper::ScraperRegistry registry{}` and call `registry.registerBuiltins(*http, nullptr, &responseCache)`.
- Call `controller.setScraperRegistry(&registry)` and `controller.attachHttpCache(...)` (using the same DB path so cache readout/Prune/Clear work in `ScraperSettingsDialog`).
- Before returning from `main()`, clear `controller.setScraperRegistry(nullptr)` and `controller.setHttpClient(nullptr)` to guarantee zero dangling pointers during stack unwind.

### 3.2 Existing Helper in `libs/FileManagerQt/FileManagerController.h`
- `[[nodiscard]] tfm::scraper::ResponseCache* responseCache() noexcept` **already exists** on `FileManagerController` (returns `&responseCache_`).
- Reused directly in `apps/gui-qt/main.cpp`: `registry.registerBuiltins(*http, nullptr, controller.responseCache())`, sharing the exact same L1+L2 cache that **Prune** / **Clear** buttons manage, with `controller.setScraperRegistry(nullptr)` called before `main()` unwinds.

### 3.3 `apps/gui-qt/ScraperSettingsDialog.cpp`
- No structural change needed once `allScraperIds()` returns the 32 slugs.
- Auto-select row `0` in `providerList_` when non-empty (if not already selected) so the form shows a provider immediately upon opening the **Providers** tab instead of a blank right pane.

---

## 4. Regression & Edge-Case Tests (`tests/FileManagerQtTests/`)

Add a focused test in `tests/FileManagerQtTests/TestMainWindow.cpp`:
1. **`ScraperSettingsDialogListsAllBuiltInProvidersAndSelectsFirst`:**
   - Registers all 32 built-in providers using `NullHttpClient` + `ScraperRegistry::registerBuiltins()` + `ctrl.setScraperRegistry(&reg)`.
   - Asserts `providerList->count() == 32`, `preferredCombo->count() >= 32`, `"tmdb"` is present, selecting `"tmdb"` displays non-empty `baseUrlEdit` (`https://api.themoviedb.org/3`) and interactive alternate-server checkbox.
2. **Offline / `nullptr` registry safety:**
   - Existing behavior when `scraperRegistry_ == nullptr` remains safe (returns empty list, zero crash).
3. **HTTP log cross-thread copy invariant:**
   - Verify `HttpLogEvent` views are copied into owning `QString` values before queued dispatch (unit test with temporary stack `std::string` cleared immediately after `recordHttpLog()`).

---

## 5. Verifiable Implementation Steps

1. **Add `responseCache()` accessor to `FileManagerController` (non-breaking) and wire `main.cpp`:**
   - Register all 32 built-ins, attach `NullHttpClient` fallback, wire `onLog` with `QPointer` + `Qt::QueuedConnection` (owning string copies), attach `http_cache.sqlite`, and clear pointers before exit.
   - Verify: `tfm-gui` builds with zero warnings and lists all 32 providers in **Providers** tab.
2. **Auto-select first provider in `ScraperSettingsDialog` when `providerList_` is non-empty:**
   - Verify: opening **Providers** immediately populates the right-hand form.
3. **Add unit test in `tests/FileManagerQtTests/TestMainWindow.cpp`:**
   - Verify: `QT_QPA_PLATFORM=offscreen ctest --test-dir /tmp/tfm-build-qt -R FileManagerQt --output-on-failure` passes `100%`.
4. **Run static compliance checks & mark plan implemented:**
   - `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.
