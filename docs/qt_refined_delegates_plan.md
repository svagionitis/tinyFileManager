# Qt Refined Delegates Implementation Plan

Plan to extend [BadgeDelegate.cpp](../apps/gui-qt/BadgeDelegate.cpp) and introduce lightweight `QPainter`-only rendering for precomputed badge styles, status dots, rounded thumbnails/poster cards, and subtle row hover highlights across `apps/gui-qt/`, without adding child `QWidget`s per row.

---

## 1. Current Baseline & Gaps

- **Main views already clean of cell widgets:** no `setIndexWidget()` or `setCellWidget()` calls exist in `movieView_`, `tvShowView_`, `musicView_`, or `mediaFilesView_`. (Only small dialog tables in [ScanSettingsDialog.cpp](../apps/gui-qt/ScanSettingsDialog.cpp) and [EntityEditDialog.cpp](../apps/gui-qt/EntityEditDialog.cpp) use `setCellWidget()` for inline controls, which remain out of scope.)
- **Hot-path allocations in [BadgeDelegate.cpp](../apps/gui-qt/BadgeDelegate.cpp):** `paint()` currently constructs `QFont`, `QFontMetrics`, and pill `QColor` objects per cell, and `sizeHint()` rebuilds `QFontMetrics` per query.
- **Missing hover highlight:** `BadgeDelegate::paint()` handles `QStyle::State_Selected` but ignores `QStyle::State_MouseOver`.
- **Missing status dots & rounded thumbnails:** `MovieTableModel::kColWatched` (`"Yes"`/`"No"`) and `TvShowTableModel::kColStatus` render plain text only; no delegate paints crisp rounded thumbnails or poster cards with HiDPI placeholder fallback.
- **Existing attachments:** attached only to `kColBadges` in `movieView_`, `musicView_`, and `mediaFilesView_` inside [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp).

---

## 2. Architecture & Design

### ASCII Diagram

```text
+-----------------------------------------------------------------------+
|                     REFINED DELEGATE ARCHITECTURE                     |
|                                                                       |
|  [ThemePalette.{h,cpp}]                                               |
|    • Shared tokens: kRowHoverAlpha, kBadgeRadius, kCardRadius         |
|    • Existing: kTableRowHeight (26 px), tabularFont()                 |
|                     │                                                 |
|                     ▼                                                 |
|  [apps/gui-qt/BadgeDelegate.{h,cpp}]                                  |
|    • Precomputed StyleCache (QFont, QFontMetrics, pill QColor table,  |
|      hover brush, text/dot pens) invalidated only on font/DPR change  |
|    • Hover highlight helper (QStyle::State_MouseOver + State_Selected)|
|    • PaintMode::Badges       -> rounded stream/audio pills            |
|    • PaintMode::StatusDot    -> crisp dot + label (Watched / Status)  |
|    • PaintMode::PosterCard   -> rounded thumbnail + border + fallback |
|                     │                                                 |
|         ┌───────────┼───────────────────┐                             |
|         ▼           ▼                   ▼                             |
|  [movieView_]  [tvShowView_]  [musicView_ / mediaFilesView_]          |
|   Badges +      StatusDot      Badges +                               |
|   StatusDot                    hover highlight                        |
+-----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart LR
    TP["ThemePalette.{h,cpp} (Tokens)"] --> BD["BadgeDelegate.{h,cpp} (StyleCache + PaintMode)"]
    IC["IconFactory.{h,cpp} (PlaceholderPoster)"] -.-> BD
    AC["ArtworkCache.{h,cpp} (Optional QPixmap)"] -.-> BD
    BD --> MV["MainWindow: movieView_ (Badges + StatusDot)"]
    BD --> TV["MainWindow: tvShowView_ (StatusDot)"]
    BD --> MU["MainWindow: musicView_ & mediaFilesView_ (Badges)"]
```

---

## 3. Design Decisions & Safety Invariants

