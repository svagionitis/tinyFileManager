# Implementation Plan: Net-New Scraper Capabilities (*Implemented*)

> Parent roadmap: [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md) | Related: [scraper_matching_quality_plan.md](scraper_matching_quality_plan.md) | [scraper_diagnostics_provenance_plan.md](scraper_diagnostics_provenance_plan.md) | [scraper_tier23_wiring_plan.md](scraper_tier23_wiring_plan.md)

Focused implementation plan for **Section 2.7 ("Net-New Scraper Capabilities")** of [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md):

1. **Additional subtitle encodings:** `Windows-1251` (Cyrillic) and `Windows-1250` (Central European) static codepage tables + language fallback mappings.
2. **Deflate-compressed ZIP subtitle extraction:** Self-contained, zero-dependency RFC 1951 bounded inflate helper (`ZipInflate.{h,cpp}`) wired into `SubtitleDownloader::extractSubtitlePayload()` with strict zip-bomb guards.
3. **Interactive scrape dry-run / diff preview with provenance:** Annotate `MetadataMerge::diffMovie()` output with `FieldProvenanceMap` (`providerId`, `isManualEdit`) and add a reusable text/JSON diff formatter for CLI/TUI.
4. **Persistent batch retry queue (`BatchRetryQueue.{h,cpp}`):** Atomic JSON queue for `429`/`5xx`/circuit-open batch scrape failures with per-item attempt cap and cooldown timestamps.

All Tier 1 components remain pure C++17, zero Qt, zero `std::regex`, zero external dependencies (no `zlib`, no `ICU`).

---

## 1. Current State & Exact Gap

| Capability | Current State | Gap |
| :--- | :--- | :--- |
| [SubtitleEncoding.h](../libs/ScraperCore/SubtitleEncoding.h) | Supports `Utf8`, `Utf16Le`, `Utf16Be`, `Windows1253` (Greek), `Windows1252` (Western), `Iso88591` | No Cyrillic (`Windows1251`) or Central European (`Windows1250`) tables or language fallback mappings. |
| [SubtitleDownloader.cpp](../libs/ScraperCore/SubtitleDownloader.cpp) (`extractSubtitlePayload`, `L628`) | Validates plain text and extracts **stored** (method `0`) PKZIP entries; no `zlib` present in repo | Rejects **deflate** (method `8`) `.zip` archives returned by subtitle providers. |
| [MetadataMerge.h](../libs/ScraperCore/MetadataMerge.h) (`diffMovie`, `diffTvShow`, `diffSong`) | Computes side-by-side `FieldDiffRow` lists | No provenance-annotated diff overload or CLI/TUI dry-run formatter showing winning provider and manual-edit locks. |
| [BatchMediaRunner.h](../libs/MediaCore/BatchMediaRunner.h) | Runs batch jobs and returns aggregate `BatchRunResult` counts | No persistent queue of failed/rate-limited (`429`/`5xx`/circuit-open) items to retry once cooldown expires. |

---

## 2. Target Architecture

### ASCII Diagram: Section 2.7 Modules

