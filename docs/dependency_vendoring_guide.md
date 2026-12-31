# External vs. Built-In Dependency Guide

## 1. Purpose

Catalog every dependency used by `tinyFileManager` across [cmake/Dependencies.cmake](../cmake/Dependencies.cmake) and [vcpkg.json](../vcpkg.json), classifying which components are already built-in/vendored, which can realistically be vendored under `third_party/`, and which should remain external for security, licensing, or maintenance reasons.

---

## 2. Classification Overview

### ASCII Diagram

```text
+------------------------------------------------------------------------+
|                    tinyFileManager Dependency Tiers                    |
|                                                                        |
|  [Already Built-In / Vendored]                                         |
|    - sqlite3        (third_party/sqlite3/, public domain)              |
|    - lzmasdk (.7z)  (third_party/lzmasdk/, public domain)              |
|    - ZipInflate     (libs/ScraperCore/, RFC 1951 C++17)                |
|    - JsonLite       (libs/FileCore/, RFC 8259 C++17)                   |
|    - XmlLite        (libs/MediaCore/, bounded DOM C++17)               |
|    - SrtCodec       (libs/MediaCore/, pure C++17)                      |
|    - BuiltinMediaProbe (libs/MediaCore/, MP4/MKV C++17)                |
|    - WinHttpClient  (Windows OS winhttp.dll, zero libcurl on Win32)    |
|                                                                        |
|  [Practical to Vendor / Replace]                                       |
|    - stb_image.h    (single header -> third_party/stb/)                |
|    - uchardet       (optional; SubtitleEncoding already built-in)      |
|                                                                        |
|  [Possible With Caveats]                                               |
|    - UnRAR (.rar)   (non-OSI extraction-only license)                  |
|    - Dear ImGui     (already FetchContent; vendor only for offline)    |
|                                                                        |
|  [Keep External]                                                       |
|    - FFmpeg, GStreamer, whisper.cpp/ggml, Qt6, SDL2, OpenGL,           |
|      GoogleTest, libcurl + TLS on Linux                                |
+------------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    DEPS["Project Dependencies"] --> BUILTIN["Already Built-In / Vendored<br/>(sqlite3, lzmasdk, ZipInflate, JsonLite,<br/>XmlLite, SrtCodec, BuiltinMediaProbe, WinHTTP)"]
    DEPS --> EASY["Practical to Vendor<br/>(stb_image.h, optional uchardet)"]
    DEPS --> CAVEAT["Possible With Caveats<br/>(UnRAR license, Dear ImGui offline)"]
    DEPS --> EXT["Keep External<br/>(FFmpeg, GStreamer, whisper.cpp,<br/>Qt6, SDL2, OpenGL, GTest, libcurl/TLS)"]
```

---

## 3. Detailed Breakdown

### 3.1 Already Built-In / Vendored

| Component | Location | License | Notes |
| :--- | :--- | :--- | :--- |
| **`sqlite3`** | [third_party/sqlite3/](../third_party/sqlite3/) | Public Domain | Static amalgamation (`tfm_sqlite3`), FTS5 enabled, extensions disabled. |
| **`lzmasdk` (`.7z`)** | [third_party/lzmasdk/](../third_party/lzmasdk/) | Public Domain | 7-Zip `24.09` C decoder subset (`tfm_lzmasdk`), wrapped by `SevenZDecode`. Plan: [sevenz_builtin_decoder_plan.md](sevenz_builtin_decoder_plan.md). |
| **`ZipInflate` (`.zip`)** | [libs/ScraperCore/ZipInflate.h](../libs/ScraperCore/ZipInflate.h) | Internal | Bounded pure C++17 RFC 1951 DEFLATE decompressor. |
| **`JsonLite`** | [libs/FileCore/JsonLite.h](../libs/FileCore/JsonLite.h) | Internal | Bounded-depth pure C++17 RFC 8259 parser. |
| **`XmlLite`** | [libs/MediaCore/XmlLite.h](../libs/MediaCore/XmlLite.h) | Internal | Bounded-depth pure C++17 XML DOM parser with XXE/DTD rejection. |
| **`SrtCodec`** | [libs/MediaCore/SrtCodec.h](../libs/MediaCore/SrtCodec.h) | Internal | Zero-regex SubRip `.srt` parser/formatter. |
| **`BuiltinMediaProbe`** | [libs/MediaCore/BuiltinMediaProbe.h](../libs/MediaCore/BuiltinMediaProbe.h) | Internal | Pure C++17 MP4/MKV binary container header probe. |
| **`WinHttpClient`** | [libs/ScraperCore/WinHttpClient.h](../libs/ScraperCore/WinHttpClient.h) | OS Native | Uses Windows `winhttp.dll`; avoids `libcurl` on Windows when disabled. |

