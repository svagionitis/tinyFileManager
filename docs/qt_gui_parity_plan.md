# Implementation Plan: `tfm-gui` (Qt6) Scraper Parity Fixes (*Sections 3.1–3.4 Implemented*)

> Parent audit: [scraper_ui_parity_and_gaps.md](scraper_ui_parity_and_gaps.md) | Related: [imgui_gap_closure_plan.md](imgui_gap_closure_plan.md) | [imgui_http_log_cache_doctor_plan.md](imgui_http_log_cache_doctor_plan.md) | [imgui_pins_retry_tab_plan.md](imgui_pins_retry_tab_plan.md)

Focused implementation plan for the **real** remaining partial and missing scraper features in Tier 2 (`libs/FileManagerQt`) and Tier 3 (`apps/gui-qt`), verified directly against current source files.

---

## 1. Verified Audit of `tfm-gui` (Qt6)

| Feature | Actual Status | Verified Location |
| :--- | :--- | :--- |
| **All 7 `configSchema()` widgets** | **Already implemented** (missing `allowPrivateBaseUrl` checkbox only) | [apps/gui-qt/ScraperSettingsDialog.cpp](../apps/gui-qt/ScraperSettingsDialog.cpp) (`SectionLabel`, `Secret`, `Bool`, `Text`, `Int`, `Select`, `MultiSelect`) |
| **Trakt OAuth device flow** | **Already implemented** | [apps/gui-qt/TraktSyncDialog.h](../apps/gui-qt/TraktSyncDialog.h) + [libs/FileManagerQt/FileManagerControllerScrape.cpp](../libs/FileManagerQt/FileManagerControllerScrape.cpp) (`requestTraktDeviceCode`, `pollTraktDeviceToken`) |
| **Actor thumb caching** | **Controller implemented; verify/add UI trigger** | [libs/FileManagerQt/FileManagerControllerScrape.cpp](../libs/FileManagerQt/FileManagerControllerScrape.cpp) (`ActorThumbCache::cacheMovieActors` / `cacheTvShowActors`) |
| **Redacted HTTP live log pane** | **Missing** | `HttpClientConfig::onLog` not bridged to Qt signal / widget |
| **Doctor multi-provider table** | **Basic (label summary only)** | `runScraperDoctor()` populates `lastDoctorResults_`; dialog shows `healthStatusLabel_` only |
| **Music search / fetch (`IMusicScraper`)** | **Missing** | `MusicTableModel` handles local catalog only; no `IMusicScraper` controller calls |
| **Match Pins & Rejections UI** | **Partial** | `pinScrapeCandidate()` / `unpinScrapeMatch()` / `rejectScrapeCandidate()` exist; no list/manage table |
| **Batch Retry Queue UI** | **Partial** | `runRetryTickOnce()` exists; no queue table (`listAll()`, prune, drop, clear) |

---

## 2. Target Architecture

### ASCII Diagram: Tier 2 (`FileManagerQt`) -> Tier 3 (`apps/gui-qt`) Parity Additions

