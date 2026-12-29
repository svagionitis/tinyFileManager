# Implementation Plan: Statistical Encoding Detection & Multi-Entry Subtitle Archives (*Implemented*)

> Parent roadmap: [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md) (Section 2.8) | Related: [scraper_net_new_capabilities_plan.md](scraper_net_new_capabilities_plan.md) | [scraper_matching_quality_plan.md](scraper_matching_quality_plan.md)

Detailed plan for closing the remaining two subtitle gaps from Section 2.8:
1. **Statistical encoding detection** for CJK (`Shift_JIS`, `GB18030`, `Big5`, `EUC-KR`) and Arabic (`Windows-1256`), plus confidence-scored disambiguation between 8-bit codepages (`Windows-1251`, `Windows-1250`, `Windows-1253`, `Windows-1252`).
2. **Multi-entry ZIP / RAR / 7z subtitle extraction** with deterministic entry selection, strict archive-bomb/traversal guards, and safe external extraction for RAR/7z.

Default Tier 1 builds remain **pure C++17, zero Qt, zero `std::regex`, and zero mandatory external dependencies**.

---

## 1. Current State & Exact Gap

| Component | Current State | Gap |
| :--- | :--- | :--- |
| [SubtitleEncoding.h](../libs/ScraperCore/SubtitleEncoding.h) | Supports `Auto`, `Utf8`, `Utf16Le`, `Utf16Be`, `Windows1253`, `Windows1252`, `Windows1251`, `Windows1250`, `Iso88591` via BOM, strict UTF-8 check, and language fallback. | No `Windows1256` (Arabic), no CJK codepages, and no content-based statistical detection when language tag is missing or wrong. |
| [SubtitleDownloader.cpp](../libs/ScraperCore/SubtitleDownloader.cpp) (`extractSubtitlePayload`) | Extracts the **first** valid stored (method `0`) or deflate (method `8` via `ZipInflate`) `.srt`/`.vtt`/`.ass` entry in a PKZIP archive. | Cannot list or pick the best episode/language entry inside multi-entry season-pack `.zip` files; rejects `.rar` and `.7z` archives. |

---

## 2. Part A: Statistical Encoding Detection (`SubtitleEncoding` + Optional `uchardet`)

### Architecture Decision

- **Default (zero external deps):** Add a bounded, heuristic single-pass detector (`scoreByteDistribution()`) in `SubtitleEncoding.{h,cpp}` + `Windows1256` (Arabic) static 128-entry table + `defaultFallbackForLang("ar"/"ara")` mapping.
- **Optional full statistical detector (`TFM_ENABLE_UCHARDET=OFF`):** Isolate `uchardet` behind an optional CMake flag (like `TFM_ENABLE_CURL` / `TFM_ENABLE_WHISPER`) to handle full CJK multi-byte statistical models (`Shift_JIS`, `EUC-JP`, `EUC-KR`, `GB18030`, `Big5`) without bloating zero-dep Tier 1 builds or hand-rolling fragile megabyte frequency tables.

### ASCII Diagram: Encoding Detection Pipeline

