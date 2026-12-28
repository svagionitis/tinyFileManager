# Step 1 Detailed Plan: Simplify Top Toolbar & Group Secondary Actions

Detailed implementation plan for **Step 1** of [ui_simplification_plan.md](ui_simplification_plan.md): replace the 20-icon flat toolbar in `apps/gui-qt` with 5 labelled primary actions plus 3 grouped dropdown menus (`Media`, `Tools`, `Sync`).

Related docs:
- [ui_simplification_plan.md](ui_simplification_plan.md)
- [toolbar_unique_icons_plan.md](toolbar_unique_icons_plan.md)

---

## 1. Goals & Non-Goals

**Goals**
- Show only **5 high-frequency actions** directly on the top `QToolBar` with `Qt::ToolButtonTextBesideIcon` labels.
- Move the remaining **15 secondary actions** into 3 right-aligned `QToolButton` dropdown menus (`Media`, `Tools`, `Sync`) with icons and clean separator grouping.
- Preserve every existing `QAction`, `IconId`, tooltip, and `FileManagerController` / `MainWindow` slot wiring — zero removed functionality.
- Keep `MainWindow::retranslateUi()` updating toolbar and menu titles/labels on live `QEvent::LanguageChange`.
- Update `ToolbarAndNavRailIconsAreAllDistinctAndNonNull` in [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp) to validate all **27 chrome icons** across nav rail + toolbar + dropdown menus without weakening uniqueness checks.

**Non-Goals**
- Do not change `FacetFilterBar`, `navRail_`, `inspectorTabs_`, `fileView_` columns, or `TaskProgressBarWidget` (Steps 2-6).
- Do not add or delete SVG assets in `apps/gui-qt/resources/icons/`.
- Do not touch Tier 1 (`libs/*Core`) or Tier 2 (`libs/FileManagerQt`).

---

## 2. Target Toolbar Layout

### ASCII Diagram

```
+-----------------------------------------------------------------------------+
| [db] Sources | [rf] Scan | [sr] Scrape | [rn] Rename | [ed] Edit  ...       |
|                                               [Media v] [Tools v] [Sync v]  |
+-----------------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart LR
    subgraph TB["QToolBar ('Library', TextBesideIcon, non-movable)"]
        P1["Sources (Database)"]
        P2["Scan (ScanRefresh)"]
        P3["Scrape (Search)"]
        P4["Rename (Rename)"]
        P5["Edit (Edit)"]
        SP["Expanding QWidget Spacer"]
        BM["Media v (QToolButton)"]
        BT["Tools v (QToolButton)"]
        BS["Sync v (QToolButton)"]
    end

    BM --> M1["Artwork & Trailers... (Image)"]
    BM --> M2["Subtitles... (Subtitles)"]
    BM --> M3["Bulk Edit... (BulkEdit)"]
    BM --> M4["---"]
    BM --> M5["Re-probe Media (Probe)"]
    BM --> M6["Detect Aspect (AspectRatio)"]
    BM --> M7["Grab Still (Camera)"]

    BT --> T1["NFO Tools... (Code)"]
    BT --> T2["Export Catalog... (Export)"]
    BT --> T3["Post-Process... (Terminal)"]
    BT --> T4["---"]
    BT --> T5["Scan Settings... (Sliders)"]
    BT --> T6["Diagnostics... (Wrench)"]

    BS --> S1["Trakt Sync... (CloudSync)"]
    BS --> S2["Kodi... (Cast)"]
    BS --> S3["Server... (Server)"]
    BS --> S4["---"]
    BS --> S5["Sync Filters... (Filter)"]
```

---

## 3. Exact Action & Menu Mapping (20 / 20 Preserved)

### 3.1 Primary Toolbar Actions (5)

