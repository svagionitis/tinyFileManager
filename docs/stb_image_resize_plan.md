# Poster & Fanart Preview Downscaling Plan (`stb_image_resize2.h`)

## 1. Goal & Scope

Add aspect-ratio-preserving preview downscaling to `tfm-scraper-gui` using the vendored single-header, dual-licensed (MIT / Public Domain) `stb_image_resize2.h` under `third_party/stb/`, reducing OpenGL VRAM usage and matching the downscaled preview behavior already implemented in `tfm-gui` ([ArtworkCache.cpp](../libs/FileManagerQt/ArtworkCache.cpp)).

- **In scope:**
  1. Vendor `stb_image_resize2.h` under [third_party/stb/](../third_party/stb/) (update `LICENSE.txt` and `VERSION.txt` with URL + SHA-256).
  2. Detect `stb_image_resize2.h` in [cmake/Dependencies.cmake](../cmake/Dependencies.cmake) and define `TFM_HAS_STB_IMAGE_RESIZE=1` in [apps/scraper-imgui/CMakeLists.txt](../apps/scraper-imgui/CMakeLists.txt).
  3. Add zero-heap, `noexcept` helper `fitPreviewBounds()` and `kMaxPreviewDim` (`512U`) to [apps/scraper-imgui/ThemeImagePolicy.h](../apps/scraper-imgui/ThemeImagePolicy.h) and `ThemeImagePolicy.cpp`.
  4. Downscale decoded RGBA images exceeding `kMaxPreviewDim` via `stbir_resize_uint8_srgb()` in [apps/scraper-imgui/main.cpp](../apps/scraper-imgui/main.cpp) prior to `TextureCache::uploadRgba()`.
  5. Add unit, boundary, aspect-ratio, and zero-heap tests in [tests/ScraperImGuiTests/](../tests/ScraperImGuiTests/).
- **Out of scope:**
  - Modifying downloaded artwork files written to disk by `ArtworkDownloader` (originals stay untouched).
  - Adding image resizing to Tier 1 Core libraries (`FileCore`, `MediaCore`, `ScraperCore`, `SyncCore`).
  - Changing `TextureCache` public API or `kMaxImageDim` (`4096U`) safety limit.

---

## 2. Architecture

### ASCII Diagram

```text
+-----------------------------------------------------------------------+
|              tfm-scraper-gui Artwork Preview Decode Path              |
|                                                                       |
|  rawBytes (<= 4 MiB, PNG/JPEG)                                        |
|        |                                                              |
|        v                                                              |
|  stbi_load_from_memory(..., &srcW, &srcH, &ch, 4)                     |
|        |                                                              |
|        v                                                              |
|  validateImagePayload(rawBytes, srcW, srcH)   (<= 4096x4096 safety)   |
|        |                                                              |
|        v                                                              |
|  fitPreviewBounds(srcW, srcH, kMaxPreviewDim=512, dstW, dstH)         |
|        |-- dstW == srcW && dstH == srcH --> upload original RGBA      |
|        |-- downscale needed             --> stbir_resize_uint8_srgb() |
|                                              -> upload dstW x dstH    |
|                                                 (<= 1 MiB VRAM)       |
|        |                                                              |
|        v                                                              |
|  TextureCache::uploadRgba(key, dstW, dstH, rgbaPtr, byteCount)        |
+-----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    RAW["rawBytes (<= 4 MiB PNG/JPEG)"] --> DEC["stbi_load_from_memory (RGBA)"]
    DEC --> VAL{"validateImagePayload<br/>(<= 4096 x 4096)"}
    VAL -->|Invalid| FAIL["Reject & free"]
    VAL -->|Valid| FIT["fitPreviewBounds(srcW, srcH, kMaxPreviewDim=512)"]
    FIT -->|"<= 512 x 512"| UP["TextureCache::uploadRgba"]
    FIT -->|"> 512 px"| RES["stbir_resize_uint8_srgb (RGBA sRGB)"]
    RES --> UP
```

---

## 3. Exact File Changes

### 3.1 `third_party/stb/`
- Add `third_party/stb/stb_image_resize2.h` (from `nothings/stb`).
- Update `third_party/stb/VERSION.txt` (record `stb_image_resize2.h` upstream URL, version/commit, and SHA-256).
- Update `third_party/stb/LICENSE.txt` to mention both `stb_image.h` and `stb_image_resize2.h` (same dual MIT / Public Domain license).

### 3.2 [cmake/Dependencies.cmake](../cmake/Dependencies.cmake)
Inside `if(TFM_HAS_STB_IMAGE)`:
```cmake
set(TFM_HAS_STB_IMAGE_RESIZE OFF)
if(EXISTS "${TFM_STB_IMAGE_INCLUDE_DIR}/stb_image_resize2.h")
    set(TFM_HAS_STB_IMAGE_RESIZE ON)
    message(STATUS "ScraperImGui: stb_image_resize2 downscaling enabled")
endif()
```

### 3.3 [apps/scraper-imgui/CMakeLists.txt](../apps/scraper-imgui/CMakeLists.txt)
Inside `if(TFM_HAS_STB_IMAGE)`:
```cmake
if(TFM_HAS_STB_IMAGE_RESIZE)
    target_compile_definitions(tfm-scraper-gui PRIVATE TFM_HAS_STB_IMAGE_RESIZE=1)
endif()
```
Also mirror this check for `TestScraperImGui` in [tests/ScraperImGuiTests/CMakeLists.txt](../tests/ScraperImGuiTests/CMakeLists.txt).