```
+-------------------------------------------------------------------------------+
|                   SECTION 2.7 NET-NEW SCRAPER CAPABILITIES                    |
|                                                                               |
|  [A. Extended Subtitle Encodings]                                             |
|    SubtitleEncoding += Windows1251, Windows1250                               |
|    defaultFallbackForLang():                                                  |
|      el/ell/gre                -> Windows1253                                 |
|      ru/uk/bg/be/mk/sr         -> Windows1251                                 |
|      pl/cs/sk/hu/ro/hr/sl      -> Windows1250                                 |
|      other                     -> Windows1252                                 |
|                                                                               |
|  [B. Bounded RFC 1951 Inflate (ZipInflate.{h,cpp})]                           |
|    PKZIP local header (method == 8, deflate)                                  |
|         │                                                                     |
|         ▼                                                                     |
|    inflateDeflate(src, maxOutBytes <= 4 MiB, out)                             |
|      • BTYPE 00 (stored), 01 (fixed Huffman), 10 (dynamic Huffman)            |
|      • Strict bit-reader bounds + Huffman code-length validation              |
|      • Hard output cap (zip-bomb guard) + zero raw new/delete                 |
|                                                                               |
|  [C. Provenance-Aware Scrape Diff Preview]                                    |
|    diffMovieProv(current, scraped, prov, winningProvider) -> FieldDiffRow[]   |
|    formatDiffText(rows) / formatDiffJson(rows)  [CLI & TUI dry-run]           |
|                                                                               |
|  [D. Persistent Batch Retry Queue (BatchRetryQueue.{h,cpp})]                  |
|    <dataDir>/batch_retry.json  [atomic JSON, <= 256 KiB, <= 1024 items]       |
|      • enqueue(key, mediaKind, providerId, err, nowMs, retryAfterMs)          |
|      • collectDue(nowMs, maxItems) -> ready items whose nextRetryAtMs <= now  |
|      • markSucceeded(key) / pruneExhausted(maxAttempts)                       |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Data & Safety Flow

```mermaid
flowchart TD
    subgraph Enc["A. SubtitleEncoding"]
        E1["SubtitleEncoding enum<br/>+ Windows1251, Windows1250"] --> E2["Static 128-entry constexpr tables"]
    end

    subgraph Zip["B. ZipInflate (RFC 1951)"]
        Z1["PKZIP entry"] --> Z2{"Method?"}
        Z2 -->|0 Stored| Z3["Existing bounds copy"]
        Z2 -->|8 Deflate| Z4["inflateDeflate()<br/>maxOut = 4 MiB"]
        Z2 -->|Other| Z5["Reject"]
        Z3 & Z4 --> Z6["Validate 0 NULs &amp; <= 4 MiB"]
    end

    subgraph Diff["C. Diff Preview"]
        D1["diffMovieProv()"] --> D2["Attach providerId &amp; manualLock"]
        D2 --> D3["formatDiffText() / formatDiffJson()"]
    end

    subgraph Retry["D. BatchRetryQueue"]
        R1["429 / 5xx / CircuitOpen"] --> R2["enqueue() with nextRetryAtMs"]
        R2 --> R3["save() atomic JSON"]
        R3 --> R4["collectDue(nowMs) -> re-scrape"]
        R4 -->|Ok| R5["markSucceeded()"]
        R4 -->|Fail &lt; max| R2
        R4 -->|Attempts exhausted| R6["pruneExhausted()"]
    end

    subgraph T23["Tier 2/3 Integration"]
        CLI["apps/cli: subs --encoding cp1251|cp1250<br/>scraper diff --json | scraper retry list|run|prune"]
        TUI["apps/tui: diff preview modal &amp; retry count"]
        QT["libs/FileManagerQt + apps/gui-qt:<br/>ScrapeMatchDialog provenance badge &amp; retry helpers"]
    end

    Enc --> CLI
    Diff --> CLI & TUI & QT
    Retry --> CLI & TUI & QT
```

---

## 3. Detailed Design

### 3.1 Part A: `Windows-1251` & `Windows-1250` (`libs/ScraperCore/SubtitleEncoding.{h,cpp}`)

- Append two enumerators to `SubtitleEncoding`:
  - `Windows1251` (Cyrillic: Russian, Ukrainian, Bulgarian, Belarusian, Macedonian, Serbian)
  - `Windows1250` (Central European: Polish, Czech, Slovak, Hungarian, Romanian, Croatian, Slovenian)
- Add static `constexpr std::array<std::uint16_t, 128U>` tables (`kCp1251`, `kCp1250`) following the existing `kCp1253` pattern (`0x0000U` marks undefined slots -> `U+FFFD`).
- Extend `defaultFallbackForLang(LanguageCode lang) noexcept` (remains zero-heap, `noexcept`):
  - `el`, `ell`, `gre` -> `Windows1253`
  - `ru`, `rus`, `uk`, `ukr`, `bg`, `bul`, `be`, `bel`, `mk`, `mkd`, `sr`, `srp` -> `Windows1251`
  - `pl`, `pol`, `cs`, `ces`, `cze`, `sk`, `slk`, `slo`, `hu`, `hun`, `ro`, `ron`, `rum`, `hr`, `hrv`, `sl`, `slv` -> `Windows1250`
  - fallback -> `Windows1252`
- Extend CLI `--encoding` parser in `apps/cli/CliAppMedia.cpp` to accept `cp1251`/`windows-1251` and `cp1250`/`windows-1250`.

### 3.2 Part B: Bounded RFC 1951 Inflate (`libs/ScraperCore/ZipInflate.{h,cpp}`)

Zero external dependencies (no `zlib`), pure C++17, strictly bounded against malformed streams and zip bombs:

```cpp
enum class InflateError : std::uint8_t {
    Ok = 0U,
    InvalidStream,
    OutputTooLarge,
    TruncatedInput
};