1. **Preserve existing constructor contract:** keep `BadgeDelegate(int badgesRole = Qt::UserRole + 1, QObject* parent = nullptr)` unchanged so existing callers stay source-compatible. Add a second overload (or enum parameter) selecting `PaintMode`.
2. **Precomputed style cache (no per-cell reallocations):**
   - Store `QFont`, `QFontMetrics`, pill `QColor` constants (`kColorResolution`, `kColorDynamicRange`, `kColorVideoCodec`, `kColorAudio`, `kColorDefault`), pill text `QColor`, and hover fill `QColor` as members.
   - Track the cached base `QFont` key (`family`, `pixelSize`, `pointSize`); refresh `StyleCache` only when `option.font` changes.
   - Reuse cached `QFontMetrics` in both `paint()` and `sizeHint()`.
3. **Subtle row hover & selection painting:**
   - Draw `option.palette.highlight()` when `QStyle::State_Selected` is set.
   - Draw a subtle translucent overlay (`QColor` derived from `option.palette.highlight()` with low alpha, e.g. `kRowHoverAlpha = 36`) when `QStyle::State_MouseOver` is set and the cell is not selected.
   - Enable `setMouseTracking(true)` on views that use hover highlights (or via a helper in [ThemePalette.cpp](../apps/gui-qt/ThemePalette.cpp) called alongside `enableSmoothScroll()`).
4. **Status dot mode (`PaintMode::StatusDot`):**
   - Paint a crisp antialiased `7 px` circle (filled `QColor` chosen from text semantics: green for `"Yes"`/`"Ended"`/`"Completed"`, blue for `"Continuing"`/`"Running"`, slate for `"No"`/`"-"`) vertically centered, followed by the display text using `option.palette` text color.
   - Keep `Qt::DisplayRole` text untouched for sorting, filtering, copy, and accessibility.
5. **Thumbnail / poster card mode (`PaintMode::PosterCard`):**
   - Accept an optional `thumbnailRole` returning a `QPixmap` (e.g. from [ArtworkCache.h](../libs/FileManagerQt/ArtworkCache.h) when a card/list view binds it).
   - Clip to a rounded `QPainterPath` (`kCardRadius = 6.0`) and scale with `Qt::KeepAspectRatioByExpanding` using `devicePixelRatioF()` so fractional DPI (125% / 150%) stays crisp.
   - Draw a `1 px` subtle border (`option.palette.mid()`) and fall back to `loadIcon(IconId::PlaceholderPoster, ...)` when the role returns an empty pixmap.
   - Keep `setUniformItemSizes(true)` documented for any future `QListView` poster grid using `PosterCard`.
6. **Zero raw `new`/`delete`, strict IWYU, function length `< 30` chars:**
   - Use `std::make_unique<BadgeDelegate>(...)` with `.release()` when transferring ownership to Qt views.
   - Keep helper functions short (`pillColorFor`, `dotColorFor`, `syncStyleCache`, `paintHoverBg`, `paintBadges`, `paintStatusDot`, `paintPosterCard`).
   - Use explicit `static_cast` for any signed/unsigned conversions and `{}` initialization throughout.
   - Zero Qt changes in Tier 1 Core libraries; all edits stay in Tier 3 (`apps/gui-qt/`) and tests (`tests/FileManagerQtTests/`).

---

## 4. Planned File Changes

1. **`apps/gui-qt/ThemePalette.h` & `apps/gui-qt/ThemePalette.cpp`**
   - Add delegate layout/alpha constants:
     - `inline constexpr double kBadgeRadius{4.0};`
     - `inline constexpr double kCardRadius{6.0};`
     - `inline constexpr int kStatusDotSize{7};`
     - `inline constexpr int kRowHoverAlpha{36};`
   - Keep existing `kTableRowHeight`, `kInspectorMargin`, `kInspectorSpacing`, `tabularFont()`, and `enableSmoothScroll()` unchanged.
