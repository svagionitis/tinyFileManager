# App Icons, SVGs & Visual Identity Implementation Plan

> Related roadmap: [future_features.md](future_features.md) | [client_feature_parity.md](client_feature_parity.md)

## 1. Objective & Design Philosophy ("Minimal, Smart & Modern")

Establish a crisp, modern, lightweight visual identity across **`tfm-gui`**, **`tfm-tui`**, and **`tfm-cli`** without external icon-pack bloat, runtime disk I/O, or Tier 1 dependency creep:

1. **One Unified Modern Brand Mark, Three Micro-Variants:** All three apps share a single geometric silhouette (**squircle tile + subtle slate gradient + inner hairline + folder/play notch**), differentiated only by a tiny bottom-right badge (`play` for GUI, `[_]` grid for TUI, `>_` prompt for CLI).
2. **Smart Reuse Over Icon Bloat (18 Minimal SVGs Total):** Instead of bundling 40+ icons, use **18 hand-authored monochrome `24x24` SVGs** (`1.75px` rounded stroke, `<= 6` primitives, `< 800 B` each, `< 20 KiB` total in `resources.qrc`) shared semantically across the nav rail, toolbar, context menus, and status indicators.
3. **Modern Duotone Active States & HiDPI Clarity:** Monochrome SVGs are tinted in memory via a cached `IconFactory` supporting `Normal` (muted slate), `Active` (cyan accent + subtle `14%` tint), and `Disabled` states, rendered at exact `devicePixelRatio` for razor-sharp 100%–300% DPI scaling.
4. **Zero-Dependency Modern Terminal Clients:** `tfm-tui` and `tfm-cli` remain 100% pure C++17 (zero Qt, zero image libraries), using TrueColor-accented single-cell `UTF-8` / `ASCII` glyphs (`UtfSymbols.h`) and TTY-guarded ANSI status styling.

---

## 2. Visual Identity & Minimal Icon Suggestions

### 2.1 Color Palette (Aligned with `ThemeDark.qss`)

| Token | Hex | Role |
| :--- | :--- | :--- |
| `TileTop` / `TileBot` | `#1E293B` -> `#0F172A` | Subtle diagonal slate squircle gradient |
| `TileBorder` | `#334155` (`45%`) | Crisp `1px` inner glass hairline |
| `Primary` | `#38BDF8` -> `#2DD4BF` | Cyan-to-teal modern folder stroke & active icon accent |
| `Highlight` | `#F59E0B` | Media play notch / missing-metadata warning (amber) |
| `ErrorAccent` | `#F87171` | Soft coral for errors / missing critical items |
| `StrokeDark` | `#CBD5E1` (`#E2E8F0` hover) | Monochrome UI icon stroke on dark theme |
| `StrokeLight` | `#334155` (`#0F172A` hover) | Monochrome UI icon stroke on light theme |

### 2.2 Three App Brand Icons (`assets/icons/`)

| Asset | Motif | Target Use |
| :--- | :--- | :--- |
| `assets/icons/tfm-gui.svg` | Dark-slate gradient squircle + `1px` hairline + cyan-to-teal folder + amber play notch | Qt6 window icon, Linux `hicolor` SVG, `.desktop`, Windows `.ico` (`16/32/48/256`) |
| `assets/icons/tfm-tui.svg` | Same modern squircle + folder silhouette + teal terminal pane `[_]` corner pill | README, release assets, terminal desktop launcher |
| `assets/icons/tfm-cli.svg` | Same modern squircle + folder silhouette + cyan prompt `>_` corner pill | README, package registries, docs |

Minimal modern `tfm-gui.svg` reference geometry (`64x64`, gradient + hairline + 3 primitives, ~680 bytes):

