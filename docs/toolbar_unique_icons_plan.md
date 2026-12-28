# Unique Toolbar Icons Implementation Plan

Detailed plan to give every top-toolbar action in `tfm-gui` a distinct monochrome SVG icon and `IconId`, eliminating all intra-toolbar duplicates and navigation-rail icon collisions.

Related docs:
- [qt_hidpi_svg_icons_plan.md](qt_hidpi_svg_icons_plan.md)
- [app_icons_and_visual_identity_plan.md](app_icons_and_visual_identity_plan.md)
- [multi_source_and_task_bar_plan.md](multi_source_and_task_bar_plan.md)
- [ui_step1_toolbar_menus_plan.md](ui_step1_toolbar_menus_plan.md) (regroups 15 of the 20 toolbar actions into `Media`/`Tools`/`Sync` menus while keeping all 27 icons unique)

---

## 1. Problem Summary

The top `QToolBar` in [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) defines **20 icon-only actions** at `16x16` px using only **11 distinct `IconId` values**. Six icons are reused across multiple toolbar actions, and three also collide with the left navigation rail:

| `IconId` | SVG | Toolbar Uses | Nav Rail Collision |
| :--- | :--- | :---: | :--- |
| `Sync` | `sync.svg` | 4 (`Scan All Sources`, `Trakt Sync...`, `Kodi...`, `Server...`) | `Sync Conflicts` |
| `Rename` | `rename.svg` | 3 (`Rename Preview...`, `Edit...`, `Bulk Edit...`) | - |
| `Sliders` | `sliders.svg` | 2 (`Scan Settings...`, `Sync Filters...`) | - |
| `Image` | `image.svg` | 2 (`Artwork && Trailers...`, `Grab Still`) | - |
| `Code` | `code.svg` | 2 (`NFO Tools...`, `Post-Process...`) | - |
| `Film` | `film.svg` | 2 (`Re-probe Media`, `Detect Aspect`) | `Movies` |
| `Folder` | `folder.svg` | 1 (`Data Sources...`) | `Files` |

In addition, `film.svg` and `storage.svg` share a very similar rounded-rectangle grid silhouette at `16x16` px.

**Goal:** Assign **27 distinct `IconId` values** across all **27 chrome icons** (7 navigation rail items + 20 toolbar actions) by adding **12 new monochrome SVGs**, registering them in `resources.qrc` and `IconFactory.{h,cpp}`, updating `MainWindow.cpp`, and locking uniqueness in GTest.

---

## 2. Architecture & Data Flow

### ASCII Diagram

```
+-----------------------------------------------------------------------+
|                       tfm-gui Icon Pipeline                           |
|                                                                       |
|  apps/gui-qt/resources/icons/*.svg  (22 existing + 12 new = 34 SVGs)  |
|                |                                                      |
|                v                                                      |
|  apps/gui-qt/resources.qrc  (prefix ":/icons/<name>.svg")             |
|                |                                                      |
|                v                                                      |
|  IconFactory.{h,cpp}  (enum class IconId + iconResourcePath switch)   |
|                |                                                      |
|                v  (HiDPI QSvgRenderer + SourceIn theme tint cache)    |
|  MainWindow.cpp                                                       |
|   +-- Nav Rail (7 unique IconIds)                                     |
|   +-- Top Toolbar (20 unique IconIds, disjoint from Nav Rail)         |
|                |                                                      |
|                v                                                      |
|  TestModels.cpp & TestMainWindow.cpp                                  |
|   +-- All 34 IconIds load non-null                                    |
|   +-- Toolbar + Nav Rail IconIds are pairwise distinct                |
+-----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    SVG["resources/icons/*.svg (22 existing + 12 new)"] --> QRC["resources.qrc (:/icons/...)"]
    QRC --> IF["IconFactory.h / IconFactory.cpp (IconId enum + switch)"]
    IF --> NAV["MainWindow Nav Rail (7 unique icons)"]
    IF --> TB["MainWindow Top Toolbar (20 unique icons)"]
    NAV --> TEST["GTest: Load + Pairwise Uniqueness Checks"]
    TB --> TEST
```

---

## 3. Complete Icon Mapping Matrix (27 / 27 Unique)