### 3.2 Practical to Vendor or Replace Internally

| Dependency | Current Source | Effort | Recommendation |
| :--- | :--- | :--- | :--- |
| **`stb_image.h`** | `stb` in `vcpkg.json` / `libstb-dev` on Ubuntu | **Very low** | Single Public Domain / MIT header used only by `apps/scraper-imgui/` (`TextureCache` live previews). Drop into `third_party/stb/` with `LICENSE.txt` and `VERSION.txt`, then remove `stb` from `vcpkg.json` and `libstb-dev` from [scripts/install_deps_ubuntu.sh](../scripts/install_deps_ubuntu.sh). Plan: [stb_image_vendoring_plan.md](stb_image_vendoring_plan.md). |
| **`uchardet`** | Optional (`TFM_HAS_UCHARDET`) | **Low** | Optional legacy charset detector. [SubtitleEncoding.h](../libs/ScraperCore/SubtitleEncoding.h) already implements pure C++17 detection (`detectEncodingSample`) covering the exact same 6 single-byte codepages (without CJK). Recommended: remove optional hook rather than vendor. Plan: [uchardet_replacement_plan.md](uchardet_replacement_plan.md). |

### 3.3 Possible, With Caveats

| Dependency | Current Source | Caveat |
| :--- | :--- | :--- |
| **`.rar` (`unrar` CLI)** | External via `extractWithExtTool()` | Official UnRAR C++ source permits extraction-only use, but its custom license is non-OSI (forbids creating RAR compressors; some Linux distros classify it as non-free). Writing a RAR4/RAR5 decoder from scratch carries high fuzz/CVE risk. Keep external unless you accept UnRAR's license. |
| **Dear ImGui** | `FetchContent` (`v1.91.8`) in [cmake/Dependencies.cmake](../cmake/Dependencies.cmake) | Already builds cleanly with zero system packages. Vendoring under `third_party/imgui/` only helps offline builds and reproducible source snapshots. |

### 3.4 Keep External (Not Worth Vendoring)

| Dependency | Reason to Keep External |
| :--- | :--- |
| **`FFmpeg` (`libav*`)** | Massive codec matrix, frequent security advisories, LGPL/GPL packaging concerns. |
| **`GStreamer` (`1.0` + plugins)** | Large plugin ecosystem with dynamic runtime dependencies and platform backends. |
| **`whisper.cpp` / `ggml`** | Heavy ML inference runtime with frequent SIMD/GPU backend updates (`FetchContent` fallback already exists). |
| **`Qt6`** | Full cross-platform GUI framework (Tier 2/3 only; Tier 1 Core has zero Qt). |
| **`SDL2` / `OpenGL`** | OS windowing, input, and graphics stack for optional `tfm-scraper-gui`. |
| **`GoogleTest`** | Test-only dependency with `FetchContent` fallback. |
| **`libcurl` + TLS (Linux)** | Cryptographic TLS and certificate validation must never be hand-rolled; `WinHttpClient` already covers Windows natively. |

---

## 4. Recommended Next Steps

1. **Completed:** Vendor `stb_image.h` under `third_party/stb/` (removes `stb` from [vcpkg.json](../vcpkg.json) and `libstb-dev` from [scripts/install_deps_ubuntu.sh](../scripts/install_deps_ubuntu.sh)).
2. **Optional preview downscaling:** Vendor `stb_image_resize2.h` under `third_party/stb/` to downscale large posters/fanart in `tfm-scraper-gui` (`TextureCache`). Plan: [stb_image_resize_plan.md](stb_image_resize_plan.md).
3. **Optional offline build hardening:** Vendor Dear ImGui under `third_party/imgui/` (matching the `third_party/lzmasdk/` pattern).
4. **Leave heavy/security-critical dependencies external:** Continue managing `FFmpeg`, `GStreamer`, `whisper.cpp`, `Qt6`, `SDL2`, and Linux `libcurl` via `vcpkg` / system packages.