```xml
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 64">
  <defs>
    <linearGradient id="bg" x1="0" y1="0" x2="1" y2="1">
      <stop offset="0%" stop-color="#1E293B"/><stop offset="100%" stop-color="#0F172A"/>
    </linearGradient>
    <linearGradient id="fg" x1="0" y1="0" x2="1" y2="1">
      <stop offset="0%" stop-color="#38BDF8"/><stop offset="100%" stop-color="#2DD4BF"/>
    </linearGradient>
  </defs>
  <rect width="64" height="64" rx="16" fill="url(#bg)"/>
  <rect x="1" y="1" width="62" height="62" rx="15" fill="none" stroke="#334155" stroke-opacity="0.45"/>
  <path d="M13 21a4 4 0 0 1 4-4h11l5 5h14a4 4 0 0 1 4 4v19a4 4 0 0 1-4 4H17a4 4 0 0 1-4-4V21z"
        fill="#38BDF8" fill-opacity="0.10" stroke="url(#fg)" stroke-width="3.2" stroke-linejoin="round"/>
  <polygon points="28,28 28,43 41,35.5" fill="#F59E0B"/>
</svg>
```

### 2.3 Curated 18-Icon Minimal Set for `tfm-gui` (`apps/gui-qt/resources/icons/`)

Every icon uses `viewBox="0 0 24 24"`, `fill="none"`, `stroke="#E2E8F0"`, `stroke-width="1.75"`, `stroke-linecap="round"`, `stroke-linejoin="round"`:

| # | Filename | Minimal Geometric Motif | Reused Across |
| :-: | :--- | :--- | :--- |
| 1 | `folder.svg` | Clean folder outline | Nav: **Files**; Data Sources |
| 2 | `film.svg` | Rounded frame + 2 sprocket ticks | Nav: **Movies**; Re-probe / Aspect / Still |
| 3 | `tv.svg` | Rounded screen + stand line | Nav: **TV Shows** |
| 4 | `music.svg` | Single beamed eighth note | Nav: **Music** |
| 5 | `sync.svg` | Two opposing curved arrows | Nav: **Sync**; Scan All; Trakt Sync |
| 6 | `duplicates.svg` | Two overlapping squares | Nav: **Duplicates** |
| 7 | `storage.svg` | 3-pane treemap rectangle | Nav: **Storage Map** |
| 8 | `search.svg` | Circle + diagonal handle | Scrape & Match; Filter input |
| 9 | `image.svg` | Frame + mountain/sun dot | Artwork & Trailers; Actor Headshots |
| 10 | `subtitles.svg` | Speech box + 2 caption lines | Subtitles search/download |
| 11 | `rename.svg` | Cursor bar + edit pen | Rename Preview; Bulk Edit |
| 12 | `code.svg` | `< / >` angle brackets | NFO Tools; Post-Process Scripts |
| 13 | `sliders.svg` | 2 horizontal lines + 2 knobs | Scan Settings; Sync Filters; More Filters |
| 14 | `export.svg` | Tray + upward/outward arrow | Export Catalog |
| 15 | `wrench.svg` | Minimal spanner / check-pulse | Diagnostics (`doctor`) |
| 16 | `status-eye.svg` | Eye outline (watched) / slash variant | Watched indicator & context toggle |
| 17 | `status-lock.svg` | Padlock silhouette | `<lockdata>` scrape guard badge |
| 18 | `status-alert.svg` | Small triangle + exclamation dot | Missing NFO / Artwork / Trailer / Offline |

Plus **3 ultra-light placeholder SVGs** (`< 400 B` each):
- `placeholder-poster.svg` (`2:3` aspect, subtle film outline on `#1E2430`)
- `placeholder-fanart.svg` (`16:9` aspect, subtle landscape frame)
- `placeholder-actor.svg` (`1:1` aspect, minimal head-and-shoulders silhouette for `.actors/`)

### 2.4 `tfm-tui` Zero-Image Single-Cell Glyphs (`apps/tui/UtfSymbols.h`)

All UTF-8 glyphs are strictly **1 terminal cell wide** (BMP geometric/misc symbols — **no wide emoji** that break column alignment across terminals):

| Concept | UTF-8 (`TuiGlyphMode::Utf8`) | ASCII (`TuiGlyphMode::Ascii`) |
| :--- | :--- | :--- |
| Files tab | `▤` (`U+25A4`) | `F` |
| Movies tab | `▶` (`U+25B6`) | `M` |
| TV Shows tab | `▣` (`U+25A3`) | `T` |
| Music tab | `♪` (`U+266A`) | `A` |
| Sync tab | `⇄` (`U+21C4`) | `S` |
| Duplicates tab | `⧉` (`U+29C9`) | `D` |
| Storage tab | `▦` (`U+25A6`) | `U` |
| Watched / Unwatched | `●` / `○` | `*` / `-` |
| Locked (`<lockdata>`) | `◆` (`U+25C6`) | `L` |
| Missing metadata | `✗` (`U+2716`) | `!` |

