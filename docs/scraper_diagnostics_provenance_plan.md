# Implementation Plan: Diagnostics & Provenance (*Implemented*)

> Parent roadmap: [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md) | Related: [scraper_settings_plan.md](scraper_settings_plan.md) | [scraper_resiliency_plan.md](scraper_resiliency_plan.md) | [scraper_security_hardening_plan.md](scraper_security_hardening_plan.md)

Focused implementation plan for **Section 2.4 ("Diagnostics & Provenance")** of [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md): adding a zero-Qt provider health checker (`ScraperDoctor` + `tfm-cli scraper doctor`) and lightweight per-field provenance tracking (`FieldOrigin` + `computeStaleMask()` + manual-edit protection in `MetadataMerge`).

---

## 1. Current State & Exact Gap

| Component | Current Capability | Gap |
| :--- | :--- | :--- |
| [CliAppScrape.cpp](../apps/cli/CliAppScrape.cpp) (`tfm-cli scraper`) | Supports `list`, `show`, `set`, `reset` with redacted JSON output | No `doctor` subcommand to probe reachability, latency, key validity, or quota. |
| [ScraperUtils.h](../libs/ScraperCore/ScraperUtils.h) | `validateBaseUrl()`, `parseRetryAfterMs()`, `mapHttpStatus()`, `fetchCachedGet()` | No lightweight health-probe coordinator across `ScraperRegistry` + `ScraperConfigStore` + `RateLimiter`. |
| [MediaEntities.h](../libs/MediaCore/MediaEntities.h) (`Movie`, `TvShow`, `Song`) | Stores merged metadata values and `externalIds` | No record of *which provider* or *when* each field was populated, nor whether a user edited it manually. |
| [MetadataMerge.h](../libs/ScraperCore/MetadataMerge.h) | Supports `ScrapeFieldMask` + `OverwriteMode::{OverwriteAll, FillEmptyOnly}` | Cannot protect individual manually edited fields or compute a stale-field refresh mask from timestamps. |
| [MetaScraper.h](../libs/ScraperCore/MetaScraper.h) | Merges core fields, ratings, and artwork across priority-ordered providers | Does not emit per-field winning provider attribution. |

---

## 2. Target Architecture

### ASCII Diagram: Diagnostics & Provenance Flows

```
+-------------------------------------------------------------------------------+
|                     SECTION 2.4 DIAGNOSTICS & PROVENANCE                      |
|                                                                               |
|  [Part A: Provider Health Check (ScraperDoctor + tfm-cli scraper doctor)]     |
|    ScraperRegistry + ScraperConfigStore + IHttpClient + RateLimiter           |
|         │                                                                     |
|         ▼                                                                     |
|    For each target provider:                                                  |
|      1. Load ScraperConfig (redacted)                                         |
|      2. validateBaseUrl(cfg.baseUrl, cfg.allowPrivateBaseUrl)                 |
|      3. Check RateLimiter circuit state (open / cooldown remaining ms)        |
|      4. Measure probe RTT (injectable monotonic clock)                        |
|      5. Classify: Ok | Unconfigured | AuthFailed | RateLimited |              |
|                   BlockedUrl | CircuitOpen | Unreachable                      |
|      6. Attach optional quota info (when reported)                            |
|      7. Render table or JSON with ZERO raw secrets / query keys               |
|                                                                               |
|  [Part B: Per-Field Provenance & Stale Refresh]                               |
|    FieldOrigin { providerId, updatedAtMs, isManualEdit }                      |
|    FieldProvenanceMap = std::map<std::string, FieldOrigin, std::less<>>       |
|      • MetadataMerge::merge*() records winning provider + nowMs on updates    |
|      • Skips fields with isManualEdit == true (unless explicitly cleared)     |
|      • computeStaleMask(prov, nowMs, maxAgeMs) -> ScrapeFieldMask             |
|        (targets only missing or expired non-manual fields)                    |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Doctor & Provenance Lifecycle

```mermaid
flowchart TD
    subgraph Doctor["Part A: ScraperDoctor"]
        D1["Load ScraperConfig + schema"] --> D2{"baseUrl valid?"}
        D2 -->|No| S_BLK["BlockedUrl"]
        D2 -->|Yes| D3{"Key required &amp; missing?"}
        D3 -->|Yes| S_UNC["Unconfigured"]
        D3 -->|No| D4{"Circuit breaker open?"}
        D4 -->|Yes| S_CIR["CircuitOpen"]
        D4 -->|No| D5["Probe lightweight endpoint<br/>measure latencyMs"]
        D5 -->|2xx / 404| S_OK["Ok (latencyMs, quota)"]
        D5 -->|401 / 403| S_AUTH["AuthFailed"]
        D5 -->|429| S_RL["RateLimited"]
        D5 -->|5xx / net| S_ERR["Unreachable"]
    end

    subgraph Prov["Part B: Field Provenance"]
        P1["Existing FieldProvenanceMap"] --> P2["computeStaleMask(nowMs, maxAgeMs)"]
        P2 --> P3["Skip isManualEdit == true<br/>Select missing or expired fields"]
        P3 --> P4["Targeted scrape + MetadataMerge"]
        P4 --> P5["Stamp winning providerId + nowMs"]
    end

    subgraph Clients["Shared Tier 1 Reuse Across All Clients"]
        CLI["apps/cli: tfm-cli scraper doctor"]
        TUI["apps/tui: TuiActions::runScraperDoctor()"]
        QT["libs/FileManagerQt: runScraperDoctor()"]
        GUI["apps/gui-qt: ScraperSettingsDialog Check Health"]
        QT --> GUI
    end

    D5 --> Clients