| # | Short Label | Tooltip | `IconId` | Target Slot |
| :-: | :--- | :--- | :--- | :--- |
| 1 | `Sources` | `Data Sources...` | `IconId::Database` | `MainWindow::openDataSourcesDialog` |
| 2 | `Scan` | `Scan All Sources` | `IconId::ScanRefresh` | `FileManagerController::scanAllSources` |
| 3 | `Scrape` | `Scrape && Match...` | `IconId::Search` | `MainWindow::openScrapeMatchDialog` |
| 4 | `Rename` | `Rename Preview...` | `IconId::Rename` | `MainWindow::openRenameDialog` |
| 5 | `Edit` | `Edit...` | `IconId::Edit` | `MainWindow::openEntityEditDialog` |

### 3.2 `Media` Menu Button (6 actions)

| # | Action Text | `IconId` | Target Slot |
| :-: | :--- | :--- | :--- |
| 1 | `Artwork && Trailers...` | `IconId::Image` | `MainWindow::openArtworkDialog` |
| 2 | `Subtitles...` | `IconId::Subtitles` | `MainWindow::openSubtitleDialog` |
| 3 | `Bulk Edit...` | `IconId::BulkEdit` | `MainWindow::openBulkEditDialog` |
| - | *separator* | - | - |
| 4 | `Re-probe Media` | `IconId::Probe` | `MainWindow::reprobeSelected` |
| 5 | `Detect Aspect` | `IconId::AspectRatio` | `MainWindow::detectSelectedAspect` |
| 6 | `Grab Still` | `IconId::Camera` | `MainWindow::grabSelectedStill` |

### 3.3 `Tools` Menu Button (5 actions)

| # | Action Text | `IconId` | Target Slot |
| :-: | :--- | :--- | :--- |
| 1 | `NFO Tools...` | `IconId::Code` | `MainWindow::openNfoToolsDialog` |
| 2 | `Export Catalog...` | `IconId::Export` | `MainWindow::openExportDialog` |
| 3 | `Post-Process...` | `IconId::Terminal` | `MainWindow::openPostProcessDialog` |
| - | *separator* | - | - |
| 4 | `Scan Settings...` | `IconId::Sliders` | `MainWindow::openScanSettingsDialog` |
| 5 | `Diagnostics...` | `IconId::Wrench` | `MainWindow::openDiagnosticsDialog` |

### 3.4 `Sync` Menu Button (4 actions)

| # | Action Text | `IconId` | Target Slot |
| :-: | :--- | :--- | :--- |
| 1 | `Trakt Sync...` | `IconId::CloudSync` | `MainWindow::openTraktSyncDialog` |
| 2 | `Kodi...` | `IconId::Cast` | `MainWindow::openKodiDialog` |
| 3 | `Server...` | `IconId::Server` | `MainWindow::openServerDialog` |
| - | *separator* | - | - |
| 4 | `Sync Filters...` | `IconId::Filter` | `MainWindow::openSyncFilterDialog` |

**Accounting check:** `5 primary + 6 Media + 5 Tools + 4 Sync = 20 actions` (plus `7 navRail_` = **27 unique chrome icons**).

---

## 4. File-by-File Code Changes

### 4.1 [MainWindow.h](../apps/gui-qt/MainWindow.h)
- Add private helper declaration (function name `< 30` chars):
  - `void setupToolbar();`
- Add private member pointers for `retranslateUi()` and test introspection (all initialized with `{nullptr}`):
  - `QToolBar* mainToolBar_{nullptr};` (forward-declare `class QToolBar;` and `class QToolButton;`)
  - `QMenu* mediaMenu_{nullptr};`
  - `QMenu* toolsMenu_{nullptr};`
  - `QMenu* syncMenu_{nullptr};`
  - `QToolButton* mediaMenuBtn_{nullptr};`
  - `QToolButton* toolsMenuBtn_{nullptr};`
  - `QToolButton* syncMenuBtn_{nullptr};`
- Add minimal read-only accessor (or rely on `findChildren<QMenu*>()` with object names — preferred to avoid widening public API unnecessarily):
  - Use explicit `setObjectName(...)` on `mediaMenu_` (`"mediaMenu"`), `toolsMenu_` (`"toolsMenu"`), `syncMenu_` (`"syncMenu"`), and `mainToolBar_` (`"libraryToolBar"`).