### 2.5 `tfm-cli` Modern Terminal Visuals & Output Clarity

Use the slanted **`TinyFM` multi-line ASCII banner** with brand colors on interactive TTY `--help`, paired with consistent status prefixes and strict script-safety guarantees:

- **Interactive TTY `--help` Multi-Line Banner (pure 7-bit ASCII, works in every terminal):**

```text
  ______ _             ______ __  __
 /_  __/(_)___  __  __/ ____//  |/  /
  / /  / / __ \/ / / / /_   / /|_/ /   tinyFileManager CLI 0.1.0
 / /  / / / / / /_/ / __/  / /  / /    Files | Media | Scrapers | Sync
/_/  /_/_/ /_/\__, /_/    /_/  /_/
             /____/
```

- **Banner Colorization (TTY-only, auto-disabled on `NO_COLOR` / `TERM=dumb` / non-TTY):**
  - **TrueColor (`COLORTERM=truecolor|24bit`):** `Tiny` rendered in cyan-to-teal vertical gradient (`#38BDF8` -> `#2DD4BF`, `\x1b[38;2;R;G;Bm`), `FM` rendered in bold warm amber (`#F59E0B`, `\x1b[1;38;2;245;158;11m`), subtitle in muted slate (`#94A3B8`).
  - **16-color ANSI fallback:** `Tiny` in bright cyan (`\x1b[96m`), `FM` in bold yellow/amber (`\x1b[1;33m`), subtitle in dim gray (`\x1b[90m`).
  - **Plain fallback (`NO_COLOR` / non-TTY):** raw uncolored ASCII (or omitted on piped/JSON commands).
- **Consistent Status Prefixes (colorized only on interactive TTY when `NO_COLOR` is unset):**

| Prefix | TTY Color (ANSI) | Meaning |
| :--- | :--- | :--- |
| `[OK]` | Teal / Cyan (`\x1b[36m`) | Completed operations, passing `doctor` checks |
| `[DRY]` | Bright Cyan (`\x1b[96m`) | Dry-run preview lines (`--dry-run`, preview-only `rename`) |
| `[WARN]` | Amber / Yellow (`\x1b[33m`) | Skipped items, missing optional tools, non-fatal warnings |
| `[ERR]` | Coral / Red (`\x1b[31m`) | Failures written to `stderr` |
| Dim text | Gray (`\x1b[90m`) | Secondary counts, paths, and usage hints |

- **Strict Script-Safety Contract:**
  - `tfm-cli --version` always prints plain `tfm-cli 0.1.0\n` (zero banner, zero ANSI).
  - Any `--json` command always emits pure JSON (zero banner, zero ANSI).
  - Redirected stdout/stderr (`!isatty()`), `TERM=dumb`, or `NO_COLOR` set automatically disables all ANSI escape codes.
- **Grouped `--help` Output:** organize subcommands into 4 readable groups (**Library & Media**, **Metadata & Artwork**, **Sync & Deduplication**, **Automation & Diagnostics**).

---

## 3. Architecture & Asset Pipeline

### ASCII Diagram

