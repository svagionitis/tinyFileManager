# Built-in `.7z` Decoder Implementation Plan (Vendored LZMA SDK)

## 1. Goal & Scope

Replace the external `7z` CLI requirement for subtitle `.7z` extraction with an in-process, zero-external-dependency decoder backed by the public-domain **7-Zip LZMA SDK** C decoder (`third_party/lzmasdk/`), following the same vendoring pattern as [third_party/sqlite3/CMakeLists.txt](../third_party/sqlite3/CMakeLists.txt).

- **In scope:**
  - Read-only, in-memory `.7z` listing and safe entry extraction for subtitle archives (`LZMA`, `LZMA2`, `Copy`, `BCJ`/`BCJ2`/`Delta` optional filters).
  - Public-domain C sources vendored under `third_party/lzmasdk/` and compiled as static library `tfm_lzmasdk` with warnings suppressed (`/W0`, `-w`).
  - Thin, bounded C++17 wrapper `SevenZDecode.{h,cpp}` co-located in `libs/ScraperCore/`.
  - Additive integration into [SubtitleArchive.h](../libs/ScraperCore/SubtitleArchive.h) and [SubtitleDownloader.cpp](../libs/ScraperCore/SubtitleDownloader.cpp).
  - Unit, boundary, MC/DC, malformed-input, and fuzz-regression tests.
- **Out of scope:**
  - `.7z` compression / archive creation.
  - Password-protected / AES-256 encrypted `.7z` archives (rejected deterministically).
  - Built-in `.rar` decoding (retains external `extractWithExtTool` fallback).
  - Any wire-protocol or persisted schema change (`docs/protocols/` unchanged).

---

## 2. Architecture

### ASCII Diagram

```text
+-----------------------------------------------------------------------+
|                       ScraperCore Archive Flow                        |
|                                                                       |
|   SubtitleDownloader::extractSubtitlePayload(rawBytes, query, ...)    |
|         |                                                             |
|         +--> sniffArchiveKind(rawBytes)                               |
|                |-- PlainText --> validate 0 NULs -> outText           |
|                |-- Zip       --> extractBestZipSub()  (ZipInflate)    |
|                |-- SevenZ    --> extractBest7zSub()   (SevenZDecode)  |
|                |                   |                                  |
|                |                   v                                  |
|                |          [tfm_lzmasdk STATIC, /W0 / -w]              |
|                |          Public-domain LZMA SDK C decoder            |
|                |          (bounded ISzAlloc + mem ILookInStream)      |
|                |-- Rar       --> false (caller may use                |
|                                  extractWithExtTool("unrar" / "7z"))  |
+-----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    IN["rawBytes (std::string_view, <= 16 MiB)"] --> SNIFF["sniffArchiveKind(rawBytes)"]
    SNIFF -->|PlainText| PLAIN["Check no NUL bytes -> outText"]
    SNIFF -->|Zip| ZIP["extractBestZipSub() via ZipInflate"]
    SNIFF -->|SevenZ| SZ["extractBest7zSub() via SevenZDecode"]
    SNIFF -->|Rar| RAR["Return false (external extractWithExtTool)"]

    subgraph Core["libs/ScraperCore (Tier 1, Zero Qt)"]
        SZ --> LIST["list7zEntries() (<= 256 safe entries)"]
        LIST --> RANK["selectBestEntry(entries, query)"]
        RANK --> EXT["extract7zEntry() (<= 4 MiB hard cap, 0 NULs)"]
    end

    subgraph Vendor["third_party/lzmasdk (Public Domain C)"]
        SDK["tfm_lzmasdk static lib (7zArcIn, 7zDec, LzmaDec, Lzma2Dec, 7zCrc)"]
    end

    LIST --> SDK
    EXT --> SDK
```

---

## 3. Vendored LZMA SDK Subset (`third_party/lzmasdk/`)

Pin a single tagged **LZMA SDK** release (e.g., `24.09` or latest stable from `https://www.7-zip.org/sdk.html`) and record exact version, download URL, and SHA-256 in `third_party/lzmasdk/VERSION.txt`.

Minimal C decoder file list (zero OS/stdio/Qt dependencies):