[[nodiscard]] InflateError inflateDeflate(const std::uint8_t* src,
                                          std::size_t srcLen,
                                          std::size_t maxOutBytes,
                                          std::vector<std::uint8_t>& out);
```

- Supports all 3 RFC 1951 block types:
  - `BTYPE = 00`: uncompressed stored block (validates `LEN == ~NLEN`).
  - `BTYPE = 01`: fixed Huffman codes.
  - `BTYPE = 10`: dynamic Huffman codes (code-length alphabet, RLE symbols `16`/`17`/`18`, oversubscribed/incomplete tree check).
- Rejects `BTYPE = 11` (reserved).
- Hard caps:
  - `maxOutBytes <= SubtitleDownloader::kMaxPayloadBytes` (4 MiB).
  - Back-reference distance checked against current output size (no OOB read).
  - Maximum compression ratio sanity check / immediate abort with `OutputTooLarge` on exceeding `maxOutBytes`.
- Wire into `SubtitleDownloader::extractSubtitlePayload()` when PKZIP compression method == `8U` (deflate):
  - Rejects encrypted entries (general-purpose bit `0x0001`).
  - Validates safe entry filename (no `..`, no NUL).
  - Rejects extracted payload containing NUL bytes.

### 3.3 Part C: Provenance-Annotated Scrape Diff Preview (`MetadataMerge.{h,cpp}`)

- Reuse existing `FieldDiffRow` and add a lightweight annotated view struct (keeping existing `FieldDiffRow` ABI intact):
  ```cpp
  struct FieldDiffProvRow final {
      FieldDiffRow diff{};
      std::string currentProvider{}; ///< Prior winning provider (or "manual").
      std::string nextProvider{};    ///< Incoming candidate provider.
      bool lockedManual{false};      ///< True when FieldOrigin::isManualEdit is set.
  };
  ```
- Add:
  - `[[nodiscard]] static std::vector<FieldDiffProvRow> diffMovieProv(const tfm::media::Movie& current, const tfm::media::Movie& scraped, const tfm::media::FieldProvenanceMap& prov, std::string_view nextProvider);`
  - `[[nodiscard]] static std::string formatDiffText(const std::vector<FieldDiffProvRow>& rows);`
  - `[[nodiscard]] static std::string formatDiffJson(const std::vector<FieldDiffProvRow>& rows);`
- Pure read-only dry-run: never mutates `current` or `prov`.

### 3.4 Part D: Persistent Batch Retry Queue (`libs/ScraperCore/BatchRetryQueue.{h,cpp}`)

Atomic JSON store (`<dataDir>/batch_retry.json`) via `IFileSystem` + `JsonLite`:

- **Limits:** `kMaxFileBytes = 256 KiB`, `kMaxEntries = 1024U`, `kDefaultMaxAttempts = 5U`, `kBaseBackoffMs = 30000LL` (30 s exponential, capped at 6 h).
- **Safety:** path-traversal guard (rejects empty, NUL, `..`), schema `"version": 1`, leaves in-memory state intact on corrupt/oversized `load()`.
- **Core struct & API:**
  ```cpp
  struct RetryItem final {
      std::string itemKey{};           ///< Stable media key (e.g. "movie:/path/file.mkv").
      ScraperMediaKind mediaKind{ScraperMediaKind::Movie};
      std::string providerId{};        ///< Optional provider slug that failed.
      ScraperError lastError{ScraperError::NetworkError};
      std::uint32_t attempts{0U};
      std::int64_t nextRetryAtMs{0};
      std::int64_t updatedAtMs{0};
  };
  ```
  - `[[nodiscard]] bool load(const tfm::file::IFileSystem& fs, std::string_view filePath);`
  - `[[nodiscard]] bool save(tfm::file::IFileSystem& fs, std::string_view filePath) const;`
  - `bool enqueue(std::string_view itemKey, ScraperMediaKind kind, std::string_view providerId, ScraperError err, std::int64_t nowMs, std::int64_t retryAfterMs = 0);`
  - `[[nodiscard]] std::vector<RetryItem> collectDue(std::int64_t nowMs, std::size_t maxItems = 64U) const;`
  - `bool markSucceeded(std::string_view itemKey);`
  - `std::size_t pruneExhausted(std::uint32_t maxAttempts = kDefaultMaxAttempts);`

### 3.5 Tier 2/3 Integration (CLI, TUI, and GUI)

| Capability | Tier 2 (`libs/FileManagerQt`) | CLI (`apps/cli`) | TUI (`apps/tui`) | GUI (`apps/gui-qt`) |
| :--- | :--- | :--- | :--- | :--- |
| **A. CP1251 / CP1250** | Automatic via `EncodingPolicy::NormalizeToUtf8` + language fallback | Accept `cp1251`/`windows-1251` and `cp1250`/`windows-1250` in `--encoding` (`CliAppMedia.cpp`) | Automatic via `NormalizeToUtf8` in `TuiActions.cpp` | Automatic via `NormalizeToUtf8` in `FileManagerControllerMedia.cpp` |
| **B. Deflate ZIP subs** | Transparent inside `SubtitleDownloader::extractSubtitlePayload()` | Transparent (zero flag changes) | Transparent | Transparent |
| **C. Provenance diff preview** | `FileManagerController::diffMovieWithProv(row, scraped, prov, nextProvider)` | Optional `scraper diff` dry-run output using `formatDiffText()` / `formatDiffJson()` (`--json`) | Show `[LOCKED]` / provider tag in scrape preview modal lines (`TuiApp.cpp`) | Display provider & manual-lock indicator in `ScrapeMatchDialog` diff table |
| **D. BatchRetryQueue** | `loadRetryQueue(path)`, `retryQueueDueCount()`, `enqueueRetryItem(...)`, `pruneRetryQueue()` | `tfm-cli scraper retry list|prune [--json] [--data-dir <dir>]` | Status summary of pending retry count when `batch_retry.json` exists | Optional retry count badge / clear action in diagnostics or batch status |

---

## 4. Verifiable Implementation Steps

Each step follows `Step -> verify: [check]`:

1. **CP1251 & CP1250 tables (`SubtitleEncoding.{h,cpp}`, `CliAppMedia.cpp`):**
   - Add `Windows1251`, `Windows1250`, static tables, language fallbacks, and CLI `--encoding` aliases.
   - Verify: `TestNetNewCapabilities` transcodes Russian/Polish samples accurately + zero-heap check on `defaultFallbackForLang()`.

2. **Bounded RFC 1951 inflate (`ZipInflate.{h,cpp}`, `SubtitleDownloader.cpp`, CMake):**
   - Implement `inflateDeflate()` supporting block types `00`, `01`, `10` with strict bounds.
   - Wire into `SubtitleDownloader::extractSubtitlePayload()` for method `8`.
   - Verify: stored, fixed-Huffman, dynamic-Huffman, zip-bomb (`> 4 MiB`), truncated, encrypted, and bad-distance tests pass.

3. **Provenance diff preview (`MetadataMerge.{h,cpp}`):**
   - Add `FieldDiffProvRow`, `diffMovieProv()`, `formatDiffText()`, and `formatDiffJson()`.
   - Verify: manual-edit lock flags, provider attribution, JSON escaping, and unchanged legacy `diffMovie()` tests pass.

4. **Persistent batch retry queue (`BatchRetryQueue.{h,cpp}`, CMake):**
   - Implement bounded atomic JSON queue with exponential backoff, `retryAfterMs` override, `collectDue()`, `markSucceeded()`, and `pruneExhausted()`.
   - Verify: round-trip persistence, backoff doubling + cap, corrupt/oversized/traversal rejection, and `kMaxEntries` cap tests pass.

5. **Tier 2/3 wiring (`CliAppMedia.cpp`, `CliAppScrape.cpp`, `CliParser.cpp`, `FileManagerController.{h,cpp}`, `ScrapeMatchDialog.{h,cpp}`, `TuiApp.cpp`):**
   - Wire `cp1251`/`cp1250` aliases in CLI `--encoding`.
   - Wire `diffMovieWithProv()` into `FileManagerController` and provider/manual-lock column display in `ScrapeMatchDialog` and `TuiApp`.
   - Wire `BatchRetryQueue` helpers into `FileManagerController` and CLI `scraper retry list|prune [--json] [--data-dir <dir>]`.
   - Verify: `TestCliApp`, `TestTuiParity`, and `TestFileManagerQt` cover CLI encoding aliases, retry list/prune JSON output, and locked-manual diff rows.

6. **Full compliance & regression gate:**
   - Verify: full `ctest --test-dir build --output-on-failure` (100% pass, 0 warnings), `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.

