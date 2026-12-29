# Scraper Enhancements Roadmap (Beyond tinyMediaManager Parity)

> Related docs: [scraper_settings_plan.md](scraper_settings_plan.md) | [per_field_provider_routing_plan.md](per_field_provider_routing_plan.md) | [secret_store_keychain_plan.md](secret_store_keychain_plan.md) | [gui_scraper_common_tab_plan.md](gui_scraper_common_tab_plan.md)

Post-parity roadmap of high-value engineering enhancements for `libs/ScraperCore`, `libs/FileManagerQt`, and Tier 3 clients (`tfm-cli`, `tfm-tui`, `tfm-gui`).

---

## 1. Roadmap Overview

### ASCII Diagram: Enhancement Layers

```
+-------------------------------------------------------------------------------+
|  [1. Wire Existing Foundations]                                               |
|      buildMetaPolicy() | cert/release country URLs | GUI field dropdowns      |
|      WinSecretStore / LibSecretStore OS keychain drivers                      |
+-------------------------------------------------------------------------------+
|  [2. Resiliency & Quota]                                                      |
|      Circuit breaker + Retry-After | Persistent TTL + negative cache          |
|      Parallel MetaScraper fan-out with cooperative cancellation               |
+-------------------------------------------------------------------------------+
|  [3. Security Hardening]                                                      |
|      Zeroize secrets on destruction | baseUrl SSRF guard | POSIX 0600 mode    |
+-------------------------------------------------------------------------------+
|  [4. Diagnostics & Provenance]                                                |
|      tfm-cli scraper doctor | Per-field provider + timestamp provenance       |
+-------------------------------------------------------------------------------+
|  [5. Matching & Media Quality] (*Implemented*)                                 |
|      Subtitle encoding normalization | Smart ranking | Alias/ID pin cache     |
+-------------------------------------------------------------------------------+
|  [6. Tier 2/3 Wiring of Quality & Provenance APIs]                            |
|      MatchPinStore CLI/TUI/GUI | UTF-8 normalize on save | FPS & artwork      |
|      quality filters | computeStaleMask() batch refresh                       |
+-------------------------------------------------------------------------------+
|  [7. Net-New Scraper Capabilities]                                            |
|      CP1251/CP1250/CJK encodings | Deflate ZIP subs | Scrape diff preview     |
|      Persistent batch retry queue for 429/5xx/circuit-open failures           |
+-------------------------------------------------------------------------------+
|  [8. Production Transport & Deferred Gaps] (*Planned*)                        |
|      Real cross-platform IHttpClient | DNS rebinding guard | Persistent cache |
|      SQLite field_provenance | CJK/multi-entry archives | Retry scheduler     |
|      Win32 DACL hardening | Standalone Dear ImGui app | Registry doc sync     |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Priority Flow

```mermaid
flowchart TD
    P1["1. Wire Existing Foundations<br/>buildMetaPolicy, country URLs,<br/>GUI fieldProviders, OS keychain drivers"]
    P2["2. Resiliency &amp; Quota<br/>Circuit breaker, Retry-After,<br/>persistent/negative cache, parallel fan-out"]
    P3["3. Security Hardening<br/>Secret zeroize, SSRF guard, POSIX 0600"]
    P4["4. Diagnostics &amp; Provenance<br/>scraper doctor, field provenance"]
    P5["5. Matching &amp; Media Quality<br/>Encoding normalization, smart ranking,<br/>user alias / ID pin cache"]
    P6["6. Tier 2/3 Wiring<br/>MatchPinStore, UTF-8 normalize on save,<br/>IMediaProbe FPS, artwork filters, stale refresh"]
    P7["7. Net-New Capabilities<br/>CP1251/CP1250/CJK, deflate ZIP subs,<br/>scrape diff preview, batch retry queue"]
    P8["8. Production Transport &amp; Deferred Gaps<br/>IHttpClient, DNS guard, persistent cache,<br/>SQLite provenance, archives, ImGui app"]

    P1 --> P2 --> P3 --> P4 --> P5 --> P6 --> P7 --> P8
