# Qt HiDPI-Aware SVG Icons Implementation Plan

Plan to upgrade [IconFactory.cpp](../apps/gui-qt/IconFactory.cpp) so cached SVG pixmaps are keyed by `(id/name, logicalSize, devicePixelRatio, color)` for crisp rendering on fractional DPI displays (125% / 150% / 200% / 300%) while preserving full backward compatibility.

---

## 1. Current Baseline & Gaps

- **Hardcoded scale factor:** `renderSvgPixmap()` in [IconFactory.cpp](../apps/gui-qt/IconFactory.cpp) always renders at `constexpr int kScale{2};`. Fractional DPI screens (125% / 150%) downscale non-uniformly; 300% screens upscale.
- **Hardcoded logical size:** `loadIcon()` fixes `px = 64` for `IconId::AppGui` and `20` for every other icon, ignoring `toolbar->setIconSize(QSize{16, 16})` in [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) and card sizes in [BadgeDelegate.cpp](../apps/gui-qt/BadgeDelegate.cpp).
- **Coarse cache key:** `cache` is `QHash<std::uint32_t, QIcon>` keyed only by `(id, darkTheme, tone)`. Changing size, `devicePixelRatio`, or tint color reuses the wrong raster.
- **Unbounded cache:** no upper bound or `clearIconCache()` helper exists if windows move across monitors with different DPI scales.

---

## 2. Architecture & Design

### ASCII Diagram

```text
+-----------------------------------------------------------------------+
|                    HIDPI SVG ICON CACHE ARCHITECTURE                  |
|                                                                       |
|  Caller (MainWindow / BadgeDelegate / Dialogs)                        |
|    • loadIcon(id, darkTheme, tone)          [legacy compat wrapper]   |
|    • loadIcon(id, logicalPx, dpr, darkTheme, tone)                    |
|    • loadIconPixmap(id, logicalPx, dpr, color)                        |
|                     │                                                 |
|                     ▼                                                 |
|  [IconCacheKey]                                                       |
|    • iconId     : std::uint8_t   (or resource path QString)           |
|    • logicalPx  : std::int32_t   (clamped [1, 1024])                  |
|    • dprHundred : std::int32_t   (std::lround(dpr * 100.0))           |
|    • colorRgba  : std::uint32_t  (0 for multi-color SVGs)             |
|                     │                                                 |
|         ┌───────────┴───────────┐                                     |
|         ▼                       ▼                                     |
|  [Cache Hit]            [Cache Miss -> QSvgRenderer]                  |
|   Return QPixmap/QIcon   physPx = lround(logicalPx * dpr)             |
|                          pm.setDevicePixelRatio(dpr)                  |
|                          Optional CompositionMode_SourceIn tint       |
+-----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart LR
    C["Callers (MainWindow, BadgeDelegate)"] --> API["IconFactory.{h,cpp}"]
    API --> KEY["IconCacheKey (id, logicalPx, dprHundred, colorRgba)"]
    KEY --> HIT{"Cache Hit?"}
    HIT -->|Yes| RET["Return cached QPixmap / QIcon"]
    HIT -->|No| SVG["QSvgRenderer -> QPixmap(physPx, dpr)"]
    SVG --> TINT["Optional SourceIn color tint"]
    TINT --> STORE["Store in bounded cache (max 256)"]
    STORE --> RET
```

---

## 3. Design Decisions & Safety Invariants

1. **Preserve legacy API:** keep `loadIcon(IconId id, bool darkTheme = true, IconTone tone = IconTone::Normal)` unchanged, forwarding to the HiDPI overload with `logicalPx = (id == IconId::AppGui) ? 64 : 20` and `dpr = defaultDevicePixelRatio()` (queried from `qApp->devicePixelRatio()` when non-null, else `1.0`).
2. **Exact cache key tuple:** include `(id, logicalPx, dprHundred, colorRgba)`:
   - Quantize `dpr` as `dprHundred = static_cast<std::int32_t>(std::lround(clampedDpr * 100.0))` so floating-point noise does not split cache entries (`1.25 -> 125`, `1.5 -> 150`, `2.0 -> 200`).
   - Clamp `logicalPx` to `[1, 1024]` and `dpr` to `[1.0, 4.0]` to prevent zero-size or runaway allocations from invalid inputs.
   - Use `colorRgba = 0U` for multi-color icons (`AppGui`, `PlaceholderPoster`, `PlaceholderFanart`, `PlaceholderActor`) so distinct tones never duplicate identical multi-color rasters.
