# Implementation Plan: `tfm-scraper-gui` Theme, DPI Scaling & Optional Image Previews (*Implemented*)

> Parent plan: [imgui_scraper_features_plan.md](imgui_scraper_features_plan.md) (Section 3.5) | Related: [imgui_scraper_app_plan.md](imgui_scraper_app_plan.md) | [imgui_capability_tabs_plan.md](imgui_capability_tabs_plan.md)

Focused implementation plan for Section 3.5 of [imgui_scraper_features_plan.md](imgui_scraper_features_plan.md):

1. Add `ImGuiTheme.{h,cpp}` for Dark/Light palette toggling, `SDL_GetDisplayDPI()` scaling, and cross-platform Unicode TTF font loading (Latin, Greek, Cyrillic) with safe fallback.
2. Add headless, zero-heap image/DPI policy helpers (`ThemeImagePolicy.{h,cpp}` in `ScraperUiCore`) for deterministic unit testing.
3. Add optional, security-hardened `TextureCache.{h,cpp}` behind the existing `TFM_IMGUI_ENABLE_IMAGES` CMake option ([CMakeLists.txt](../CMakeLists.txt#L27), default `AUTO`: enabled automatically when `TFM_HAS_IMGUI=ON`, supports `AUTO`/`ON`/`OFF`).

---

## 1. Current State

- [main.cpp](../apps/scraper-imgui/main.cpp) hard-codes `ImGui::StyleColorsDark()`, uses the default 13px ASCII bitmap font, and does not query `SDL_GetDisplayDPI()`.
- `TFM_IMGUI_ENABLE_IMAGES` is declared as `AUTO` in [CMakeLists.txt](../CMakeLists.txt#L27) and resolves `TFM_HAS_IMGUI_IMAGES` in [cmake/Dependencies.cmake](../cmake/Dependencies.cmake).
- **Artwork** tab shows URLs and dimensions only (`Copy URL`).

---

## 2. Target Architecture

### ASCII Diagram: Theme, DPI & Optional Texture Flow

```
+-------------------------------------------------------------------------------+
|  [ScraperUiCore (Headless, Zero Qt / Zero ImGui / Zero GL)]                   |
|    ThemeImagePolicy.{h,cpp}:                                                  |
|      • computeDpiScale(ddpi)      -> clamped [1.0F, 3.0F], NaN-safe           |
|      • sniffImageMagic(bytes)     -> Unknown | Png | Jpeg | WebP (0-heap)     |
|      • validateImagePayload(...)  -> <= 4 MiB, known magic, 1..4096 x 1..4096 |
|                                                                               |
|  [tfm-scraper-gui (ImGui 1.86 + SDL2 + OpenGL3)]                              |
|    ImGuiTheme.{h,cpp}:                                                        |
|      • applyTheme(UiTheme::Dark | Light, dpiScale)                            |
|      • loadUnicodeFont(io, pixelSize)  (Latin + Greek + Cyrillic + fallback)  |
|    TextureCache.{h,cpp}  (#ifdef TFM_IMGUI_ENABLE_IMAGES, AUTO -> ON):        |
|      • Bounded LRU (<= 32 GL textures)                                        |
|      • Magic-byte & dimension check BEFORE glTexImage2D()                     |
|      • RAII glDeleteTextures() before SDL_GL_DeleteContext()                  |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Image Safety Gate

```mermaid
flowchart TD
    BYTES["Raw Image Bytes"] --> SIZE{"0 < size <= 4 MiB?"}
    SIZE -->|No| REJ["Reject cleanly"]
    SIZE -->|Yes| MAG["sniffImageMagic() (0-heap)"]
    MAG -->|Unknown| REJ
    MAG -->|PNG / JPEG / WebP| DIM{"1 <= W, H <= 4096?"}
    DIM -->|No| REJ
    DIM -->|Yes| LRU["Evict LRU if count == 32"]
    LRU --> GL["glGenTextures + glTexImage2D"]
```

---

## 3. File Layout & API Changes

```
apps/scraper-imgui/
├── ThemeImagePolicy.h/.cpp  # NEW (ScraperUiCore): computeDpiScale, sniffImageMagic,
│                            #   validateImagePayload, kMaxImageBytes, kMaxImageDim
├── ImGuiTheme.h/.cpp        # NEW (tfm-scraper-gui): UiTheme, applyTheme, loadUnicodeFont
├── TextureCache.h/.cpp      # NEW (tfm-scraper-gui, TFM_IMGUI_ENABLE_IMAGES=ON only):
│                            #   bounded LRU OpenGL texture cache with RAII cleanup
├── CMakeLists.txt           # + ThemeImagePolicy in ScraperUiCore; ImGuiTheme in tfm-scraper-gui;
│                            #   conditional TextureCache + TFM_IMGUI_ENABLE_IMAGES=1
└── main.cpp                 # Query SDL_GetDisplayDPI, load Unicode font, Dark/Light toggle
tests/ScraperImGuiTests/
└── TestScraperImGui.cpp     # Unit & fault-injection tests for ThemeImagePolicy
```

### 3.1 `ThemeImagePolicy.{h,cpp}` (`ScraperUiCore`, Zero Qt/ImGui/GL)
- `inline constexpr std::size_t kMaxPreviewTextures{32U};`
- `inline constexpr std::size_t kMaxImageBytes{4U * 1024U * 1024U};`
- `inline constexpr std::uint32_t kMaxImageDim{4096U};`
- `enum class ImageMagic : std::uint8_t { Unknown = 0U, Png, Jpeg, WebP };`
- `[[nodiscard]] float computeDpiScale(float ddpi) noexcept;`
  - Returns `1.0F` if `!std::isfinite(ddpi) || ddpi <= 0.0F`; otherwise computes `ddpi / 96.0F` clamped to `[1.0F, 3.0F]`.
- `[[nodiscard]] ImageMagic sniffImageMagic(std::string_view bytes) noexcept;` (zero-heap)
  - PNG: `\x89PNG\r\n\x1a\n` (8 bytes).
  - JPEG: `\xFF\xD8\xFF` (3 bytes).
  - WebP: `RIFF` + 4 bytes + `WEBP` (12 bytes).
- `[[nodiscard]] bool validateImagePayload(std::string_view bytes, std::uint32_t width, std::uint32_t height) noexcept;` (zero-heap)
  - Rejects empty, `> kMaxImageBytes`, `ImageMagic::Unknown`, `width == 0`, `height == 0`, `width > kMaxImageDim`, `height > kMaxImageDim`.

### 3.2 `ImGuiTheme.{h,cpp}` (`tfm-scraper-gui`)
- `enum class UiTheme : std::uint8_t { Dark = 0U, Light };`
- `void applyTheme(UiTheme theme, float dpiScale);`
  - Resets `ImGui::GetStyle()` to default, calls `StyleColorsDark()` or `StyleColorsLight()`, applies subtle rounding (`FrameRounding = 4.0F`, `WindowRounding = 0.0F`, `ChildRounding = 3.0F`), and calls `style.ScaleAllSizes(dpiScale)`.
- `[[nodiscard]] bool loadUnicodeFont(ImGuiIO& io, float dpiScale);`
  - Probes existing system TTF paths (Linux: `DejaVuSans.ttf`, `LiberationSans-Regular.ttf`, `NotoSans-Regular.ttf`; Windows: `segoeui.ttf`, `arial.ttf`).
  - Loads merged Latin + Greek + Cyrillic glyph ranges (`15.0F * dpiScale`).
  - Falls back safely to `io.Fonts->AddFontDefault()` and returns `false` if no TTF is found.

### 3.3 `TextureCache.{h,cpp}` (`tfm-scraper-gui`, `#ifdef TFM_IMGUI_ENABLE_IMAGES`)
- Compiled when `TFM_HAS_IMGUI_IMAGES=ON` (`TFM_IMGUI_ENABLE_IMAGES=AUTO` enables it automatically whenever `TFM_HAS_IMGUI=ON`; pass `-DTFM_IMGUI_ENABLE_IMAGES=OFF` to disable).
- `bool uploadRgba(const std::string& key, std::uint32_t width, std::uint32_t height, const std::uint8_t* rgba, std::size_t byteCount);`
  - Enforces `1 <= width, height <= kMaxImageDim` and `byteCount == static_cast<std::size_t>(width) * height * 4U` (checked without overflow).
  - Evicts LRU entry (`glDeleteTextures`) when `entries_.size() >= kMaxPreviewTextures`.
- `[[nodiscard]] TextureEntry find(std::string_view key);` (touches LRU order).
- `void clear() noexcept;` (called in destructor and explicitly before `SDL_GL_DeleteContext()`).

### 3.4 `apps/scraper-imgui/main.cpp`
- After `SDL_CreateWindow()`: query `::SDL_GetDisplayDPI(::SDL_GetWindowDisplayIndex(window), &ddpi, nullptr, nullptr)` and compute `dpiScale = computeDpiScale(ddpi)`.
- Call `loadUnicodeFont(ImGui::GetIO(), dpiScale)` and `applyTheme(activeTheme, dpiScale)` after `ImGui::CreateContext()`.
- Add a **Dark / Light** toggle button in the top header bar.
- Guard optional `TextureCache` instance with `#ifdef TFM_IMGUI_ENABLE_IMAGES`, calling `clear()` before `::SDL_GL_DeleteContext(glCtx)`.

---

## 4. Safety & Compliance Invariants

- **Zero-heap fast paths (CERT ERR55-CPP):** `computeDpiScale()`, `sniffImageMagic()`, and `validateImagePayload()` are `noexcept` with zero dynamic allocations.
- **Image decompression & upload safety:** Rejects unknown magic bytes, `> 4 MiB` payloads, zero dimensions, and `> 4096 x 4096` textures before any GL allocation.
- **Overflow safety:** Byte-count check divides `max / width` before multiplying.
- **Shutdown safety:** `TextureCache::clear()` executes while the OpenGL context is still current.
- **Default `AUTO` mode:** `TFM_IMGUI_ENABLE_IMAGES=AUTO` enables `TextureCache` when `TFM_HAS_IMGUI=ON` and gracefully stays `OFF` for headless `ScraperUiCore`-only builds; `-DTFM_IMGUI_ENABLE_IMAGES=OFF` disables it explicitly.
- **Zero Qt / IWYU / `-Werror` / ImGui 1.86:** Strict `<cmath>`, `<cstddef>`, `<cstdint>`, `<list>`, `<map>`, `<string>`, `<string_view>`.

---

## 5. Verifiable Implementation Steps

Each step follows `Step -> verify: [check]`:

1. **Add `ThemeImagePolicy.{h,cpp}` to `ScraperUiCore`:**
   - Verify: compiles with zero warnings, zero Qt, zero ImGui.
2. **Add `ImGuiTheme.{h,cpp}` and conditional `TextureCache.{h,cpp}`:**
   - Wire into `apps/scraper-imgui/{CMakeLists.txt,main.cpp}` gated on `TFM_HAS_IMGUI_IMAGES`.
   - Verify: default build (`TFM_IMGUI_ENABLE_IMAGES=AUTO`) compiles and links cleanly; `--help` exits `0`.
3. **Add unit & zero-heap tests in `TestScraperImGui.cpp`:**
   - `computeDpiScale()` (`0`, negative, `NaN`, `Inf`, `96`, `144`, `192`, `480`).
   - `sniffImageMagic()` (PNG, JPEG, WebP, truncated headers, plain text) under `ZeroHeapGuard`.
   - `validateImagePayload()` (valid, `> 4 MiB`, empty, unknown magic, `0` dim, `4097` dim) under `ZeroHeapGuard`.
   - Verify: full `ctest` passes (`100%`) with zero warnings.
4. **Verify explicit `-DTFM_IMGUI_ENABLE_IMAGES=OFF` build:**
   - Ensure `tfm-scraper-gui` compiles cleanly both with `AUTO`/`ON` (`TextureCache` enabled) and `OFF` (`TextureCache` omitted).
5. **Run static compliance checks & update doc status:**
   - Run `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.
   - Mark this plan `(*Implemented*)`.
