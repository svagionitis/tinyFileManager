# Implementation Plan: Minor Doc Hygiene & TUI/GUI Scraper Polish

> Parent roadmap: [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md) (Section 2.8) | Related: [persistent_response_cache_plan.md](persistent_response_cache_plan.md) | [field_provenance_sqlite_plan.md](field_provenance_sqlite_plan.md) | [batch_retry_scheduler_plan.md](batch_retry_scheduler_plan.md)

Minimal follow-up plan covering the remaining non-ImGui polish items after completing Sections 2.1–2.8:
1. **Doc hygiene:** Align Section 2.8 header and Section 3 summary in [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md) with actual implementation status (9/10 items implemented; only `apps/scraper-imgui` planned).
2. **TUI (`apps/tui`):** Attach `<dataDir>/http_cache.sqlite` to a shared `ResponseCache` on `TuiActionContext` and expose read-only cache count in status bar / doctor output.
3. **Qt6 GUI (`apps/gui-qt`):** Expose compact controls for the already-implemented `FileManagerController` helpers (HTTP cache status/prune/clear, retry queue count/run-tick, and movie provenance lock display) inside `ScraperSettingsDialog` / `DiagnosticsDialog` / `EntityEditDialog`.

---

## 1. Current State & Exact Gaps

| Area | Current State | Minimal Addition |
| :--- | :--- | :--- |
| [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md) | Section 2.8 header says `(*Planned*)` and Section 3 item 8 says `(*Planned*)` even though 9 of 10 rows are *Implemented*. | Update header/summary to `*9/10 Implemented; ImGui App Planned*`. |
| [TuiApp.h](../apps/tui/TuiApp.h) / [TuiActions.h](../apps/tui/TuiActions.h) | Holds `actionCtx_.http` (`IHttpClient*`); no `ResponseCache` pointer or `<dataDir>/http_cache.sqlite` attachment. | Add `tfm::scraper::ResponseCache* responseCache{nullptr};` on `TuiActionContext`, attach in `apps/tui/main.cpp` via `SqliteResponseCacheStore`. |
| [ScraperSettingsDialog.h](../apps/gui-qt/ScraperSettingsDialog.h) / [DiagnosticsDialog.h](../apps/gui-qt/DiagnosticsDialog.h) | `FileManagerController` already exposes `attachHttpCache()`, `pruneHttpCache()`, `clearHttpCache()`, `httpCacheEntryCount()`, `httpCacheTotalBytes()`, `loadMovieProvenance()`, `saveMovieProvenance()`, and `runRetryTickOnce()`. | Add compact cache summary label + **Prune** / **Clear Cache** buttons in `ScraperSettingsDialog` (or `DiagnosticsDialog`), and **Retry Due** button next to retry queue count. |
| [EntityEditDialog.h](../apps/gui-qt/EntityEditDialog.h) | Edits movie fields without displaying persisted provenance or manual lock toggle. | Display provider/age badge per field via `loadMovieProvenance()` and call `markFieldManual()` + `saveMovieProvenance()` on save. |

---

## 2. Verifiable Implementation Steps

Each step follows `Step -> verify: [check]`:

1. **Doc hygiene (`docs/scraper_enhancements_roadmap.md`) — *Implemented*:**
   - Update Section 2.8 heading and Section 3 item 8 to accurately reflect `9/10 Implemented; ImGui App Planned`.
   - Verify: `python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict docs/scraper_ui_and_doc_polish_plan.md docs/scraper_enhancements_roadmap.md` passes with 0 errors.
2. **TUI `ResponseCache` wiring (`apps/tui/TuiActions.h`, `apps/tui/TuiApp.h`, `apps/tui/main.cpp`) — *Implemented*:**
   - Added optional `ResponseCache* responseCache{nullptr};` to `TuiActionContext` and `setResponseCache()` on `TuiApp`.
   - In `apps/tui/main.cpp`, open `<configDir>/http_cache.sqlite` via `SqliteResponseCacheStore` (fail-soft if open fails), attach to `ResponseCache`, and inject into `TuiApp`.
   - Verify: `TestTuiApp` and `TestTuiParity` pass (`25/25`).
3. **Qt6 GUI compact controls (`ScraperSettingsDialog`) — *Implemented (compile check pending Qt6 SVG host)*:**
   - Added **HTTP Cache & Retry Queue** group box in `ScraperSettingsDialog::buildCommonTab()` with `cacheStatusLabel` / `retryStatusLabel`, **Prune Expired**, **Clear Cache**, and **Prune Exhausted** buttons calling `FileManagerController`.
   - `EntityEditDialog` provenance badges / manual lock toggle remain optional future polish.
4. **Full compliance & regression gate:**
   - Verify: full `ctest` (100% pass, 0 warnings), `verify_iwyu_cstdint.py --strict`, and `verify_relative_paths.py --strict`.

---

## 3. Edge-Case Test Matrix

| Layer | Case | Expected Result |
| :--- | :--- | :--- |
| **TUI** | `TuiActionContext::responseCache == nullptr` | Existing actions behave identically with zero null dereference |
| **TUI** | `http_cache.sqlite` fails to open (read-only dir) | App starts normally without crash (fail-soft) |
| **GUI** | Click **Clear Cache** when detached | No crash; displays `0 entries (0 bytes)` |
| **GUI** | Click **Run Retry Tick** on empty queue | Status reports `0 attempted` |
| **GUI** | Edit movie `plot` in `EntityEditDialog` and save | `plot` marked `isManualEdit = true` and persisted in `field_provenance` |

---

## 4. Out of Scope / Deferred

- **Standalone Dear ImGui app (`apps/scraper-imgui`):** Tracked separately in [imgui_scraper_app_plan.md](imgui_scraper_app_plan.md).
- **Windows CI execution & Qt6 host `libQt6Svg.so.6` installation:** Environment tasks, not code changes.