2. **`apps/gui-qt/BadgeDelegate.h` & `apps/gui-qt/BadgeDelegate.cpp`**
   - Add `enum class DelegateMode : std::uint8_t { Badges = 0U, StatusDot, PosterCard };` (include `<cstdint>`).
   - Keep existing constructor `explicit BadgeDelegate(int badgesRole = Qt::UserRole + 1, QObject* parent = nullptr);` defaulting to `DelegateMode::Badges`.
   - Add overload `explicit BadgeDelegate(DelegateMode mode, int dataRole, QObject* parent = nullptr);`.
   - Add private `mutable StyleCache` struct holding precomputed `QFont`, `QFontMetrics`, pill height, and `QColor` entries, refreshed only when `option.font` changes.
   - Implement `paintHoverBg()`, `paintBadges()`, `paintStatusDot()`, and `paintPosterCard()`.
   - Update `sizeHint()` to reuse cached `QFontMetrics` for `Badges`, compute dot + text width for `StatusDot`, and return a consistent aspect-ratio card size for `PosterCard`.
   - Keep `Qt::NoPen` / `painter->save()` / `painter->restore()` strictly balanced with early return on `painter == nullptr`.
3. **`apps/gui-qt/MainWindow.cpp`**
   - Keep existing `Badges` delegates on `movieView_` (`kColBadges`), `musicView_` (`kColBadges`), and `mediaFilesView_` (`kColBadges`).
   - Attach `DelegateMode::StatusDot` delegate to:
     - `movieView_` column `tfm::qt::MovieTableModel::kColWatched` (`Qt::DisplayRole`).
     - `tvShowView_` column `tfm::qt::TvShowTableModel::kColStatus` (`Qt::DisplayRole`).
   - Enable `setMouseTracking(true)` on `movieView_->viewport()`, `tvShowView_->viewport()`, `musicView_->viewport()`, and `mediaFilesView_->viewport()` so `QStyle::State_MouseOver` triggers reliably on hover.
4. **`tests/FileManagerQtTests/TestMainWindow.cpp`**
   - Add `RefinedDelegatePaintsBadgesStatusDotAndCardOffscreen`:
     - Renders `BadgeDelegate` in `Badges`, `StatusDot`, and `PosterCard` modes onto offscreen `QImage` targets (including empty role fallback, `State_Selected`, `State_MouseOver`, and `nullptr` painter guard).
     - Verifies non-identical pixel output between default, hovered, and selected states.
     - Verifies `PosterCard` handles both populated `QPixmap` and null `QPixmap` (placeholder fallback) without crashing.
     - Verifies `sizeHint()` returns positive dimensions for all three modes and matches cached metrics across repeated calls.
     - Verifies `MainWindow` attaches `BadgeDelegate` to `movieView_` (`kColBadges`, `kColWatched`), `tvShowView_` (`kColStatus`), `musicView_` (`kColBadges`), and `mediaFilesView_` (`kColBadges`), and enables viewport mouse tracking.
   - Keep all existing tests untouched (no weakening or disabling).

---

## 5. Rollout Phases (Verifiable Steps)

1. **Step 1 — Add delegate tokens** in [ThemePalette.h](../apps/gui-qt/ThemePalette.h).
   - *verify:* build `GuiQtCore` with `-Wall -Wextra -pedantic -Werror`.
2. **Step 2 — Refactor `BadgeDelegate` with `StyleCache` and `DelegateMode`** (`Badges`, `StatusDot`, `PosterCard`, hover highlight).
   - *verify:* static checks pass and `GuiQtCore` compiles with 0 warnings.
3. **Step 3 — Wire `StatusDot` delegates & viewport mouse tracking** in [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp).
   - *verify:* `MainWindow` compiles cleanly; existing `Badges` attachments unchanged.
4. **Step 4 — Add offscreen unit tests & run full verification gate** in [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp).
   - *verify:* full CTest suite passes with 0 warnings and 0 failures.

---

## 6. Verification Commands

```bash
# Static compliance checks
python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py \
  --files apps/gui-qt/ThemePalette.h apps/gui-qt/BadgeDelegate.h apps/gui-qt/BadgeDelegate.cpp apps/gui-qt/MainWindow.cpp tests/FileManagerQtTests/TestMainWindow.cpp \
  --strict
python3 scripts/verify_function_lengths.py apps/gui-qt tests/FileManagerQtTests
python3 scripts/verify_type_conversions.py apps/gui-qt tests/FileManagerQtTests
python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict

# Build & full test suite (Linux)
./scripts/build.sh
ctest --test-dir build --output-on-failure
```

```powershell
# Windows fast iteration build & test
.\scripts\Build.ps1 -Config RelWithDebInfo -Target TestFileManagerQt -RunTests
```