```

---

## 3. Exact Design Details

### 3.1 `ScraperDoctor` (`libs/ScraperCore/ScraperDoctor.{h,cpp}`)

Pure C++17, zero Qt, injectable `IHttpClient` and monotonic clock function pointer so all tests run offline and deterministically:

```cpp
enum class ProviderHealth : std::uint8_t {
    Ok = 0U,        ///< Reachable and accepted credentials (or keyless provider).
    Unconfigured,   ///< Requires apiKey/credential that is currently empty.
    AuthFailed,     ///< Provider rejected credentials (HTTP 401/403).
    RateLimited,    ///< Provider returned HTTP 429.
    CircuitOpen,    ///< Local RateLimiter circuit breaker is currently open.
    BlockedUrl,     ///< Custom baseUrl failed validateBaseUrl() SSRF check.
    Unreachable,    ///< Transport error, timeout, or HTTP 5xx.
    NoHttpClient    ///< Caller did not supply an IHttpClient seam.
};

struct ProviderDiag final {
    std::string providerId{};          ///< Canonical ScraperId slug.
    std::string displayName{};         ///< Human-readable label.
    ProviderHealth status{ProviderHealth::Unconfigured};
    std::uint32_t latencyMs{0U};       ///< Probe round-trip time in milliseconds.
    std::uint16_t httpStatus{0U};      ///< Last HTTP status code (0 if no HTTP response).
    bool hasApiKey{false};             ///< True when non-empty (never exposes key value).
    std::optional<std::uint32_t> quotaRemaining{}; ///< Optional provider quota snapshot.
    std::string detail{};              ///< Short redacted diagnostic message.
};
```

Key design rules:
- **Zero secret leakage:** `ProviderDiag` never stores raw `apiKey`, `pin`, `password`, `clientId`, `clientKey`, or raw URL query strings containing credentials.
- **Probe strategy:** invoke a single lightweight `search()` or metadata check via the provider's own `IScraperProvider` seam (or `IHttpClient` ping when keyless), mapping `ScraperError`:
  - `Ok` / `NotFound` -> `ProviderHealth::Ok` (provider reachable and auth passed)
  - `Unauthorized` / `InvalidConfig` (when key empty) -> `AuthFailed` / `Unconfigured`
  - `RateLimited` -> `RateLimited`
  - `NetworkError` / `ParseError` -> `Unreachable`
- **Strict timeout:** respects `cfg.timeoutMs` (clamped to `[500U, 15000U]` for doctor probes so one dead endpoint never stalls the report).
- **CLI integration (`apps/cli`):**
  - Extend `CliParser.cpp` (`CliCommandKind::Scraper`) to accept `tfm-cli scraper doctor [providerId] [--json] [--data-dir <dir>]`.
  - Add `CliApp::runScraperDoctor()` in `CliAppScrape.cpp`:
    - Text output: aligned columns (`PROVIDER`, `STATUS`, `LATENCY`, `KEY`, `QUOTA`, `DETAIL`).
    - JSON output: deterministic array of redacted `ProviderDiag` objects.
    - Exit code: `CliExitCode::Ok` if all probed providers are `Ok` or `Unconfigured`; `CliExitCode::RuntimeError` if any probed provider is `AuthFailed`, `RateLimited`, `CircuitOpen`, `BlockedUrl`, or `Unreachable`.

### 3.2 Per-Field Provenance (`libs/MediaCore/FieldProvenance.h` + `libs/ScraperCore/MetadataMerge.{h,cpp}`)

Keep provenance decoupled from heavy catalog tables first (minimal blast radius, zero breaking SQLite migration required in Phase 1):

```cpp
struct FieldOrigin final {
    std::string providerId{};    ///< Provider slug (e.g. "tmdb", "imdb") or "manual".
    std::int64_t updatedAtMs{0}; ///< UTC epoch milliseconds when value was written.
    bool isManualEdit{false};    ///< True when user manually edited this field.
};