```
+-------------------------------------------------------------------------------+
|                      normalizeSubtitleUtf8(rawBytes, hint, fallback)          |
|                                                                               |
|  1. Explicit hint != Auto  -------------------------> Decode with hint        |
|  2. BOM present (UTF-8 / UTF-16 LE / UTF-16 BE) ----> Strip BOM & decode      |
|  3. Strict RFC 3629 UTF-8 valid --------------------> Return clean UTF-8      |
|  4. [Optional] TFM_HAS_UCHARDET confidence >= 0.70 -> Decode via uchardet     |
|  5. Built-in zero-dep detector (<= 64 KiB sample):                            |
|       • High-bit ratio & valid 2-byte lead/trail check (CP1256 Arabic)        |
|       • 8-bit frequency hints (CP1253 Greek / CP1251 Cyrillic /               |
|         CP1250 Central European / CP1252 Western)                             |
|       • Rejects ambiguous low-confidence guess -> use language fallback       |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Detection & Normalization Flow

```mermaid
flowchart TD
    IN["rawBytes (<= 4 MiB)"] --> HINT{"hint != Auto?"}
    HINT -->|Yes| DEC["Decode with hint"]
    HINT -->|No| BOM{"UTF-8 / UTF-16 BOM?"}
    BOM -->|Yes| DEC
    BOM -->|No| UTF8{"Valid RFC 3629 UTF-8?"}
    UTF8 -->|Yes| OK["Return clean UTF-8 (LF)"]
    UTF8 -->|No| UCH{"TFM_HAS_UCHARDET<br/>conf >= 0.70?"}
    UCH -->|Yes| DEC
    UCH -->|No| HEUR["scoreByteSample(<= 64 KiB)<br/>CP1253 / CP1251 / CP1250 / CP1256 / CP1252"]
    HEUR -->|Clear winner| DEC
    HEUR -->|Ambiguous| FB["defaultFallbackForLang(lang)"] --> DEC
    DEC --> OK
```

### New Enumerators & Helpers

- Append to `SubtitleEncoding`:
  - `Windows1256` (Arabic: static `constexpr std::array<std::uint16_t, 128U>` table).
- Extend `defaultFallbackForLang(LanguageCode lang) noexcept` (zero-heap):
  - `ar`, `ara` -> `Windows1256`.
- Add `detectEncodingSample(std::string_view bytes, SubtitleEncoding fallback, float* outConfidence = nullptr) noexcept`:
  - Zero-heap, `noexcept`, scans at most `64 KiB`.
  - Computes non-ASCII ratio and language-range byte counts (`0xC0..0xFF` patterns + common punctuation bytes) to score `Windows1253`, `Windows1251`, `Windows1256`, `Windows1250`, and `Windows1252`.
  - Falls back to `fallback` when sample has insufficient non-ASCII bytes (`< 16`) or margin between top two scores is too small.
- Add optional CMake flag `TFM_ENABLE_UCHARDET` (`OFF` by default) for full CJK/Arabic statistical detection (`Shift_JIS`, `EUC-JP`, `EUC-KR`, `GB18030`, `Big5`).

---

## 3. Part B: Multi-Entry ZIP, RAR & 7z Subtitle Extraction

### Architecture Decision

- **Multi-entry PKZIP (in-process, zero deps):** Extend existing PKZIP reader using `ZipInflate` (methods `0` stored and `8` deflate). Never loads non-subtitle entries or exceeds `kMaxPayloadBytes` (4 MiB).
- **RAR & 7z (safe external CLI seam, zero bundled decompressor):** Hand-rolling RAR5/LZMA2 decoders is high risk and out of scope for a zero-dep C++17 core library. Provide an `ISubtitleArchive` / `ExternalArchiveExtractor` adapter invoking `7z` or `unrar` via **argv-only** `ProcessPipe` (no shell, strict timeout, output size cap, single-file stdout extraction).

### ASCII Diagram: Multi-Entry Archive Selection & Extraction

```
+-------------------------------------------------------------------------------+
|               SubtitleArchive (libs/ScraperCore, Zero Qt)                     |
|                                                                               |
|  [Format Sniff] (magic bytes, zero-heap, noexcept)                            |
|    • "PK\x03\x04"           -> Zip   (in-process, multi-entry via ZipInflate) |
|    • "Rar!\x1A\x07\x00/01"  -> Rar   (external 7z / unrar argv-only)          |
|    • "7z\xBC\xAF\x27\x1C"   -> SevenZ (external 7z argv-only)                 |
|    • otherwise              -> PlainText (direct UTF-8/codepage normalize)    |
|                                                                               |
|  [1. List Entries] (<= 256 entries, reject "..", NUL, abs paths, encrypted)   |
|    -> ArchiveEntry { index, name, ext, uncompressedSize, encrypted }          |
|                                                                               |
|  [2. Rank & Select] (selectBestEntry(entries, videoName, season, ep, lang))   |
|    Priority: exact SxxEyy match > language token > release token > .srt >     |
|              .ass/.ssa > .vtt > index order                                   |
|                                                                               |
|  [3. Extract Single Entry] (hard cap <= 4 MiB, 0 NUL bytes in final text)     |
|    -> SubtitleDownloader::extractSubtitlePayload() keeps backward compat      |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Extraction Decision Flow