### 3.1 Left Navigation Rail (7 items - unchanged)

| # | Label | `IconId` | SVG File |
| :-: | :--- | :--- | :--- |
| 1 | `Files` | `IconId::Folder` | `folder.svg` |
| 2 | `Movies` | `IconId::Film` | `film.svg` |
| 3 | `TV Shows` | `IconId::Tv` | `tv.svg` |
| 4 | `Music` | `IconId::Music` | `music.svg` |
| 5 | `Sync Conflicts` | `IconId::Sync` | `sync.svg` |
| 6 | `Duplicates` | `IconId::Duplicates` | `duplicates.svg` |
| 7 | `Storage Map` | `IconId::Storage` | `storage.svg` |

### 3.2 Top Toolbar (20 actions - zero collisions)

| # | Action Text | Previous `IconId` | New `IconId` | SVG File | Change |
| :-: | :--- | :--- | :--- | :--- | :--- |
| 1 | `Data Sources...` | `Folder` | `Database` | `database.svg` | New SVG |
| 2 | `Scan All Sources` | `Sync` | `ScanRefresh` | `scan-refresh.svg` | New SVG |
| 3 | `Scan Settings...` | `Sliders` | `Sliders` | `sliders.svg` | Keep |
| 4 | `Artwork && Trailers...` | `Image` | `Image` | `image.svg` | Keep |
| 5 | `Scrape && Match...` | `Search` | `Search` | `search.svg` | Keep |
| 6 | `Subtitles...` | `Subtitles` | `Subtitles` | `subtitles.svg` | Keep |
| 7 | `Rename Preview...` | `Rename` | `Rename` | `rename.svg` | Keep |
| 8 | `NFO Tools...` | `Code` | `Code` | `code.svg` | Keep |
| 9 | `Diagnostics...` | `Wrench` | `Wrench` | `wrench.svg` | Keep |
| 10 | `Trakt Sync...` | `Sync` | `CloudSync` | `cloud-sync.svg` | New SVG |
| 11 | `Post-Process...` | `Code` | `Terminal` | `terminal.svg` | New SVG |
| 12 | `Kodi...` | `Sync` | `Cast` | `cast.svg` | New SVG |
| 13 | `Server...` | `Sync` | `Server` | `server.svg` | New SVG |
| 14 | `Sync Filters...` | `Sliders` | `Filter` | `filter.svg` | New SVG |
| 15 | `Edit...` | `Rename` | `Edit` | `edit.svg` | New SVG |
| 16 | `Bulk Edit...` | `Rename` | `BulkEdit` | `bulk-edit.svg` | New SVG |
| 17 | `Export Catalog...` | `Export` | `Export` | `export.svg` | Keep |
| 18 | `Re-probe Media` | `Film` | `Probe` | `probe.svg` | New SVG |
| 19 | `Detect Aspect` | `Film` | `AspectRatio` | `aspect-ratio.svg` | New SVG |
| 20 | `Grab Still` | `Image` | `Camera` | `camera.svg` | New SVG |

Total SVGs after implementation: 22 existing + 12 new = **34 embedded SVGs**.

Note: Existing unused icons (`Eye`, `Lock`, `Alert`) and placeholder SVGs (`PlaceholderPoster`, `PlaceholderFanart`, `PlaceholderActor`) are left untouched.

---

## 4. New Monochrome SVG Specification

Every new SVG must match the existing repository style in [resources/icons/](../apps/gui-qt/resources/icons/) so `IconFactory` can tint it cleanly via `QPainter::CompositionMode_SourceIn`:

```xml
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="#E2E8F0" stroke-width="1.75" stroke-linecap="round" stroke-linejoin="round">
  ...
</svg>
```

Visual rules:
- `viewBox="0 0 24 24"`, uniform padding (`>= 2` units from edge for crisp `16x16` px rendering).
- `fill="none"`, `stroke="#E2E8F0"`, `stroke-width="1.75"`, `stroke-linecap="round"`, `stroke-linejoin="round"`.
- No embedded `<style>`, `<text>`, raster images, filters, or opaque backgrounds.
- Keep silhouettes visually distinct at `16x16` px (avoid reusing plain rounded-rect grids that resemble `film.svg` or `storage.svg`).