```
+-------------------------------------------------------------------------------+
|  [Tier 3: apps/gui-qt (Qt6 Widgets)]                                          |
|    • ScraperSettingsDialog:                                                   |
|        + Allow Private / Local Base URL checkbox + SSRF amber warning         |
|        + Sortable QTableWidget for lastDoctorResults() (Check Active / All)   |
|        + Redacted HTTP Log QPlainTextEdit + Clear button                      |
|        + "Pins & Retry" tab (MatchPinStore + BatchRetryQueue tables)          |
|    • MusicScrapeDialog (new) / Action in Music view:                          |
|        IMusicScraper search + fetch Artist/Album/Song                         |
|    • EntityEditDialog / Movie context menu:                                   |
|        "Cache Actor Thumbs" button calling existing controller method         |
|         │                                                                     |
|         ▼  (signals/slots only — zero Tier 1 leaks into UI)                   |
|  [Tier 2: libs/FileManagerQt (FileManagerController)]                         |
|    • HttpClientConfig::onLog -> queued signal httpLogEvent(QString line)      |
|    • lastDoctorResults() accessor                                             |
|    • listPinEntries(), unpinByKey(), clearRejectionsByKey()                   |
|    • listRetryItems(), pruneRetryQueue(), dropRetryItem(), clearRetryQueue()  |
|    • searchMusic(), fetchMusicArtist(), fetchMusicAlbum(), fetchMusicSong()   |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Implementation Sequence

```mermaid
flowchart TD
    P1["1. Settings & SSRF Checkbox<br/>(allowPrivateBaseUrl)"] --> P2["2. Doctor Table<br/>(lastDoctorResults QTableWidget)"]
    P2 --> P3["3. Redacted HTTP Log Pane<br/>(HttpClientConfig::onLog signal)"]
    P3 --> P4["4. Pins & Retry Tab<br/>(MatchPinStore + BatchRetryQueue)"]
    P4 --> P5["5. IMusicScraper Controller & UI<br/>(search + fetch Artist/Album/Song)"]
    P5 --> P6["6. Actor Thumb Cache UI Trigger<br/>(wire existing controller methods)"]