| File | Purpose |
| :--- | :--- |
| `7z.h`, `7zTypes.h`, `Compiler.h`, `Precomp.h` | Core types and public `.7z` archive structures |
| `7zAlloc.h`, `7zAlloc.c` | Reference allocators (optional; wrapper supplies bounded `ISzAlloc`) |
| `7zArcIn.c` | `.7z` signature/header/folder/file-table parser (`SzArEx_Open`) |
| `7zBuf.h`, `7zBuf.c` | Simple buffer helpers used by `7zArcIn.c` |
| `7zCrc.h`, `7zCrc.c`, `7zCrcOpt.c` | CRC-32 validation for headers and solid blocks |
| `7zDec.c` | Solid folder decoder dispatching Copy, LZMA, LZMA2, BCJ, Delta |
| `Bcj2.h`, `Bcj2.c`, `Bra.h`, `Bra.c`, `Bra86.c`, `Delta.h`, `Delta.c` | Executable/delta filters (if referenced by `7zDec.c`) |
| `CpuArch.h`, `CpuArch.c` | Endianness and CPU feature macros |
| `LzmaDec.h`, `LzmaDec.c` | LZMA1 range decoder |
| `Lzma2Dec.h`, `Lzma2Dec.c` | LZMA2 chunked decoder |
| `CMakeLists.txt` | Defines static target `tfm_lzmasdk` and `TFM_HAS_LZMASDK` |
| `LICENSE.txt` | Public-domain notice copied verbatim from the SDK |
| `VERSION.txt` | SDK version, source URL, and archive SHA-256 |

Optional follow-up: exclude `7zFile.c` and `7zStream.c` filesystem helpers (all input comes from an in-memory `std::string_view` wrapped in a custom `ILookInStream`).

### CMake Target (`third_party/lzmasdk/CMakeLists.txt`)

- Define `add_library(tfm_lzmasdk STATIC ...)` with `POSITION_INDEPENDENT_CODE ON`.
- Expose headers via `target_include_directories(tfm_lzmasdk SYSTEM PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")`.
- Suppress third-party compiler warnings strictly on `tfm_lzmasdk` (`/W0` on MSVC, `-w` on GCC/Clang).
- Compile with `Z7_DISABLE_AES` / omit AES files if unused so encrypted archives are never decrypted and binary size stays minimal.
- Set `TFM_HAS_LZMASDK TRUE PARENT_SCOPE` when all required sources exist; otherwise emit a status message and set `TFM_HAS_LZMASDK FALSE PARENT_SCOPE` (graceful fallback, matching [third_party/sqlite3/CMakeLists.txt](../third_party/sqlite3/CMakeLists.txt)).
- Add `add_subdirectory(third_party/lzmasdk)` in [cmake/Dependencies.cmake](../cmake/Dependencies.cmake) right after `third_party/sqlite3`.
- Link `tfm_lzmasdk` as `PRIVATE` in [libs/ScraperCore/CMakeLists.txt](../libs/ScraperCore/CMakeLists.txt) and define `TFM_HAS_LZMASDK=1` when `TFM_HAS_LZMASDK` is true.

---

## 4. C++17 Wrapper Design (`libs/ScraperCore/SevenZDecode.{h,cpp}`)

Mirror the conventions of [ZipInflate.h](../libs/ScraperCore/ZipInflate.h) and [SubtitleArchive.h](../libs/ScraperCore/SubtitleArchive.h):

- `#pragma once`, co-located `.h`/`.cpp` in `libs/ScraperCore/`, zero Qt, strict IWYU (`<cstddef>`, `<cstdint>`, `std::` prefixed types), `[[nodiscard]]`, function names `< 30` chars, `{}` on all `if` blocks.
- When `TFM_HAS_LZMASDK` is not defined, compile stub implementations returning `SevenZError::Unavailable` / `false` so callers never need `#ifdef` branches.

### Proposed Types & API

```cpp
enum class SevenZError : std::uint8_t {
    Ok = 0U,          ///< Archive parsed or entry extracted within bounds.
    Unavailable,      ///< Built without TFM_HAS_LZMASDK.
    InvalidArchive,   ///< Bad magic, corrupt header, or CRC mismatch.
    Encrypted,        ///< Archive uses encryption (unsupported).
    InputTooLarge,    ///< rawBytes exceeds kMaxArchiveBytes (16 MiB).
    OutputTooLarge,   ///< Entry or solid block exceeds hard cap (bomb guard).
    AllocLimit,       ///< Total heap allocation exceeded budget.
    EntryNotFound,    ///< Entry index out of bounds or unsafe/directory.
    UnsupportedCodec  ///< Unsupported compression method/filter.
};

[[nodiscard]] SevenZError list7zEntries(std::string_view rawBytes,
                                        std::vector<ArchiveEntry>& outEntries);

[[nodiscard]] SevenZError extract7zEntry(std::string_view rawBytes,
                                         std::size_t entryIndex,
                                         std::size_t maxOutBytes,
                                         std::vector<std::uint8_t>& outBytes);

[[nodiscard]] bool extractBest7zSub(std::string_view rawBytes,
                                    const ArchiveSelectQuery& query,
                                    std::size_t maxOutBytes,
                                    std::string& outText,
                                    std::string* outEntryName = nullptr);
```