### 3.4 [apps/scraper-imgui/ThemeImagePolicy.h](../apps/scraper-imgui/ThemeImagePolicy.h) & `.cpp`
Add constant and zero-heap helper (keeps existing API intact):
```cpp
/// @brief Target maximum width or height for downscaled OpenGL preview textures.
inline constexpr std::uint32_t kMaxPreviewDim{512U};

/// @brief Compute aspect-preserving target bounds clamped to maxDim (zero-heap, noexcept).
/// @return True if input dimensions are valid (> 0 and <= kMaxImageDim); false otherwise.
[[nodiscard]] bool fitPreviewBounds(std::uint32_t srcWidth,
                                    std::uint32_t srcHeight,
                                    std::uint32_t maxDim,
                                    std::uint32_t& outWidth,
                                    std::uint32_t& outHeight) noexcept;
```
**Invariants:**
- If `srcWidth == 0`, `srcHeight == 0`, `maxDim == 0`, or either dimension `> kMaxImageDim`: sets outputs to `0` and returns `false`.
- If `srcWidth <= maxDim && srcHeight <= maxDim`: leaves dimensions unchanged (`outWidth = srcWidth`, `outHeight = srcHeight`).
- Otherwise scales using `double` arithmetic, rounds with `>= 0.5`, clamps each output axis to `[1U, maxDim]`, and preserves aspect ratio without integer overflow.

### 3.5 [apps/scraper-imgui/main.cpp](../apps/scraper-imgui/main.cpp)
1. Include and instantiate `STB_IMAGE_RESIZE_IMPLEMENTATION` under `#ifdef TFM_HAS_STB_IMAGE_RESIZE` right after `stb_image.h`.
2. Right after decoding & validating `px` (`srcW`, `srcH`), call `fitPreviewBounds(srcW, srcH, kMaxPreviewDim, dstW, dstH)`:
   - If `(dstW != srcW) || (dstH != srcH)`:
     - Allocate `std::vector<std::uint8_t> resized(static_cast<std::size_t>(dstW) * dstH * 4U);`.
     - Call `stbir_resize_uint8_srgb(px, static_cast<int>(srcW), static_cast<int>(srcH), 0, resized.data(), static_cast<int>(dstW), static_cast<int>(dstH), 0, STBIR_RGBA)`.
     - Pass `resized.data(), dstW, dstH, resized.size()` to `textureCache.uploadRgba(...)`.
   - Else pass original `px, srcW, srcH, ...` directly (zero extra copy for small images).

### 3.6 Memory Savings
| Original Image | Uploaded Size (Before) | Downscaled `512` Max (After) | VRAM Reduction |
| :--- | ---: | ---: | ---: |
| 2000 x 3000 poster | 22.9 MiB | 341 x 512 = 0.67 MiB | **97%** |
| 3840 x 2160 fanart | 31.6 MiB | 512 x 288 = 0.56 MiB | **98%** |
| 4096 x 4096 max | 64.0 MiB | 512 x 512 = 1.00 MiB | **98%** |

---

## 4. Verifiable Implementation Steps

1. **Vendor `stb_image_resize2.h`:**
   - Download pinned `stb_image_resize2.h` from `nothings/stb`, place in `third_party/stb/`, update `LICENSE.txt` and `VERSION.txt` with SHA-256.
   - *verify:* File exists and SHA-256 matches `VERSION.txt`.
2. **Wire CMake detection:**
   - Update `cmake/Dependencies.cmake`, `apps/scraper-imgui/CMakeLists.txt`, and `tests/ScraperImGuiTests/CMakeLists.txt`.
   - *verify:* Configure logs `ScraperImGui: stb_image_resize2 downscaling enabled`.
3. **Add `fitPreviewBounds()` to `ThemeImagePolicy.{h,cpp}`:**
   - Implement with explicit `static_cast` conversions, overflow safety, and zero heap allocations.
   - *verify:* `verify_iwyu_cstdint.py --strict` and `verify_type_conversions.py` pass with 0 violations.
4. **Integrate downscaling in `apps/scraper-imgui/main.cpp`:**
   - Guard cleanly with `#ifdef TFM_HAS_STB_IMAGE_RESIZE`.
   - *verify:* `tfm-scraper-gui.exe` builds cleanly (`RelWithDebInfo`, `/W4 /WX`, 0 warnings).
5. **Add edge-case unit tests:**
   - In `TestScraperImGui.cpp`: `fitPreviewBounds` matrix (zero dims, `> kMaxImageDim`, `== 512`, `== 513`, landscape `3840x2160`, portrait `2000x3000`, ultra-wide `4000x10` clamping minor axis to `1`, `ZeroHeapGuard`).
   - In `TestStbImage.cpp` (or `TestStbImageResize.cpp`): real `stbir_resize_uint8_srgb` downscale of synthetic `1024x512` RGBA buffer -> `512x256`, verifying pixel color fidelity and dimensions.
   - *verify:* `ctest --test-dir build-vcpkg -C RelWithDebInfo -R "ThemeImagePolicy|StbImage|ScraperUi|ScraperImGui" --output-on-failure` passes 100%.
6. **Doc link verification:**
   - Run `python .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --files docs/dependency_vendoring_guide.md docs/stb_image_resize_plan.md --strict`.
   - *verify:* `0` errors, `0` warnings.