```mermaid
flowchart TD
    RAW["Raw Archive Bytes"] --> SNIFF{"sniffArchiveKind()<br/>Magic Bytes"}
    SNIFF -->|PlainText| NORM["normalizeSubtitleUtf8()"]
    SNIFF -->|Zip| ZLIST["listZipEntries() (<= 256)<br/>Reject encrypted / traversal"]
    SNIFF -->|Rar / SevenZ| EXT{"External 7z / unrar<br/>configured?"}
    EXT -->|No| FAIL["Return false (UnsupportedArchive)"]
    EXT -->|Yes| ELIST["argv-only list (timeout, <= 256)"]
    ZLIST & ELIST --> PICK["selectBestEntry()<br/>S/E > lang > tokens > .srt"]
    PICK --> EXTR["Extract single entry<br/>cap <= 4 MiB (zip-bomb guard)"]
    EXTR --> NORM
```

### Proposed Files (`libs/ScraperCore/`)

```
libs/ScraperCore/
├── SubtitleEncoding.h/.cpp       # + Windows1256 table, ar fallback, detectEncodingSample()
├── SubtitleArchive.h/.cpp        # ArchiveKind, ArchiveEntry, sniff, listZip, selectBest,
│                                 # extractZipEntry, ExternalArchiveExtractor (7z/unrar argv)
└── SubtitleDownloader.h/.cpp     # Keep extractSubtitlePayload() API intact; add overload
                                  # taking SubtitleMatchContext for smart multi-entry selection
```

---

## 4. Security & Safety Invariants

1. **Archive-bomb & DoS caps:**
   - Maximum archive input size: `16 MiB` (listing), `4 MiB` extracted single subtitle payload.
   - Maximum entries scanned: `256` entries (stops scanning further entries safely).
   - `ZipInflate` enforces `maxOutBytes <= 4 MiB` on deflate streams.
   - External extractor (`7z` / `unrar`) runs with a bounded wall-clock timeout (e.g., `10 s`) and aborts if stdout exceeds `4 MiB`.