### In-Memory Stream & Bounded Allocator Invariants

1. **In-memory `ILookInStream`:**
   - Wraps `{const std::uint8_t* data; std::size_t size; std::size_t pos;}`.
   - Uses explicit range checks (no `pos + len` integer overflow: check `len <= size - pos`).
   - Rejects negative seeks or seeks past `size`.
   - Zero heap allocations inside stream callbacks (`Look`, `Skip`, `Read`, `Seek`).
2. **Bounded `ISzAlloc` (zip-bomb / DoS guard):**
   - Tracks `usedBytes` and rejects any single allocation or cumulative total exceeding `kMaxSdkAllocBytes` (e.g., `32U * 1024U * 1024U`).
   - Uses a small header storing allocated size so `Free` decrements `usedBytes` accurately with explicit `static_cast` conversions (no implicit signed/unsigned mismatch).
   - Ensures `SzArEx_Open` and `SzArEx_Extract` fail cleanly with `SevenZError::AllocLimit` on crafted dictionary sizes (e.g., 1 GiB LZMA dict header).
3. **RAII Cleanup:**
   - Wrap `CSzArEx` initialization/free in a stack guard calling `SzArEx_Free(&db, &allocImp)` on every exit path.
   - Wrap temporary decode buffers (`Byte* outBuf`) in a guard calling `ISzAlloc_Free`.
