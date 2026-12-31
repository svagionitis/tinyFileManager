# `uchardet` Replacement / Removal Implementation Plan

## 1. Goal & Current Findings

Evaluate and retire the optional `TFM_ENABLE_UCHARDET` external dependency in [cmake/Dependencies.cmake](../cmake/Dependencies.cmake) and [libs/ScraperCore/SubtitleEncoding.cpp](../libs/ScraperCore/SubtitleEncoding.cpp), relying purely on the built-in zero-heap C++17 detector (`detectEncodingSample()`).

Parent guide: [docs/dependency_vendoring_guide.md](dependency_vendoring_guide.md).

### Key Code Finding
Inspecting [libs/ScraperCore/SubtitleEncoding.cpp](../libs/ScraperCore/SubtitleEncoding.cpp#L446-L479) shows that the `TFM_HAS_UCHARDET` branch:
- Only maps **6 single-byte codepages**: `WINDOWS-1253`, `WINDOWS-1251`, `WINDOWS-1250`, `WINDOWS-1256`, `WINDOWS-1252`, and `ISO-8859-1`.
- Does **not** decode CJK multi-byte encodings (`Shift_JIS`, `EUC-JP`, `EUC-KR`, `GB18030`, `Big5`) — those are ignored and fall through.
- Duplicates the exact same 6 codepages already handled by the zero-heap built-in `detectEncodingSample()` heuristic immediately below it.
- Allocates on the heap (`uchardet_new()`), violating the zero-heap `noexcept` contract of `detectEncodingSample()`.
- Adds licensing friction if vendored (`uchardet` is MPL 1.1 / GPL 2.0 / LGPL 2.1, unlike Public Domain `sqlite3`/`lzmasdk` or MIT `stb_image.h`).

---

## 2. Decision Matrix

| Option | Effort | Zero External Deps | Zero-Heap `noexcept` | Recommendation |
| :--- | :--- | :--- | :--- | :--- |
| **A. Remove `TFM_ENABLE_UCHARDET` & harden built-in heuristic** | Low | Yes | **Yes** | **Recommended** — eliminates dead complexity and restores the `noexcept` / zero-heap invariant. |
| **B. Vendor `uchardet` under `third_party/uchardet/`** | Medium | Yes | No | Only justified if CJK multi-byte decoders (`Shift_JIS`, `GB18030`, `Big5`, `EUC-KR`) are also added to `SubtitleEncoding`. |

---

## 3. Architecture (Option A — Recommended)

### ASCII Diagram

```text
+----------------------------------------------------------------------+
|                SubtitleEncoding::detectEncodingSample()              |
|                                                                      |
|  rawBytes (<= 64 KiB sample, zero-heap, noexcept)                    |
|        |                                                             |
|        +--> 1. BOM check (UTF-8 / UTF-16LE / UTF-16BE) -> conf 1.0   |
|        +--> 2. Strict RFC 3629 UTF-8 validation        -> conf 1.0   |
|        +--> 3. Pure C++17 byte-distribution scorer                   |
|                (CP1253 / CP1251 / CP1256 / CP1250 / CP1252)          |
|                |-- Clear winner -> detected codepage + confidence    |
|                |-- Ambiguous    -> caller language fallback          |
+----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    IN["rawBytes (std::string_view, <= 64 KiB)"] --> BOM{"UTF-8 / UTF-16 BOM?"}
    BOM -->|Yes| RET1["Return BOM encoding (conf = 1.0)"]
    BOM -->|No| UTF8{"Valid RFC 3629 UTF-8?"}
    UTF8 -->|Yes| RET2["Return Utf8 (conf = 1.0)"]
    UTF8 -->|No| HEUR["Pure C++17 byte-frequency scorer<br/>(CP1253, CP1251, CP1256, CP1250, CP1252)"]
    HEUR -->|Confident| RET3["Return winning codepage"]
    HEUR -->|Ambiguous / short| FALL["Return language fallback"]
```

---

## 4. Exact File Changes (Option A)

1. **[libs/ScraperCore/SubtitleEncoding.cpp](../libs/ScraperCore/SubtitleEncoding.cpp):**
   - Remove `#if defined(TFM_HAS_UCHARDET)` `#include <uchardet.h>` (lines 15–16) and adapter block (lines 446–479).
   - Confirm `detectEncodingSample()` remains strictly zero-heap and `noexcept` (ERR55-CPP).
2. **[libs/ScraperCore/CMakeLists.txt](../libs/ScraperCore/CMakeLists.txt):**
   - Remove the `if(TFM_HAS_UCHARDET)` block (lines 162–165).
3. **[cmake/Dependencies.cmake](../cmake/Dependencies.cmake):**
   - Remove section `# 6. Optional uchardet statistical subtitle encoding detection` (lines 220–237).
4. **[CMakeLists.txt](../CMakeLists.txt):**
   - Remove `option(TFM_ENABLE_UCHARDET ...)` (line 35).
5. **Tests ([tests/ScraperCoreTests/TestEncodingAndArchives.cpp](../tests/ScraperCoreTests/TestEncodingAndArchives.cpp)):**
   - Verify/add characterization tests locking `detectEncodingSample()` accuracy and confidence across all 5 legacy codepages (`CP1253` Greek, `CP1251` Cyrillic, `CP1256` Arabic, `CP1250` Central European, `CP1252` Western European), ambiguous short inputs (fallback returned), UTF-8 BOM/no-BOM, UTF-16LE/BE BOM, and `> 64 KiB` truncation cap.
   - Add a `ZeroHeapGuard` assertion confirming `detectEncodingSample()` performs `0` heap allocations.
6. **Docs:**
   - Update [docs/subtitle_encoding_and_archives_plan.md](subtitle_encoding_and_archives_plan.md) and [docs/scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md) to note `TFM_ENABLE_UCHARDET` removal in favor of built-in zero-heap detection.

---

## 5. Verifiable Implementation Steps

1. **Audit existing `TestEncodingAndArchives.cpp` coverage:**
   - Check which codepage/confidence/fallback cases already exist.
   - *verify:* Gap list recorded before editing production code.
2. **Add characterization & `ZeroHeapGuard` tests:**
   - Lock current detection behavior for CP1253/1251/1256/1250/1252, ambiguous inputs, BOMs, and zero heap allocations.
   - *verify:* `TestScraperCore` passes before removal.
3. **Remove `uchardet` hook from source & CMake:**
   - Edit `SubtitleEncoding.cpp`, `libs/ScraperCore/CMakeLists.txt`, `cmake/Dependencies.cmake`, and `CMakeLists.txt`.
   - *verify:* `git grep -i uchardet libs/ cmake/ CMakeLists.txt` returns zero matches.
4. **Full regression & compliance gate:**
   - Rebuild `ScraperCore` and `TestScraperCore` (`RelWithDebInfo`, `/W4 /WX`).
   - Run `ctest --test-dir build-vcpkg -C RelWithDebInfo -R "Encoding|Subtitle|FuzzRegression" --output-on-failure`.
   - Run `python .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files libs/ScraperCore/SubtitleEncoding.cpp tests/ScraperCoreTests/TestEncodingAndArchives.cpp --strict`.
   - *verify:* Zero compiler warnings, zero IWYU violations, 100% test pass.
5. **Doc link verification:**
   - Run `python .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --files docs/dependency_vendoring_guide.md docs/uchardet_replacement_plan.md --strict`.
   - *verify:* `0` errors, `0` warnings.
