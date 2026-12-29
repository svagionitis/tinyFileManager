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
|  [5. Matching & Media Quality]                                                |
|      Subtitle encoding normalization | Smart ranking | Alias/ID pin cache     |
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

    P1 --> P2 --> P3 --> P4 --> P5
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

---

## 3. Suggested Implementation Order

1. **Wire existing foundations** (low risk, immediate payoff on shipped schemas).
2. **Security hardening** (`0600`, secret zeroize, SSRF guard — small, self-contained diffs).
3. **Resiliency & quota** (circuit breaker, `Retry-After`, persistent/negative cache, parallel fan-out).
4. **Diagnostics & provenance** (`tfm-cli scraper doctor`, field provenance tracking).
5. **Matching & media quality** (encoding normalization, smart ranking, alias/ID pin cache).