4. **Hard Limits (aligned with [SubtitleArchive.cpp](../libs/ScraperCore/SubtitleArchive.cpp)):**
   - `kMaxArchiveBytes = 16U * 1024U * 1024U` (16 MiB input cap).
   - `kMaxEntries = 256U` (directory entries skipped; cap collected entries).
   - `kMaxHardOutBytes = 4U * 1024U * 1024U` (4 MiB per-entry cap, further bounded by caller's `maxOutBytes`).
   - `kMaxFolderBytes = 16U * 1024U * 1024U` (solid-block decompression cap before slicing requested entry).
   - Enforce `isSafeArchiveEntry(name)` (reject `..`, leading `/` or `\`, drive letters, NUL bytes) and reject UTF-16 names containing embedded NULs or lone surrogates.
   - Enforce zero NUL bytes in final `outText` for subtitle extraction.
5. **UTF-16LE to UTF-8 Filename Conversion:**
   - `SzArEx_GetFileNameUtf16()` returns UTF-16 code units; convert with a small, bounded, hand-written helper (no `<codecvt>`, no `std::regex`, no locale-dependent `<cctype>`).

---

## 5. Integration Changes

1. [libs/ScraperCore/SubtitleArchive.h](../libs/ScraperCore/SubtitleArchive.h):
   - Update `ArchiveKind::SevenZ` doc comment to note built-in decoder via `SevenZDecode` (external `7z` remains available via `extractWithExtTool`).
   - Keep `buildExtExtractArgv()` and `extractWithExtTool()` intact (strictly additive, zero breaking change).
2. [libs/ScraperCore/SubtitleDownloader.cpp](../libs/ScraperCore/SubtitleDownloader.cpp):
   - In `extractSubtitlePayload(rawBytes, query, outText, outEntryName)`, handle `ArchiveKind::SevenZ`:
     ```cpp
     if (kind == ArchiveKind::SevenZ) {
         return extractBest7zSub(rawBytes, query, kMaxPayloadBytes, outText, outEntryName);
     }
     ```
   - `ArchiveKind::Rar` remains unchanged (returns `false`, allowing callers to fall back to `extractWithExtTool`).

---

## 6. Verifiable Implementation Steps

1. **Vendor LZMA SDK subset:**
   - Copy pinned public-domain C files, `LICENSE.txt`, and `VERSION.txt` into `third_party/lzmasdk/`.
   - Add `third_party/lzmasdk/CMakeLists.txt` defining `tfm_lzmasdk`.
   - *verify:* Configure & build `tfm_lzmasdk` alone on MSVC (`/W4 /WX`) and GCC/Clang (`-Wall -Wextra -pedantic -Werror`) with zero warnings.
2. **Wire CMake dependency:**
   - Add `add_subdirectory(third_party/lzmasdk)` in [cmake/Dependencies.cmake](../cmake/Dependencies.cmake).
   - Link `tfm_lzmasdk` and define `TFM_HAS_LZMASDK=1` in [libs/ScraperCore/CMakeLists.txt](../libs/ScraperCore/CMakeLists.txt).
   - *verify:* Confirm `TFM_HAS_LZMASDK` status message and clean `ScraperCore` rebuild.
3. **Add `SevenZDecode.{h,cpp}`:**
   - Implement in-memory `ILookInStream`, bounded `ISzAlloc`, RAII guards, UTF-16LE -> UTF-8 converter, `list7zEntries`, `extract7zEntry`, and `extractBest7zSub`.
   - *verify:* `ScraperCore` builds cleanly with zero warnings (including MSVC `C4365` and strict IWYU check).
4. **Integrate into `SubtitleDownloader`:**
   - Route `ArchiveKind::SevenZ` to `extractBest7zSub()` in [SubtitleDownloader.cpp](../libs/ScraperCore/SubtitleDownloader.cpp).
   - Keep `extractWithExtTool()` and `ArchiveKind::Rar` behavior untouched.
   - *verify:* Characterization tests confirm plain text, `.zip`, and `.rar` behavior is unchanged.
5. **Add comprehensive tests & fuzz coverage:**
   - Create `tests/ScraperCoreTests/TestSevenZDecode.cpp` and register it in `tests/ScraperCoreTests/CMakeLists.txt`.
   - Add a `.7z` corpus seed / regression case to `tests/fuzzing/`.
   - *verify:* Run full CTest suite (`ctest --output-on-failure`) — 100% pass.
6. **Compliance & sanitizer gate:**
   - Run `python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files libs/ScraperCore/SevenZDecode.h libs/ScraperCore/SevenZDecode.cpp tests/ScraperCoreTests/TestSevenZDecode.cpp --strict`.
   - Run `python3 scripts/verify_function_lengths.py libs tests` and `python3 scripts/verify_type_conversions.py libs tests`.
   - Run `./scripts/ci_sanitize_runner.sh asan` and `ubsan` on Linux.
   - *verify:* Zero violations, zero ASan/UBSan findings.

---

## 7. Test & Verification Matrix

| Test Category | Cases |
| :--- | :--- |
| **Valid single-entry `.7z`** | `Copy` (stored), `LZMA`, and `LZMA2` encoded `.srt` fixtures extracted byte-exact. |
| **Multi-entry / solid block** | Season-pack `.7z` with 3+ episodes picks the best match via `selectBestEntry()` using `season`/`episode`/`language`/`videoName`. |
| **UTF-16 filenames** | Non-ASCII subtitle filename (e.g., Greek/accented characters) decodes to valid UTF-8. |
| **Security & traversal** | Entries with `../escape.srt`, `/etc/passwd`, `C:\evil.srt`, or embedded NUL bytes are skipped/rejected. |
| **Bomb / DoS guards** | Oversized input (`> 16 MiB`), oversized declared output (`> maxOutBytes`), oversized LZMA dict triggering `AllocLimit`, entry count `> 256` capped cleanly. |
| **Corrupt / truncated input** | Truncated header, flipped CRC byte, bad magic, empty buffer return deterministic `SevenZError::InvalidArchive` without crash or leak. |
| **Unsupported features** | Encrypted header `.7z` returns `Encrypted`; `TFM_HAS_LZMASDK=0` stub returns `Unavailable`. |
| **MC/DC branch coverage** | Independent condition flips for input-size guard, `isSafeArchiveEntry`, `isSubtitleFileName`, NUL check, and `maxOutBytes` boundary (`== maxOutBytes` passes, `== maxOutBytes + 1` fails). |
| **Integration** | `SubtitleDownloader::extractSubtitlePayload()` extracts `.7z` seamlessly while preserving plain text, `.zip`, and `.rar` (`false`) paths. |

---

## 8. Maintenance & Risk Notes

- **Security updates:** Track upstream LZMA SDK releases in `third_party/lzmasdk/VERSION.txt` and re-run `TestFuzzRegression` + ASan/UBSan whenever updating the vendored files.
- **Solid-block RAM bound:** Because `.7z` solid archives decompress the entire folder containing a requested file, `kMaxFolderBytes` (16 MiB) and `kMaxSdkAllocBytes` (32 MiB) prevent runaway memory on hostile archives; if a legitimate season-pack subtitle folder ever exceeds 16 MiB uncompressed, return `OutputTooLarge` deterministically rather than relaxing global caps.
- **Licensing:** LZMA SDK is Public Domain; retaining `third_party/lzmasdk/LICENSE.txt` documents provenance clearly for downstream packagers.