```
+-------------------------------------------------------------------------------+
|                      ICON & VISUAL IDENTITY PIPELINE                          |
|                                                                               |
|  [assets/icons/] (Source-of-Truth Brand SVGs)                                 |
|    • tfm-gui.svg, tfm-tui.svg, tfm-cli.svg                                    |
|       │                                                                       |
|       ├──► scripts/generate_app_icons.py (dev helper -> .ico + hicolor PNGs)  |
|       │      ├─► apps/gui-qt/tfm-gui.rc (Win32 executable & taskbar icon)     |
|       │      └─► packaging/linux/tfm-gui.desktop + hicolor install rules      |
|       │                                                                       |
|       ▼                                                                       |
|  [apps/gui-qt/resources/icons/] (18 monochrome 24x24 SVGs + 3 placeholders)   |
|       │  embedded via apps/gui-qt/resources.qrc (prefix="/icons")             |
|       ▼                                                                       |
|  [apps/gui-qt/IconFactory.{h,cpp}] (cached QIcon tinting for dark/light)      |
|       │  wired into main.cpp (windowIcon), MainWindow (nav/toolbar/menus)     |
|       │                                                                       |
|  [apps/tui/UtfSymbols.h] (constexpr noexcept tabGlyph() & flagGlyph(), 0-heap)|
|  [apps/cli/CliOutput.{h,cpp}] (TTY-guarded compact ASCII help header)         |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    BRAND["assets/icons/tfm-{gui,tui,cli}.svg"] --> PKG["Win32 .rc (.ico) &amp; Linux .desktop / hicolor"]
    BRAND --> QRC["apps/gui-qt/resources.qrc (/icons)"]
    UI_SVGS["18 Minimal 24x24 SVGs + 3 Placeholders"] --> QRC
    QRC --> FACTORY["IconFactory (apps/gui-qt, cached tint)"]
    FACTORY --> GUI["MainWindow + main.cpp windowIcon"]
    UTF["UtfSymbols.h (0-heap constexpr UTF-8/ASCII)"] --> TUI["TuiRenderer (apps/tui)"]
    TTY["CliOutput TTY Banner Guard"] --> CLI["CliApp --help (apps/cli)"]
```

---

## 4. Detailed Component Implementation Plan

### 4.1 Brand Assets & Platform Packaging (`assets/icons/`, `packaging/`)
- Create `assets/icons/tfm-gui.svg`, `tfm-tui.svg`, and `tfm-cli.svg`.
- Add `scripts/generate_app_icons.py` (uses `rsvg-convert`/`inkscape` or `Pillow` when invoked by maintainers) to regenerate `apps/gui-qt/resources/tfm-gui.ico` (`16, 32, 48, 256`) and Linux `128/256/512` PNGs from `tfm-gui.svg`.
- Add `apps/gui-qt/tfm-gui.rc` (`IDI_ICON1 ICON DISCARDABLE "resources/tfm-gui.ico"`) and include it in `add_executable(tfm-gui ...)` under `if(WIN32)` in [apps/gui-qt/CMakeLists.txt](../apps/gui-qt/CMakeLists.txt).
- Add `packaging/linux/tfm-gui.desktop` (`Icon=tfm-gui`, `Categories=AudioVideo;FileManager;Qt;`) and optional `install()` rules for `share/icons/hicolor/scalable/apps/tfm-gui.svg`.

### 4.2 `tfm-gui` Vector Icons & `IconFactory` (`apps/gui-qt`)
- Add `Qt6::Svg` to `cmake/Dependencies.cmake` (`find_package(Qt6 ... OPTIONAL_COMPONENTS Svg)` or required alongside `Widgets`) so `QIcon(":/icons/...")` renders SVGs natively at any DPI.
- Add the 18 SVGs + 3 placeholders + `tfm-gui.svg` under `apps/gui-qt/resources/icons/` and register them in [apps/gui-qt/resources.qrc](../apps/gui-qt/resources.qrc) under `<qresource prefix="/icons">`.
- Create `apps/gui-qt/IconFactory.{h,cpp}`:
  - `enum class IconId : std::uint8_t { AppGui, Folder, Film, Tv, Music, Sync, Duplicates, Storage, Search, Image, Subtitles, Rename, Code, Sliders, Export, Wrench, Eye, Lock, Alert };`
  - `enum class IconTone : std::uint8_t { Normal = 0U, Active, Muted };`
  - `[[nodiscard]] QIcon loadIcon(IconId id, bool darkTheme = true, IconTone tone = IconTone::Normal);` — loads from `:/icons/...`, renders at HiDPI `devicePixelRatio` onto a `QPixmap` tinted for `Normal`/`Active`/`Muted` via `QPainter::CompositionMode_SourceIn` (preserving multi-color `AppGui`), and caches by `(IconId, darkTheme, tone)`.