### Planned Geometries

| File | `IconId` | Silhouette Description |
| :--- | :--- | :--- |
| `database.svg` | `Database` | Top ellipse + two vertical sides + middle and bottom curved arcs (library sources). |
| `scan-refresh.svg` | `ScanRefresh` | Four corner scan brackets framing a single clockwise circular arrow (distinct from double-arrow `sync.svg`). |
| `cloud-sync.svg` | `CloudSync` | Cloud contour with a small vertical up/down transfer arrow inside. |
| `terminal.svg` | `Terminal` | Rounded rect with `>` chevron and `_` cursor baseline. |
| `cast.svg` | `Cast` | Screen corner frame with three concentric bottom-left broadcast arcs. |
| `server.svg` | `Server` | Two stacked horizontal rack bars with left status dot per bar. |
| `filter.svg` | `Filter` | Classic funnel polygon narrowing to a vertical stem. |
| `edit.svg` | `Edit` | Open square box with diagonal pencil entering the top-right corner (distinct from `rename.svg` baseline pencil). |
| `bulk-edit.svg` | `BulkEdit` | Three stacked horizontal list lines on the left with a small diagonal pencil on the right. |
| `probe.svg` | `Probe` | Horizontal oscilloscope / pulse waveform (`M2 12h4l3-7 4 14 3-7h6`). |
| `aspect-ratio.svg` | `AspectRatio` | Wide frame with opposing top-left and bottom-right inner corner brackets. |
| `camera.svg` | `Camera` | Camera body with raised viewfinder notch and centered lens circle. |

---

## 5. Step-by-Step Implementation Plan

Each step is small, verifiable, and additive:

1. **Baseline check**
   - Confirm current `FileManagerQtTests` passes before editing.
   - Verify: `ctest --test-dir build -R FileManagerQt --output-on-failure`

2. **Add the 12 new monochrome SVG files**
   - Create under `apps/gui-qt/resources/icons/`:
     `database.svg`, `scan-refresh.svg`, `cloud-sync.svg`, `terminal.svg`, `cast.svg`, `server.svg`, `filter.svg`, `edit.svg`, `bulk-edit.svg`, `probe.svg`, `aspect-ratio.svg`, `camera.svg`.
   - Verify: Visually confirm each SVG parses cleanly with `viewBox="0 0 24 24"`, `fill="none"`, and `stroke="#E2E8F0"`.

3. **Register resources in `apps/gui-qt/resources.qrc`**
   - Add `<file alias="<name>.svg">resources/icons/<name>.svg</file>` entries for all 12 new SVGs inside `<qresource prefix="/icons">`.
   - Verify: Build `tfm-gui` and ensure `rcc` reports zero missing files.

4. **Extend `IconFactory.h` and `IconFactory.cpp`**
   - Append the 12 new enumerators to `enum class IconId : std::uint8_t` in [IconFactory.h](../apps/gui-qt/IconFactory.h) (preserving existing numeric values for backward safety):
     `Database`, `ScanRefresh`, `CloudSync`, `Terminal`, `Cast`, `Server`, `Filter`, `Edit`, `BulkEdit`, `Probe`, `AspectRatio`, `Camera`.
   - Add the corresponding `case` branches in `iconResourcePath(IconId id)` in [IconFactory.cpp](../apps/gui-qt/IconFactory.cpp).
   - Verify: Compiler warning-free (`-Wall -Wextra -pedantic -Werror`, exhaustive `switch` check passes with no missing enum cases).

5. **Update toolbar icon assignments in `apps/gui-qt/MainWindow.cpp`**
   - Replace the 12 colliding `loadIcon(...)` arguments in [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) per Section 3.2.
   - Keep action texts, slots, ordering, and nav rail icons unchanged.
   - Verify: Build `tfm-gui` and visually inspect the toolbar screenshot.

6. **Update & add GTest coverage**
   - In [TestModels.cpp](../tests/FileManagerQtTests/TestModels.cpp) (`IconFactoryLoadsAllEmbeddedSvgsAndWindowIcon`): add all 12 new `IconId` values to `kAllIds[]` so every embedded SVG is verified non-null and valid.
   - In [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp): add a regression test verifying that:
     - The toolbar still exposes all 20 actions with non-null icons.
     - Optional future check: rendered pixmap cache keys (or `objectName`/property helper on `QAction` if added) are pairwise distinct across toolbar actions and nav rail items. (Prefer a lightweight non-intrusive helper or `pixmap().toImage()` byte comparison to avoid polluting production APIs.)
   - Verify: `ctest --test-dir build -R FileManagerQt --output-on-failure`

