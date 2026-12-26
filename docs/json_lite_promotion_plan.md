# Implementation Plan: Promote `JsonLite` to `FileCore` & Retire `ConfigJsonReader`

> Related docs: [codebase_architecture_review.md](codebase_architecture_review.md)

## 1. Problem Statement

The repository currently maintains two independent, hand-written RFC 8259 JSON parsers:

- **`tfm::file::JsonLite`** (moved from `libs/ScraperCore/JsonLite.{h,cpp}` to [JsonLite.h](../libs/FileCore/JsonLite.h), `JsonLite.cpp`) — zero-dependency, bounded-depth (`kMaxDepth = 32U`, `kMaxPayloadBytes = 16 MiB`) DOM parser used by 29 files in `ScraperCore` plus fuzz/regression tests.
- **`tfm::media::ConfigJsonReader`** ([ConfigJson.h](../libs/MediaCore/ConfigJson.h), `ConfigJson.cpp`) — bounded pull parser (`kMaxJsonDepth = 16U`, `kMaxArrayItems = 4096U`) used exclusively by 5 files in `MediaCore`:
  - `libs/MediaCore/AppConfig.cpp`
  - `libs/MediaCore/ExternalFfmpegProbe.cpp`
  - `libs/MediaCore/ModuleConfigs.cpp`
  - `libs/MediaCore/PostProcessRunner.cpp`
  - `libs/MediaCore/UiViewPrefs.cpp`

Because `JsonLite` lives in `ScraperCore` (Tier 1 top), `MediaCore` and `FileCore` cannot reuse it, forcing `MediaCore` to duplicate JSON lexing, escape decoding, and nesting-depth bounds.

---

## 2. Target Architecture

### ASCII Diagram: Single Shared JSON Parser in `FileCore`

```
+-------------------------------------------------------------------------------+
|  libs/FileCore/  (lowest Tier 1 layer — zero internal deps)                   |
|    JsonLite.{h,cpp}  ->  namespace tfm::file                                  |
|      • JsonError, JsonKind, JsonValue, JsonLite::parse()                      |
|      • Added helpers: getBool(), getUint64(), getUint32(), getStringArray()   |
|      • Strict bounds: kMaxPayloadBytes = 16 MiB, kMaxDepth = 32U, 0 std::regex|
+-------------------------------------------------------------------------------+
           ▲                                           ▲
           │                                           │
+-------------------------------+       +---------------------------------------+
|  libs/MediaCore/              |       |  libs/ScraperCore/                    |
|    ConfigJson.{h,cpp}         |       |    JsonLite.h deleted (or no alias;   |
|      • ConfigJsonReader       |       |      update 29 call sites to          |
|        RETIRED                |       |      tfm::file::JsonLite directly)    |
|      • ConfigJsonWriter KEPT  |       +---------------------------------------+
|      • 5 call sites migrate   |
|        to tfm::file::JsonLite |
+-------------------------------+
```

### Mermaid Diagram: Dependency Direction

```mermaid
flowchart TD
    FC["libs/FileCore/JsonLite.{h,cpp}<br/>(tfm::file::JsonLite)"]
    MC["libs/MediaCore/<br/>AppConfig, ModuleConfigs, UiViewPrefs,<br/>PostProcessRunner, ExternalFfmpegProbe"]
    SC["libs/ScraperCore/<br/>29 scrapers &amp; clients"]
    CW["libs/MediaCore/ConfigJson.{h,cpp}<br/>(ConfigJsonWriter only)"]

    MC --> FC
    SC --> FC
    MC --> CW
```

---

## 3. Detailed Component Design

### 3.1 Move `JsonLite.{h,cpp}` to `libs/FileCore/`

- Relocate `libs/ScraperCore/JsonLite.{h,cpp}` -> `libs/FileCore/JsonLite.{h,cpp}` in namespace **`tfm::file`**.
- Update `libs/FileCore/CMakeLists.txt` (add `JsonLite.h`, `JsonLite.cpp`) and remove them from `libs/ScraperCore/CMakeLists.txt`.
- Add concise, range-checked `JsonValue` accessor helpers needed by `MediaCore` config callers (eliminating manual casts/checks at call sites):
  - `[[nodiscard]] bool getBool(std::string_view key, bool fallback = false) const noexcept;`
  - `[[nodiscard]] bool readUint64(std::uint64_t& out) const noexcept;`
  - `[[nodiscard]] bool readInt64(std::int64_t& out) const noexcept;`
  - `[[nodiscard]] bool readUint32(std::uint32_t& out) const noexcept;`