### 4.2 [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp)
- Add `#include <QSizePolicy>` and `#include <QToolButton>` (IWYU).
- Replace inline toolbar block inside `MainWindow::setupUi()` (lines 700-746) with a call to `setupToolbar();`.
- Implement `MainWindow::setupToolbar()`:
  - Create `mainToolBar_ = addToolBar(tr("Library"));`, set `setObjectName("libraryToolBar")`, `setMovable(false)`, `setFloatable(false)`, `setIconSize(QSize{16, 16})`, `setToolButtonStyle(Qt::ToolButtonTextBesideIcon)`.
  - Add the 5 primary actions via a small local helper `addPrimary(IconId, label, tooltip, slot)` using `tr(...)` and setting tooltips.
  - Add an expanding empty `QWidget` spacer (`QSizePolicy::Expanding, QSizePolicy::Preferred`) to push menu buttons to the right edge.
  - Add a local helper `makeMenuButton(title, objectName)` creating a `QToolButton` with `setPopupMode(QToolButton::InstantPopup)`, `setToolButtonStyle(Qt::ToolButtonTextOnly)`, and an owned `QMenu*` parented to the button.
  - Populate `mediaMenu_`, `toolsMenu_`, and `syncMenu_` with exact `IconId`s, separators, and signal connections from Section 3.
  - Add the 3 menu buttons via `mainToolBar_->addWidget(...)`.
- Note on `QAction::menuRole()`: explicitly keep `QAction::NoRole` on menu actions so macOS/Qt platform plugins do not silently relocate `Scan Settings...` or `Diagnostics...`.
- Update `MainWindow::retranslateUi()`:
  - Update `mediaMenuBtn_`, `toolsMenuBtn_`, `syncMenuBtn_` labels (`tr("Media")`, `tr("Tools")`, `tr("Sync")`) if non-null.

### 4.3 [ThemeDark.qss](../apps/gui-qt/resources/ThemeDark.qss)
- Add minimal `QToolButton` rule under `QToolBar` for comfortable horizontal padding (`padding: 4px 8px; border-radius: 4px;`), hover highlight (`#262a2f`), and subtle menu-indicator spacing (`QToolButton::menu-indicator { subcontrol-position: right center; }`).

### 4.4 [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp)
- Update `ToolbarAndNavRailIconsAreAllDistinctAndNonNull` (around lines 1206-1274):
  1. Collect non-separator, non-widget `QAction*` from `toolbar` -> assert `toolbarActions.size() == 5`.
  2. Look up `mediaMenu`, `toolsMenu`, `syncMenu` via `win.findChild<QMenu*>(...)` -> assert all 3 are non-null and collect their non-separator actions.
  3. Assert menu action counts: `media == 6`, `tools == 5`, `sync == 4` (total `5 + 6 + 5 + 4 == 20`).
  4. Run the exact same non-null, non-empty, visible-pixel, and pairwise RGBA uniqueness checks across all **7 nav rail items + 20 toolbar/menu actions = 27 unique icons**.
  5. Assert `seenImages.size() == 27`.
- Add a small contract check (or sibling test `ToolbarMenusContainNoOrphanActions`) verifying every menu button uses `QToolButton::InstantPopup` and every action in the 3 menus is enabled/connected (non-null icon, non-empty text).

---

## 5. Verification Steps

1. **Build:** `./scripts/build.sh` -> verify: zero warnings under `-Wall -Wextra -pedantic -Werror`.
2. **Unit & UI tests:** `ctest --test-dir build --output-on-failure` -> verify: full suite passes, including updated `ToolbarAndNavRailIconsAreAllDistinctAndNonNull`.
3. **Static checks:**
   - `python3 scripts/verify_function_lengths.py apps tests`
   - `python3 scripts/verify_type_conversions.py apps tests`
   - `python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict`
4. **Visual check:** Launch `tfm-gui` at `1100x700` and confirm:
   - 5 labelled primary buttons fit cleanly on the left with crisp icons.
   - `Media`, `Tools`, `Sync` dropdowns sit on the right with no clipping or overflow `>>` chevron.
   - Clicking each dropdown opens a grouped menu with icons and working dialogs.