3. **Bounded cache size:** cap cached entries at `kMaxIconCacheEntries{256U}`; clear on overflow (or expose `clearIconCache()` for tests and theme reloads).
4. **Fractional DPI sharpness:** compute `physPx = static_cast<int>(std::lround(static_cast<double>(logicalPx) * dpr))`, render with `QPainter::Antialiasing`, and call `pm.setDevicePixelRatio(dpr)`.
5. **Graceful non-SVG fallback:** preserve `#if defined(TFM_HAS_QT_SVG)` guard and return `QIcon{path}` / empty `QPixmap{}` when QtSvg is disabled or SVG fails to load.
6. **Strict compliance:** `#include <cstdint>` and `<cstddef>`, explicit `std::` qualification, explicit `static_cast`, `{}` initialization, `[[nodiscard]]`, and function names `< 30` characters.

---

## 4. Planned File Changes

1. **`apps/gui-qt/IconFactory.h` & `apps/gui-qt/IconFactory.cpp`**
   - Add `struct IconCacheKey` (internal in `.cpp`) with `operator==` and `qHash`.
   - Add `[[nodiscard]] QPixmap loadIconPixmap(IconId id, int logicalPx, qreal dpr, const QColor& color = QColor{});`.
   - Add `[[nodiscard]] QIcon loadIconForDpr(IconId id, int logicalPx, qreal dpr, bool darkTheme = true, IconTone tone = IconTone::Normal);`.
   - Add `void clearIconCache();` and `[[nodiscard]] std::size_t iconCacheSize() noexcept;`.
   - Update `renderSvgPixmap()` to accept `qreal dpr` instead of hardcoded `kScale{2}`.
   - Update `loadIcon()` to delegate to `loadIconForDpr()` using `defaultDevicePixelRatio()`.
2. **`apps/gui-qt/BadgeDelegate.cpp`**
   - In `paintPosterCard()`, pass `cardRect` logical size and `painter->device()->devicePixelRatioF()` to `loadIconPixmap()` (or `loadIconForDpr()`) so fallback posters render at exact physical resolution.
3. **`apps/gui-qt/MainWindow.cpp`**
   - Optional: use `loadIconForDpr(id, 16, devicePixelRatioF())` for toolbar actions so `16x16` icons match `toolbar->iconSize()` at exact DPR.
4. **`tests/FileManagerQtTests/TestMainWindow.cpp`**
   - Add `IconFactoryCachesBySizeDprAndColorAndBoundsEntries`:
     - Verifies distinct cache entries for different `(id, logicalPx, dpr, color)` tuples.
     - Verifies identical `(id, logicalPx, dpr, color)` reuses the same cache entry (`iconCacheSize()` unchanged).
     - Verifies fractional DPR (`1.25`, `1.5`) yields rounded physical dimensions (`lround(logicalPx * dpr)`) and exact `devicePixelRatio()`.
     - Verifies invalid inputs (`logicalPx <= 0`, `dpr <= 0.0`, `dpr > 4.0`) clamp safely without crashing.
     - Verifies multi-color icons ignore tint differences in the cache key.
     - Verifies `clearIconCache()` resets count to `0` and cache cap prevents unbounded growth.

---

## 5. Rollout Phases (Verifiable Steps)

1. **Step 1 — Extend `IconFactory` cache key and HiDPI rendering** in [IconFactory.h](../apps/gui-qt/IconFactory.h) and [IconFactory.cpp](../apps/gui-qt/IconFactory.cpp).
   - *verify:* `GuiQtCore` builds with 0 warnings under `-Wall -Wextra -pedantic -Werror`.
2. **Step 2 — Pass explicit size/DPR from `BadgeDelegate::paintPosterCard()`** in [BadgeDelegate.cpp](../apps/gui-qt/BadgeDelegate.cpp).
   - *verify:* existing delegate tests pass with identical or sharper output.
3. **Step 3 — Add unit tests** in [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp).
   - *verify:* static checks and `TestFileManagerQt` pass with zero regressions.

---

## 6. Verification Commands

```bash
# Static compliance checks
python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py \
  --files apps/gui-qt/IconFactory.h apps/gui-qt/IconFactory.cpp apps/gui-qt/BadgeDelegate.cpp tests/FileManagerQtTests/TestMainWindow.cpp \
  --strict
python3 scripts/verify_function_lengths.py apps/gui-qt tests/FileManagerQtTests
python3 scripts/verify_type_conversions.py apps/gui-qt tests/FileManagerQtTests
python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict

# Build & targeted Qt tests
cmake --build build --target TestFileManagerQt -j 4
env LD_LIBRARY_PATH=/home/theon/Qt/6.4.2/gcc_64/lib QT_QPA_PLATFORM=offscreen \
  ./build/tests/FileManagerQtTests/TestFileManagerQt \
  --gtest_filter="*IconFactory*:*RefinedDelegate*" --gtest_brief=1
```