2. **Path-traversal & symlink safety:**
   - Reject entry names containing `..`, leading `/` or `\`, drive letters (`C:`), or NUL bytes.
   - Extract strictly **to stdout** (in-memory) rather than unpacking arbitrary files onto disk — eliminates symlink/overwrite/zip-slip vulnerabilities completely.
3. **No shell interpolation:** External `7z` / `unrar` invocation uses argv arrays via `ProcessPipe` only, never `system()` / `popen()`.
4. **Encrypted archives:** Reject PKZIP entries with general-purpose bit `0x0001` and pass non-interactive flags (`-p-`) to `7z` / `unrar` so they never hang on password prompts.
5. **Backward compatibility:** Existing 2-argument `SubtitleDownloader::extractSubtitlePayload(rawBytes, outText)` continues working identically for single-entry ZIP and plain text callers.
6. **Zero-heap fast paths:** `sniffArchiveKind()` and `defaultFallbackForLang()` remain `noexcept` with zero dynamic allocations.

---

## 5. Verifiable Implementation Steps

Each step follows `Step -> verify: [check]`:

1. **Extend `SubtitleEncoding.{h,cpp}` (`Windows1256`, `ar` fallback, `detectEncodingSample()`):**
   - Add static `kCp1256` table and Arabic fallback mapping.
   - Implement zero-heap bounded `detectEncodingSample()` (`<= 64 KiB`).
   - Verify: unit tests verify CP1256 Arabic round-trip, `defaultFallbackForLang("ar")`, heuristic disambiguation (CP1253/CP1251/CP1250/CP1256), ambiguous fallback, and `ZeroHeapGuard`.
2. **Add `SubtitleArchive.{h,cpp}` (sniff, multi-entry ZIP list/select/extract):**
   - Implement `sniffArchiveKind()`, `listZipEntries()`, `selectBestEntry()`, and `extractZipEntry()`.
   - Reject traversal, absolute paths, encrypted entries, `> 256` entries, and `> 4 MiB` outputs.
   - Verify: unit tests cover multi-entry season-pack ZIP selecting exact `S01E03` + language match, skipping non-subtitle/encrypted/traversal entries, deflate + stored entries, zip-bomb rejection, and `ZeroHeapGuard` on `sniffArchiveKind()`.
3. **Wire context-aware overload into `SubtitleDownloader.{h,cpp}`:**
   - Add `extractSubtitlePayload(rawBytes, ctx, outText)` reusing `SubtitleArchive`; keep 2-arg overload forwarding with default context.
   - Verify: existing `TestSubtitleDownloader` and `TestNetNewCapabilities` pass unchanged.
4. **Add `ExternalArchiveExtractor` (RAR / 7z argv-only seam):**
   - Add injectable command runner seam for deterministic offline unit tests (no real `7z`/`unrar` required in CI).
   - Verify: tests confirm argv safety (no shell metacharacters interpreted), timeout handling, stdout `> 4 MiB` abort, encrypted prompt guard, and clean error when binary is absent.
5. **Optional `TFM_ENABLE_UCHARDET` adapter (follow-up opt-in CMake flag):**
   - Default `OFF` to keep Tier 1 dependency-free.
   - Verify: default build unchanged; opt-in build decodes Shift-JIS/GB18030/EUC-KR fixtures cleanly.
6. **Full compliance & regression gate:**
   - Verify: full `ctest --test-dir build --output-on-failure`, `./scripts/ci_sanitize_runner.sh asan ubsan`, `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.

---

## 6. Edge-Case & Security Test Matrix

| Area | Case | Expected Result |
| :--- | :--- | :--- |
| **Encoding** | CP1256 Arabic bytes (`"مرحبا"`) | Clean UTF-8 output |
| **Encoding** | `defaultFallbackForLang("ar")` | `Windows1256` (zero-heap) |
| **Encoding** | Greek/Cyrillic/Arabic sample with `Auto` + wrong fallback | Heuristic picks right codepage above confidence threshold |
| **Encoding** | Short ambiguous sample (`< 16` non-ASCII bytes) | Respects caller `fallback` |
| **Archive Sniff** | `PK\x03\x04`, `Rar!\x1A\x07\x00`, `Rar!\x1A\x07\x01`, `7z\xBC\xAF\x27\x1C`, plain `.srt` | Exact `ArchiveKind` (zero-heap) |
| **Multi-ZIP** | 5-entry season pack (`S01E01`..`S01E05`, mixed `.srt`/`.nfo`/`.ass`) | Selects exact matching episode & prefers `.srt` |
| **Multi-ZIP** | Entry with `../evil.srt`, `/abs.srt`, `C:\a.srt`, or encrypted flag | Skipped/rejected safely |
| **Multi-ZIP** | Entry inflating past `4 MiB` | Rejected (`OutputTooLarge`), no OOM |
| **Multi-ZIP** | Archive with `> 256` entries | Stops scanning cleanly at cap |
| **RAR / 7z** | Filename containing `; rm -rf /` or `$(id)` | Passed as literal argv element (no shell execution) |
| **RAR / 7z** | Missing `7z` / `unrar` binary | Returns `false` cleanly without crash |
| **RAR / 7z** | Stdout exceeding `4 MiB` or timeout | Aborted cleanly |

---

## 7. Out of Scope / Deferred

- **In-process RAR5 / LZMA2 C++ decoders:** Intentionally omitted; argv-only external `7z` / `unrar` keeps attack surface and maintenance minimal.
- **Bundled megabyte CJK frequency tables in Tier 1:** Handled via optional `-DTFM_ENABLE_UCHARDET=ON`.
- **Disk-based archive extraction:** Always extract single subtitle entry to memory/stdout to prevent zip-slip and symlink attacks.