```

---

## 2. Enhancement Backlog

### 2.1 Finish Wiring Existing Foundations (*Implemented*)

> Detailed plan: [scraper_wire_foundations_plan.md](scraper_wire_foundations_plan.md)

| Item | Area | Benefit |
| :--- | :--- | :--- |
| **`buildMetaPolicy(ScrapeSettings)`** | [FileManagerControllerScrape.cpp](../libs/FileManagerQt/FileManagerControllerScrape.cpp) | Executes configured `fieldProviders` overrides during GUI/batch scrapes. |
| **Country options in outbound URLs** | `TmdbScraper`, `ImdbScraper` | Threads `ScrapeOptions::certificationCountry` and `releaseDateCountry` into provider requests instead of only `language`. |
| **GUI per-field provider dropdowns** | [ScraperSettingsDialog.cpp](../apps/gui-qt/ScraperSettingsDialog.cpp) | Lets users edit `ScrapeSettings::fieldProviders` directly in the Common tab grid. |
| **OS keychain drivers** | `ISecretStore` ([secret_store_keychain_plan.md](secret_store_keychain_plan.md)) | Adds `WinSecretStore` (Win32 `CredWriteW`/`CredReadW`) and opt-in `LibSecretStore` (`-DTFM_ENABLE_LIBSECRET=ON`). |

### 2.2 Resiliency & Quota Efficiency (*Implemented*)

> Detailed plan: [scraper_resiliency_plan.md](scraper_resiliency_plan.md)

- **Circuit breaker + `Retry-After` backoff:** Temporarily trip a provider after consecutive `429`/`5xx` failures so batch scrapes skip unhealthy endpoints instead of stalling and burning quota.
- **Persistent TTL + negative cache:** Back HTTP responses and short-TTL `404` misses with SQLite/disk storage so repeated CLI/TUI/GUI runs avoid re-querying unchanged or unmatchable files.
- **Parallel fan-out in `MetaScraper`:** Query distinct providers concurrently with cooperative `CancelToken` support (currently sequential despite `fetchedCache` / `failedCache`).

### 2.3 Security Hardening (*Implemented*)

> Detailed plan: [scraper_security_hardening_plan.md](scraper_security_hardening_plan.md)

- **Zeroize secrets on destruction:** Scrub `ApiKey` and `ScraperOptionType::Secret` string buffers before deallocation.
- **Custom `baseUrl` SSRF guard:** Reject non-HTTP(S) schemes and loopback, link-local, or RFC-1918 targets unless explicitly opted in.
- **Strict file mode (`0600`):** Enforce owner-only permissions on POSIX when `ScraperConfigStore` falls back to plaintext JSON without an active `ISecretStore`.

### 2.4 Diagnostics & Provenance (*Implemented*)

> Detailed plan: [scraper_diagnostics_provenance_plan.md](scraper_diagnostics_provenance_plan.md)

- **Provider health check (`tfm-cli scraper doctor`):** Probe reachability, latency, key validity, and remaining quota with strictly redacted output.
- **Per-field provenance:** Track which provider and timestamp supplied each field (`plot`, `ratings`, `certification`) to enable targeted stale-field refreshes without clobbering manual edits.

### 2.5 Matching & Media Quality (*Implemented*)

> Detailed plan: [scraper_matching_quality_plan.md](scraper_matching_quality_plan.md)

- **Subtitle encoding normalization:** Auto-detect and convert legacy encodings (e.g. Windows-1253, ISO-8859-1) to clean UTF-8 on save.
- **Smart ranking:** Score subtitle candidates by release-group/codec match and FPS alignment; filter/rank artwork by resolution and aspect-ratio thresholds.
- **User alias / ID pin cache:** Persist manual match rejections and pinned external IDs so future scans skip ambiguous searches.

### 2.6 Tier 2/3 Wiring of Quality & Provenance APIs (*Implemented*)

> Detailed plan: [scraper_tier23_wiring_plan.md](scraper_tier23_wiring_plan.md)

- **Match pins & rejections (`MatchPinStore`):** Add `tfm-cli scraper pin|unpin|reject` commands and wire pin/reject actions into `ScrapeMatchDialog` (GUI) and `TuiActions` (TUI) so `ScrapeMatchSession::search()` persists user overrides across scans.
- **Subtitle encoding normalization (`EncodingPolicy::NormalizeToUtf8`):** Switch CLI/TUI/GUI subtitle download paths to the encoding-normalizing `SubtitleDownloader::saveSidecar()` overload so legacy 8-bit and UTF-16 sidecars save cleanly as UTF-8.
- **Smart ranking & FPS context (`SubtitleMatchContext`, `ArtworkQualityPolicy`):** Feed container FPS from `IMediaProbe` into `SubtitleMatchContext::videoFps` and expose minimum resolution / aspect-ratio filters in subtitle and artwork pickers.
- **Stale-field provenance refresh (`computeStaleMask()`):** Wire age-based targeted re-scrapes into batch/GUI refresh flows so fields older than a configurable threshold update without overwriting manual edits.

### 2.7 Net-New Scraper Capabilities (*Implemented*)

> Detailed plan: [scraper_net_new_capabilities_plan.md](scraper_net_new_capabilities_plan.md)

- **Additional subtitle encodings:** Extend `SubtitleEncoding` beyond UTF-8, UTF-16 LE/BE, Windows-1253, Windows-1252, and ISO-8859-1 with Cyrillic (`Windows-1251`), Central European (`Windows-1250`), and optional statistical detection for CJK/Arabic.
- **Deflate-compressed ZIP subtitle extraction:** Extend `SubtitleDownloader::extractSubtitlePayload()` beyond plain text and stored (uncompressed) PKZIP entries to safely inflate deflate-compressed `.zip` subtitle archives with strict output-size caps (zip-bomb guard).
- **Interactive scrape dry-run / diff preview:** Display old vs. new field values alongside winning provider provenance before committing metadata merges in CLI, TUI, and GUI.
- **Persistent batch retry queue:** Record failed or rate-limited (`429`/`5xx`/circuit-open) batch scrape items so users can resume only failed entries after provider cooldowns expire.

### 2.8 Production Transport, Deferred Gaps & Standalone UI (*9/10 Implemented; ImGui App Planned*)

> Detailed plans: [http_client_driver_plan.md](http_client_driver_plan.md) | [imgui_scraper_app_plan.md](imgui_scraper_app_plan.md) | [scraper_ui_and_doc_polish_plan.md](scraper_ui_and_doc_polish_plan.md)

| Item | Area | Status / Gap |
| :--- | :--- | :--- |
| **Production `IHttpClient` driver** | `libs/ScraperCore` ([http_client_driver_plan.md](http_client_driver_plan.md)) | **Implemented.** Added `CurlHttpClient` (`TFM_ENABLE_CURL=AUTO`), `WinHttpClient` (`TFM_ENABLE_WINHTTP`), `NullHttpClient`, and `makeHttpClient()` wired into `apps/cli`, `apps/tui`, and `apps/gui-qt`. |
| **DNS rebinding guard** | `HttpClientUtils` / concrete `IHttpClient` | **Implemented** ([http_client_driver_plan.md](http_client_driver_plan.md)); single `getaddrinfo()` + IP pinning (`CURLOPT_RESOLVE`, proxy cleared) blocking loopback/RFC-1918/link-local IPs unless `allowPrivateTargets` is enabled. |
| **Persistent HTTP response cache** | `ResponseCache` ([persistent_response_cache_plan.md](persistent_response_cache_plan.md)) | **Implemented.** Added `IResponseCacheStore` seam, `ResponseCache::attachStore()` (UTC wall clock), `SqliteResponseCacheStore` (`<dataDir>/http_cache.sqlite`, WAL, LRU/TTL bounds), `tfm-cli scraper cache status|prune|clear`, and `FileManagerController` helpers. |
| **SQLite `field_provenance` persistence** | `SqliteCatalogStore` ([field_provenance_sqlite_plan.md](field_provenance_sqlite_plan.md)) | **Implemented.** Normalized `field_provenance` table (`CREATE TABLE IF NOT EXISTS`, no DB migration), `tfm-cli scraper prov show|lock|unlock|clear`, and `FileManagerController` load/save helpers. |
| **Statistical encoding detection** | `SubtitleEncoding` ([subtitle_encoding_and_archives_plan.md](subtitle_encoding_and_archives_plan.md)) | **Implemented.** Added `Windows1256` (Arabic), `ar` fallback, zero-heap heuristic `detectEncodingSample()`, and opt-in `-DTFM_ENABLE_UCHARDET=ON` hook. |
| **Multi-entry ZIP / RAR / 7z subtitles** | `SubtitleArchive` / `SubtitleDownloader` ([subtitle_encoding_and_archives_plan.md](subtitle_encoding_and_archives_plan.md)) | **Implemented.** Zero-heap `sniffArchiveKind()`, multi-entry PKZIP listing/selection/extraction (`ZipInflate`, `<= 256` entries, `<= 4 MiB`), context-aware `extractSubtitlePayload()` overload, and argv-only stdout RAR/7z seam. |
| **Automatic batch retry scheduler** | `BatchRetryRunner` ([batch_retry_scheduler_plan.md](batch_retry_scheduler_plan.md)) | **Implemented.** Cooperative `BatchRetryRunner` (`runOnce()` + RAII background thread), `tfm-cli scraper retry run`, and `FileManagerController::runRetryTickOnce()`. |
| **Win32 custom DACL tightening** | `LocalFileSystem::setPrivateMode()` ([win32_dacl_hardening_plan.md](win32_dacl_hardening_plan.md)) | **Implemented.** Replaced Win32 no-op with protected NTFS DACL (`CurrentUser` + `SYSTEM` only, `PROTECTED_DACL_SECURITY_INFORMATION`) and linked `advapi32`. Verify on Windows CI. |
| **Standalone Dear ImGui scraper app** | `apps/scraper-imgui` ([imgui_scraper_app_plan.md](imgui_scraper_app_plan.md), [imgui_scraper_features_plan.md](imgui_scraper_features_plan.md)) | **In Progress.** `TFM_BUILD_SCRAPER_IMGUI=ON`, `TFM_FETCH_IMGUI=AUTO` (detects `libimgui-dev` + `libstb` + SDL2 + OpenGL3, or fetches when missing), headless `ScraperUiCore` + `TestScraperImGui`, and working `tfm-scraper-gui` shell (`main.cpp`) implemented. Interactive schema widgets, capability tabs, doctor table, theme, and optional image previews tracked in [imgui_scraper_features_plan.md](imgui_scraper_features_plan.md). |
| **Stale registry provider count** | [ScraperRegistry.h](../libs/ScraperCore/ScraperRegistry.h) ([scraper_registry_count_fix_plan.md](scraper_registry_count_fix_plan.md)) | **Implemented.** Updated `ScraperRegistry.h:36` Doxygen comment to `"all built-in ScraperCore providers"`; `ScraperRegistry.cpp` registers 32. |

---

## 3. Suggested Implementation Order

1. **Wire existing foundations** (*Implemented* — low risk, immediate payoff on shipped schemas).
2. **Security hardening** (*Implemented* — `0600`, secret zeroize, SSRF guard).
3. **Resiliency & quota** (*Implemented* — circuit breaker, `Retry-After`, persistent/negative cache, parallel fan-out).
4. **Diagnostics & provenance** (*Implemented* — `tfm-cli scraper doctor`, field provenance tracking).
5. **Matching & media quality** (*Implemented* — encoding normalization, smart ranking, alias/ID pin cache).
6. **Tier 2/3 wiring** (*Implemented* — `MatchPinStore` CLI/TUI/GUI, `EncodingPolicy::NormalizeToUtf8`, `IMediaProbe` FPS, artwork filters, `computeStaleMask()`).
7. **Net-New capabilities** (*Implemented* — CP1251/CP1250 encodings, deflate ZIP extraction, scrape diff preview, batch retry queue).
8. **Production transport, deferred gaps & standalone UI** (*9/10 Implemented; ImGui App Planned* — `IHttpClient` + DNS rebinding guard, persistent cache, `field_provenance`, CP1256/heuristic encoding, multi-entry ZIP/RAR/7z seam, `BatchRetryRunner`, Win32 DACLs, and registry doc sync are implemented; `apps/scraper-imgui` and [scraper_ui_and_doc_polish_plan.md](scraper_ui_and_doc_polish_plan.md) remain planned).