- Wire in [apps/gui-qt/main.cpp](../apps/gui-qt/main.cpp): `app.setWindowIcon(tfm::gui::loadIcon(tfm::gui::IconId::AppGui));`.
- Wire in [apps/gui-qt/MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) & [ThemeDark.qss](../apps/gui-qt/resources/ThemeDark.qss):
  - Set `Normal` + `Active` (`QIcon::Selected`) icons on `navRail_` items with subtle rounded-pill selection styling (`border-radius: 6px`), plus `16px`/`18px` icons on toolbar `QAction`s and row context-menu actions.
  - Keep text labels visible (`Qt::ToolButtonTextBesideIcon` or concise tooltips) so usability never degrades.

### 4.3 `tfm-tui` Zero-Heap Glyph Helpers (`apps/tui/UtfSymbols.h`, `TuiRenderer.cpp`)
- Add `constexpr noexcept` helpers in [apps/tui/UtfSymbols.h](../apps/tui/UtfSymbols.h):
  - `[[nodiscard]] constexpr std::string_view tabGlyph(std::uint8_t tabIndex, TuiGlyphMode mode) noexcept;`
  - `[[nodiscard]] constexpr std::string_view watchedGlyph(bool watched, TuiGlyphMode mode) noexcept;`
  - `[[nodiscard]] constexpr std::string_view lockedGlyph(TuiGlyphMode mode) noexcept;`
- Update [apps/tui/TuiRenderer.cpp](../apps/tui/TuiRenderer.cpp) to prefix tab bar titles with `tabGlyph()` and show a compact box-drawn `tfm-tui` empty-state card when no sources are configured.

### 4.4 `tfm-cli` TTY-Guarded Output & Scannable Help (`apps/cli/CliOutput.{h,cpp}`, `CliParser.cpp`, `CliApp.cpp`)
- Add in `apps/cli/CliOutput.{h,cpp}`:
  - `enum class CliStatusKind : std::uint8_t { Ok = 0U, DryRun, Warn, Error };`
  - `[[nodiscard]] bool isInteractiveTty() noexcept;` (POSIX `isatty(STDOUT_FILENO)` / Win32 `_isatty(_fileno(stdout))`).
  - `[[nodiscard]] bool shouldUseColor() noexcept;` (`isInteractiveTty()`, `NO_COLOR` unset, `TERM != "dumb"`).
  - `[[nodiscard]] bool supportsTrueColor() noexcept;` (`COLORTERM` contains `truecolor` or `24bit`).
  - `[[nodiscard]] std::string formatHeader(bool useColor, bool useTrueColor);` — returns the 6-line slanted `TinyFM` ASCII banner with TrueColor (`Tiny` cyan->teal gradient, `FM` amber) or 16-color ANSI fallback.
  - `[[nodiscard]] std::string formatStatus(CliStatusKind kind, std::string_view msg, bool useColor);` — emits `[OK]`/`[DRY]`/`[WARN]`/`[ERR]` with optional ANSI styling.
- Update `CliParser::usageText()` to group subcommands cleanly into **Library & Media**, **Metadata & Artwork**, **Sync & Deduplication**, and **Automation & Diagnostics**.
- Wire `formatHeader()` into `CliApp::run()` for `CliCommandKind::Help` only when `isInteractiveTty()` is true (never on piped streams, unit-test `std::ostringstream`, `--version`, or `--json`).

---

## 5. Verification & Regression Gates

| Step | Action | Verification Gate |
| :-: | :--- | :--- |
| **1** | Create brand SVGs + 18 UI SVGs + 3 placeholders + `resources.qrc` | Validate well-formed XML on all SVGs (`python3` `xml.etree.ElementTree` check, `< 1 KiB` each) |
| **2** | Implement `IconFactory.{h,cpp}`, `main.cpp` window icon, `MainWindow` icons, Win32 `.rc`, Linux `.desktop` | `tfm-gui` + `TestFileManagerQt` compile with 0 warnings; new test verifies every `IconId` loads non-null `QIcon` and `MainWindow::windowIcon()` is non-null |
| **3** | Extend `UtfSymbols.h` + `TuiRenderer.cpp` + `CliOutput.{h,cpp}` | `TestCliTui` verifies `tabGlyph()`/`watchedGlyph()` are `noexcept` + zero-heap (`ZeroHeapGuard`) + valid UTF-8/ASCII, and `tfm-cli --version` / `--json` output stays unchanged |
| **4** | Full compliance & regression gate | Full CTest suite green + `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict` |