- **Note on strict parity:** Preserve `JsonLite::kMaxPayloadBytes`, `JsonLite::kMaxDepth`, escape handling, surrogate pairs, and every existing `JsonError` code unchanged so fuzz regression tests remain 100% deterministic.

### 3.2 Update `ScraperCore` & Fuzz Test Call Sites (Direct Migration)

- Update the 29 `libs/ScraperCore/*.cpp` files from `tfm::scraper::{JsonLite,JsonValue,JsonError,JsonKind}` to `tfm::file::*` directly (no shim header or forwarding alias, matching the `AsciiUtils::toLowerAsciiCopy()` convention).
- Update `tests/fuzzing/fuzz_scraper_json.cpp` and `tests/fuzzing/TestFuzzRegression.cpp` to use `tfm::file::JsonLite`.
- Move `tests/ScraperCoreTests/TestJsonLite.cpp` -> `tests/FileCoreTests/TestJsonLite.cpp` (and register in `tests/FileCoreTests/CMakeLists.txt`, removing from `tests/ScraperCoreTests/CMakeLists.txt`).

### 3.3 Migrate 5 `MediaCore` Call Sites & Retire `ConfigJsonReader`

Migrate each caller from sequential pull-parsing to `tfm::file::JsonLite::parse(text, root)`:

1. `libs/MediaCore/AppConfig.cpp`
2. `libs/MediaCore/ModuleConfigs.cpp`
3. `libs/MediaCore/UiViewPrefs.cpp`
4. `libs/MediaCore/PostProcessRunner.cpp`
5. `libs/MediaCore/ExternalFfmpegProbe.cpp`

- For `parseSources()` / `parseUintMap()` / `parseStringArray()` logic, replace pull-parser loops with direct iteration over `arr.arrayVal` / `obj.objectVal` (enforcing `kMaxArrayItems = 4096U` where bounded).
- Delete `ConfigJsonReader` from `libs/MediaCore/ConfigJson.h` and `libs/MediaCore/ConfigJson.cpp`.
- Keep `ConfigJsonWriter` intact (atomic JSON persistence and `DataSourceKind` slug mapping).

---

## 4. Safety & Compliance Invariants

- **Zero Qt in `FileCore`, `MediaCore`, `ScraperCore`.**
- **Untrusted input safety:** `JsonLite::parse()` enforces internal `kMaxDepth = 32U` and `kMaxPayloadBytes = 16 MiB` with zero `std::regex`.
- **MISRA / CERT:** Explicit `static_cast` and range checks in `readUint64()`/`readInt64()`/`readUint32()` (reject negative, non-finite, fractional, and out-of-range numbers).
- **Strict `<cstdint>`/`<cstddef>` IWYU** and function names `< 30` chars.
- **No test erosion:** Every existing config, scraper, and fuzz regression test must stay intact and green.

---

## 5. Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Move `JsonLite.{h,cpp}` to `libs/FileCore/` (`tfm::file`) + add numeric/bool helpers | `FileCore` builds with `0` warnings |
| **2** | Update 29 `ScraperCore` files, fuzz tests, and move `TestJsonLite.cpp` to `FileCoreTests` | `TestFileCore`, `TestScraperCore`, and fuzz regressions pass `100%` |
| **3** | Migrate 5 `MediaCore` callers to `tfm::file::JsonLite` and remove `ConfigJsonReader` | `TestMediaCore` passes `100%` with zero references to `ConfigJsonReader` |
| **4** | Run static checks (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_relative_paths.py --strict`) | `0` errors, `0` warnings |
| **5** | Mark item done in [codebase_architecture_review.md](codebase_architecture_review.md) | `verify_relative_paths.py --strict` passes |