7. **Full verification gate**
   - Run full CTest suite: `ctest --test-dir build --output-on-failure`
   - Run compliance scripts:
     - `python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files apps/gui-qt/IconFactory.h apps/gui-qt/IconFactory.cpp apps/gui-qt/MainWindow.cpp --strict`
     - `python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict`
     - `python3 scripts/verify_function_lengths.py apps tests`

---

## 6. Files Touched

| Path | Action | Purpose |
| :--- | :--- | :--- |
| `apps/gui-qt/resources/icons/database.svg` | Create | `Data Sources...` icon |
| `apps/gui-qt/resources/icons/scan-refresh.svg` | Create | `Scan All Sources` icon |
| `apps/gui-qt/resources/icons/cloud-sync.svg` | Create | `Trakt Sync...` icon |
| `apps/gui-qt/resources/icons/terminal.svg` | Create | `Post-Process...` icon |
| `apps/gui-qt/resources/icons/cast.svg` | Create | `Kodi...` icon |
| `apps/gui-qt/resources/icons/server.svg` | Create | `Server...` icon |
| `apps/gui-qt/resources/icons/filter.svg` | Create | `Sync Filters...` icon |
| `apps/gui-qt/resources/icons/edit.svg` | Create | `Edit...` icon |
| `apps/gui-qt/resources/icons/bulk-edit.svg` | Create | `Bulk Edit...` icon |
| `apps/gui-qt/resources/icons/probe.svg` | Create | `Re-probe Media` icon |
| `apps/gui-qt/resources/icons/aspect-ratio.svg` | Create | `Detect Aspect` icon |
| `apps/gui-qt/resources/icons/camera.svg` | Create | `Grab Still` icon |
| `apps/gui-qt/resources.qrc` | Edit | Embed the 12 new SVGs under `:/icons/` |
| `apps/gui-qt/IconFactory.h` | Edit | Append 12 new `IconId` enumerators |
| `apps/gui-qt/IconFactory.cpp` | Edit | Map 12 new `IconId` values in `iconResourcePath()` |
| `apps/gui-qt/MainWindow.cpp` | Edit | Assign unique icons to the 12 colliding toolbar actions |
| `tests/FileManagerQtTests/TestModels.cpp` | Edit | Verify all 34 embedded SVGs load |
| `tests/FileManagerQtTests/TestMainWindow.cpp` | Edit | Regression test for distinct toolbar/nav-rail icons |

---

## 7. Compliance & Risk Notes

- **Zero Tier 1 impact:** Changes are strictly confined to Tier 3 (`apps/gui-qt`) and its GUI test suite (`tests/FileManagerQtTests`). No Core library or wire protocol is modified.
- **Qt SVG rendering:** All 12 SVGs must use basic SVG primitives (`path`, `rect`, `circle`, `line`, `polyline`, `polygon`, `ellipse`) supported by Qt's TinySVG subset (`QSvgRenderer`).
- **Enum stability:** New `IconId` values are appended at the end of `enum class IconId : std::uint8_t`; total count (34) fits well within `std::uint8_t` (0..255) and `kMaxIconCacheEntries` (256).
- **Theme compatibility:** Single-color stroke `#E2E8F0` ensures `loadIcon()` dark/light theme tinting works identically to existing icons.
- **Test anti-erosion:** Existing icon tests are only extended, never weakened or disabled.

---

## 8. Out of Scope (Optional Follow-Ups)

Kept separate from this change to minimize diff size:
- Adding `toolbar->addSeparator()` groupings (Sources | Metadata | Media Tools | Integrations | Export/Diagnostics).
- Moving secondary actions into a `QMenuBar` or `QToolButton::MenuButtonPopup`.
- Increasing toolbar icon size from `16x16` px to `20x20` px or switching to `Qt::ToolButtonTextBesideIcon`.