```

---

## 3. Detailed Work Packages

### 3.1 `ScraperSettingsDialog` — `allowPrivateBaseUrl` Checkbox
- Add `QCheckBox* allowPrivateChk_{nullptr}` and amber warning label (`"SSRF guard relaxed"`) in the **Providers** tab next to `baseUrlEdit_` / `timeoutSpin_`.
- Round-trip `cfg.allowPrivateBaseUrl` in `rebuildForm()` and `onSaveClicked()`.

### 3.2 `ScraperSettingsDialog` — Sortable Multi-Provider Doctor Table
- Expose `[[nodiscard]] const std::vector<tfm::scraper::ProviderDiag>& lastDoctorResults() const noexcept;` on `FileManagerController`.
- Add `Check Active` and `Check All` buttons and a 6-column sortable `QTableWidget` (`Provider`, `Status`, `HTTP`, `Latency (ms)`, `Quota`, `Detail`) populated inside `onDoctorCompleted(int count, int unhealthyCount)`.
- Color-code `Status` cells (`Ok` green, `Unconfigured` muted, `RateLimited`/`CircuitOpen` amber, failure states red).

### 3.3 Redacted HTTP Live Log Pane
- In `FileManagerController` (where `HttpClientConfig` is constructed):
  - Set `httpCfg.onLog` using a `QPointer<FileManagerController>` guard so background libcurl threads safely invoke `QMetaObject::invokeMethod(..., Qt::QueuedConnection)` to emit `httpLogLine(const QString& line)`.
  - Format line using only `method`, `host`, `statusCode`, `elapsedMs`, `bodyBytes`, and `error` (never query strings, headers, or API keys) — reuse `formatHttpLog()` logic or a shared ASCII sanitizer.
  - Retain a bounded ring buffer (`<= 256` lines) inside `FileManagerController` so opening `ScraperSettingsDialog` or `DiagnosticsDialog` shows recent history immediately.
- Add a read-only `QPlainTextEdit` + **Clear** button inside a **HTTP Log** tab (or inside `DiagnosticsDialog` / `ScraperSettingsDialog`).

### 3.4 Pins & Retry Queue Tab (in `ScraperSettingsDialog`)
- **Tier 2 (`FileManagerController`):** Add thin wrappers over the already-implemented `ScraperCore` helpers:
  - `listPinEntries()` -> `matchPinStore_.listEntries()`
  - `unpinByKey(const QString& key)` -> `matchPinStore_.unpinKey(...)` + persist
  - `clearRejectionsByKey(const QString& key)` -> `matchPinStore_.clearRejKey(...)` + persist
  - `listRetryItems()` -> `retryQueue_.listAll()`
  - `pruneRetryQueue(int maxAttempts)` -> `retryQueue_.pruneExhausted(...)` + persist
  - `dropRetryItem(const QString& key)` -> `retryQueue_.markSucceeded(...)` + persist
  - `clearRetryQueue()` -> `retryQueue_.clear()` + persist
- **Tier 3 (`ScraperSettingsDialog`):** Add a **Pins & Retry** tab with:
  - `Pins` `QTableWidget` (`Key`, `Provider`, `Pinned ID`, `Rejections`, `Unpin` / `Clear Rej` buttons).
  - `Retry Queue` `QTableWidget` (`Item Key`, `Provider`, `Attempts`, `Status`, `Last Error`, `Drop` button) + **Refresh**, `Max Attempts` `QSpinBox`, **Prune Exhausted**, **Retry Due** (`controller_.runRetryTickOnce(...)`), and **Clear Queue**.

### 3.5 `IMusicScraper` Controller & UI
- **Tier 2 (`FileManagerControllerScrape.cpp`):**
  - Add `searchMusic()`, `fetchMusicArtist()`, `fetchMusicAlbum()`, and `fetchMusicSong()` dispatching through `IMusicScraper` (`dynamic_pointer_cast`) using the active music provider (or fallback `"musicbrainz"`).
- **Tier 3 (`apps/gui-qt/`):**
  - Add a compact `MusicScrapeDialog` (or integrate into the existing Music view) with `Kind` (`Artist`/`Album`/`Song`), `Query`, `External ID`, results `QTableWidget`, and tracklist/detail preview.

### 3.6 Actor Thumb Cache UI Trigger
- Add a **"Cache Actor Thumbs"** button in `EntityEditDialog` (or MainWindow movie/TV context menu) calling the existing `FileManagerController::cacheMovieActors()` / `cacheTvShowActors()` methods and displaying the returned `ActorCacheReport` summary in the status bar.

---

## 4. Safety, Architecture & Verification

- **Strict layer boundary:** `apps/gui-qt` communicates only with `FileManagerController` (Tier 2). No raw `IHttpClient`, `MatchPinStore`, or `BatchRetryQueue` handles exposed to widgets.
- **Qt thread safety:** `HttpClientConfig::onLog` uses `QPointer` + `Qt::QueuedConnection` so no cross-thread widget mutation or dangling `this` occurs on shutdown.
- **Zero secret leaks:** HTTP log lines contain host/method/status/latency/bytes/error only.
- **Environment note:** Qt6 SVG (`libQt6Svg.so.6`) lives under `~/Qt/6.6.3/gcc_64`, which must be mounted/configured in the build environment to compile and run `tfm-gui` and Qt6 tests.

---

## 5. Verifiable Implementation Steps

1. **Add `allowPrivateChk_` to `ScraperSettingsDialog`:**
   - Verify: config round-trip preserves `allowPrivateBaseUrl` (Qt6 build + unit test).
2. **Add `lastDoctorResults()` accessor + sortable Doctor table in `ScraperSettingsDialog`:**
   - Verify: `Check Active` and `Check All` populate sorted table without blocking UI.
3. **Wire `HttpClientConfig::onLog` -> bounded buffer -> queued signal -> HTTP Log pane:**
   - Verify: no secret/query string appears in log; clear button empties both UI and buffer.
4. **Add `Pins & Retry` controller wrappers and dialog tab:**
   - Verify: unpin/clear-rej/prune/drop/clear persist atomically and refresh cleanly.
5. **Add `IMusicScraper` controller methods and `MusicScrapeDialog`:**
   - Verify: offline/mock search & fetch round-trip cleanly.
6. **Expose `"Cache Actor Thumbs"` UI trigger:**
   - Verify: invokes existing `cacheMovieActors` / `cacheTvShowActors` and reports counts.
7. **Full build, CTest, and compliance gate:**
   - Verify: full Qt6 + Core `ctest` passes (`100%`), `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.