using FieldProvenanceMap = std::map<std::string, FieldOrigin, std::less<>>;
```

Keyed by the existing canonical `ScrapeFieldMask::setByKey()` identifiers (`"title"`, `"plot"`, `"ratings"`, `"certification"`, `"genres"`, etc.) — **zero duplicate field-name registries**.

Helpers:
1. **`markFieldManual(FieldProvenanceMap& prov, std::string_view key, std::int64_t nowMs)`**
   - Sets `providerId = "manual"`, `updatedAtMs = nowMs`, `isManualEdit = true`.
2. **`clearFieldManual(FieldProvenanceMap& prov, std::string_view key)`**
   - Clears `isManualEdit = false` so the next refresh can update the field.
3. **`computeStaleMask(const FieldProvenanceMap& prov, std::int64_t nowMs, std::int64_t maxAgeMs)`**
   - Starts from `ScrapeFieldMask::all()`.
   - For each known canonical field key:
     - If `isManualEdit == true` -> **disable** (never clobber manual edits).
     - Else if entry exists and `updatedAtMs > 0` and `(nowMs >= updatedAtMs)` and `((nowMs - updatedAtMs) < maxAgeMs)` -> **disable** (still fresh).
     - Else -> **keep enabled** (missing, clock-skewed, or stale).
4. **Optional provenance output on `MetadataMerge`:**
   - Add an additive overload (or optional trailing pointer `FieldProvenanceMap* provenance = nullptr`, `std::string_view sourceProvider = {}`, `std::int64_t nowMs = 0`) to `mergeMovie`, `mergeTvShow`, and `mergeSong`.
   - When `provenance != nullptr`:
     - Skip any field where `prov[key].isManualEdit == true` (increment `report.fieldsPreserved`).
     - Whenever a field is actually updated, stamp `(*provenance)[key] = FieldOrigin{sourceProvider, nowMs, false}`.
   - Zero behavioral change when `provenance == nullptr` (all existing callers stay 100% green).
5. **Bounded JSON serialization:**
   - `serializeProvenance(const FieldProvenanceMap&)` / `parseProvenance(std::string_view, FieldProvenanceMap&)` using `JsonLite` with max `64` entries and strict key/timestamp bounds (zero `std::regex`).

---

## 4. Implementation Steps (`Step -> verify`)

1. **`ScraperDoctor` core (`libs/ScraperCore/ScraperDoctor.{h,cpp}`)**
   - Implement `ProviderHealth`, `ProviderDiag`, `ScraperDoctor::probeOne()`, and `ScraperDoctor::probeAll()` with injectable `IHttpClient` and clock.
   - Enforce `validateBaseUrl()` and zero secret leakage.
   - *Verify:* offline unit tests covering every `ProviderHealth` status (`Ok`, `Unconfigured`, `AuthFailed`, `RateLimited`, `CircuitOpen`, `BlockedUrl`, `Unreachable`, `NoHttpClient`), latency calculation, quota forwarding, and secret-absence assertions.

2. **CLI `tfm-cli scraper doctor` (`apps/cli`)**
   - Accept `doctor [providerId]` in `CliParser.cpp`.
   - Wire `ScraperDoctor` in `CliAppScrape.cpp` with text and `--json` formatters.
   - *Verify:* `TestCliApp` tests for all-providers table/JSON, single-provider lookup, unknown provider error, and zero secret leakage.

3. **Tier 2 Controller, GUI & TUI Doctor Integration (`libs/FileManagerQt`, `apps/gui-qt`, `apps/tui`)**
   - **Tier 2 (`libs/FileManagerQt`):** add `runScraperDoctor(const QString& providerId = {})` on `FileManagerController` (empty = probe all providers), dispatching via `scheduler_` so the UI never blocks and emitting `scraperDoctorCompleted(const std::vector<tfm::scraper::ProviderDiag>&)` (or storing the latest snapshot with a getter).
   - **GUI (`apps/gui-qt`):** add a **"Check Health"** button and compact status/latency/quota indicator/table in [ScraperSettingsDialog.cpp](../apps/gui-qt/ScraperSettingsDialog.cpp) (never displaying raw keys or secret URLs).
   - **TUI (`apps/tui`):** add `TuiActions::runScraperDoctor()` calling Tier 1 `ScraperDoctor` directly and rendering a compact redacted table/modal.
   - *Verify:* controller test verifying async/off-thread probe + redacted output; TUI unit test verifying redacted summary formatting.

4. **`FieldProvenance` & `MetadataMerge` integration (`libs/MediaCore`, `libs/ScraperCore`)**
   - Add `FieldProvenance.{h,cpp}` (`FieldOrigin`, `FieldProvenanceMap`, `markFieldManual`, `clearFieldManual`, bounded JSON round-trip).
   - Add `computeStaleMask()` and optional `provenance` tracking on `MetadataMerge::mergeMovie/TvShow/Song`.
   - *Verify:* unit tests for manual-edit protection, `computeStaleMask()` freshness/expiry/clock-skew boundaries, `maxAgeMs == 0`, JSON round-trip & corrupt/oversized fault injection, and `MetadataMerge` attribution stamping.

5. **Regression, Compliance & Docs**
   - Run full `ctest --test-dir build --output-on-failure`.
   - Run `verify_iwyu_cstdint.py`, `verify_type_conversions.py`, `verify_function_lengths.py`, `verify_relative_paths.py`.
   - Update `docs/scraper_enhancements_roadmap.md` once implemented.

---

## 5. Edge-Case & MC/DC Test Matrix

| Area | Edge Cases & Fault Injection |
| :--- | :--- |
| **`ScraperDoctor`** | No `IHttpClient` -> `NoHttpClient`; empty required key -> `Unconfigured`; invalid/SSRF `baseUrl` -> `BlockedUrl` (zero HTTP call); open circuit breaker -> `CircuitOpen` (zero HTTP call); HTTP `200`/`404` -> `Ok`; `401`/`403` -> `AuthFailed`; `429` -> `RateLimited`; `500`/transport failure -> `Unreachable`; clock regression (`end < start`) -> `latencyMs == 0`; raw secrets absent from `detail`, text output, and JSON output |
| **`FieldProvenance`** | Empty map -> `computeStaleMask` returns `all()`; manual edit blocks overwrite even under `OverwriteAll`; clearing manual flag re-enables refresh; exact boundary `nowMs - updatedAtMs == maxAgeMs` -> stale; `maxAgeMs - 1` -> fresh; clock skew (`nowMs < updatedAtMs`) -> treated as stale; JSON > 64 entries / corrupt / wrong types rejected cleanly |
| **`MetadataMerge` + Provenance** | `provenance == nullptr` behaves identically to legacy; `FillEmptyOnly` only stamps newly filled fields (not preserved fields); `OverwriteAll` skips `isManualEdit == true` and increments `fieldsPreserved`; empty scraped field never overwrites provenance |

---

## 6. Out of Scope / Deferred

- **SQLite schema migration for `field_provenance` column/table:** Deferred until a GUI provenance inspector tab requests persistent cross-restart storage in `SqliteCatalogStore`.
- **NFO XML provenance comments:** Intentionally excluded so exported NFOs stay clean and compliant with Kodi/Jellyfin/Emby/Plex parsers.