---

## 5. Edge-Case & MC/DC Test Matrix

| Area | Case | Expected Result |
| :--- | :--- | :--- |
| **Encoding** | CP1251 Cyrillic `"Привет"` bytes | Clean UTF-8 `"\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82"` |
| **Encoding** | CP1250 Polish `"Łódź"` bytes | Clean UTF-8 `"\xC5\x81\xC3\xB3\x64\xC5\xBA"` |
| **Encoding** | `defaultFallbackForLang("ru"/"pl"/"el"/"en")` | `Windows1251` / `Windows1250` / `Windows1253` / `Windows1252` (zero-heap) |
| **ZipInflate** | Deflate `BTYPE=00` stored block + bad `~NLEN` | Valid output / `InvalidStream` |
| **ZipInflate** | Deflate `BTYPE=01` fixed Huffman `.srt` payload | Exact round-trip match |
| **ZipInflate** | Deflate `BTYPE=10` dynamic Huffman `.srt` payload | Exact round-trip match |
| **ZipInflate** | `BTYPE=11` reserved block | `InvalidStream` |
| **ZipInflate** | Zip-bomb expanding past `4 MiB` | `OutputTooLarge` (no OOM) |
| **ZipInflate** | Distance > current output length / truncated stream | `InvalidStream` / `TruncatedInput` |
| **SubtitleDownloader** | Deflate PKZIP `.srt` extraction | Returns clean UTF-8 text |
| **SubtitleDownloader** | Encrypted PKZIP entry (flag `0x0001`) | Returns `false` |
| **DiffPreview** | Field with `isManualEdit = true` | `lockedManual == true`, `currentProvider == "manual"` |
| **DiffPreview** | `formatDiffJson()` with quotes/newlines | Valid escaped JSON |
| **BatchRetryQueue** | Enqueue + save + reload round-trip | Preserves `attempts`, `nextRetryAtMs`, `providerId` |
| **BatchRetryQueue** | Repeated failures without `retryAfterMs` | Exponential backoff capped at 6 h |
| **BatchRetryQueue** | `retryAfterMs` supplied from `429` header | Overrides default backoff |
| **BatchRetryQueue** | `collectDue(nowMs)` before vs after cooldown | Excluded before, included at/after |
| **BatchRetryQueue** | `pruneExhausted(maxAttempts)` | Removes only items with `attempts >= maxAttempts` |
| **BatchRetryQueue** | Traversal path / corrupt JSON / `> 256 KiB` | Returns `false`, leaves existing entries intact |
| **CLI (`subs`)** | `--encoding cp1251` / `cp1250` | Accepted and passed to `saveSidecar()` |
| **CLI (`scraper retry`)** | `retry list --json` & `retry prune --data-dir <dir>` | Reports pending count, removes exhausted entries atomically |
| **GUI (`ScrapeMatchDialog`)** | Diff row with `lockedManual == true` | Displays manual lock badge and prior provider |
| **Tier 2 (`FileManagerQt`)** | `loadRetryQueue()` + `pruneRetryQueue()` | Persists atomically across controller instances |

---

## 6. Out of Scope / Deferred

- **Statistical encoding detection (CJK/Arabic `uchardet`/ICU):** tracked in [subtitle_encoding_and_archives_plan.md](subtitle_encoding_and_archives_plan.md).
- **Multi-entry ZIP subtitle pickers / RAR/7z archives:** tracked in [subtitle_encoding_and_archives_plan.md](subtitle_encoding_and_archives_plan.md).
- **Automatic background retry daemon:** callers invoke `BatchRetryQueue::collectDue()` explicitly when online or from scheduled CLI/GUI refresh runs.
