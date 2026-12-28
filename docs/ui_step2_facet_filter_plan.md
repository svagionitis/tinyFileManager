# Step 2 Detailed Plan: Make FacetFilterBar Contextual & Collapsible

Detailed implementation plan for **Step 2** of [ui_simplification_plan.md](ui_simplification_plan.md): show `FacetFilterBar` only on media pages (`Movies`, `TV Shows`) and collapse its 16+ inline controls behind a compact `Filters` toggle row with an active-filter count badge.

Related docs:
- [ui_simplification_plan.md](ui_simplification_plan.md)
- [faceted_filtering_plan.md](faceted_filtering_plan.md)
- [extended_facet_filters_plan.md](extended_facet_filters_plan.md)

---

## 1. Goals & Non-Goals

**Goals**
- Show `facetBar_` **only** on `Movies` (page index `1`) and `TV Shows` (page index `2`). Hide it on `Files` (0), `Music` (3), `Sync Conflicts` (4), `Duplicates` (5), and `Storage Map` (6).
- Replace the always-visible 16-control strip with:
  - **Compact summary row (always visible on Movies / TV Shows):** checkable `Filters` toggle button (displays active count when `> 0`, e.g. `Filters (2)`), `Clear` button (visible only when active count `> 0`), and `Showing X / Y` match counter.
  - **Collapsible drawer (`drawerRow_`, hidden by default):** existing primary facets (`No NFO`, `No Art`, `No Subs`, `No Trailer`, `Duplicates`, `Watched`, `Res`, `Codec`, `From`, `To`), preset controls (`Presets...`, `Save...`, `Del`), and `More` toggle controlling `extendedRow_` (`Genre`, `Tag`, `Cert`, `Studio`, `Media`, `Source`, `Set`).
- Preserve **all** existing public APIs, signals, debounce behavior, and preset auto-expand contracts (`applyCriteria()`, `clearFilters()`, `setExtendedVisible()`, `isExtendedVisible()`, `flushCriteria()`, `hasPendingEmit()`).
- Fix the subtle bug where `MainWindow::applyFacetFilter()` updates `Showing X / Y` with Movie counts while viewing non-media pages.

**Non-Goals**
- Do not modify Tier 1 `MediaFilter` or Tier 2 `MediaFilterProxyModel`.
- Do not alter saved preset format (`ui_prefs.json`) or `MediaFilterCriteria`.
- Do not touch toolbar menus, nav rail, inspector, empty state, or status bar (Steps 1, 3-6).

---

## 2. Target Layout

### ASCII Diagram

```
+-----------------------------------------------------------------------------+
| [Files page (0), Music (3), Sync (4), Duplicates (5), Storage Map (6)]      |
|   -> FacetFilterBar hidden (zero vertical space consumed)                   |
+-----------------------------------------------------------------------------+

+-----------------------------------------------------------------------------+
| [Movies (1) / TV Shows (2) - Default Collapsed State]                       |
|   [Filters v]                                                Showing 42 / 42|
+-----------------------------------------------------------------------------+

+-----------------------------------------------------------------------------+
| [Movies (1) / TV Shows (2) - Active Filters, Drawer Collapsed]              |
|   [Filters (2) v] [Clear]                                    Showing 7 / 42 |
+-----------------------------------------------------------------------------+

+-----------------------------------------------------------------------------+
| [Movies (1) / TV Shows (2) - Drawer Expanded (+ More toggled)]              |
|   [Filters (2) ^] [Clear]                                    Showing 7 / 42 |
|   [ ] No NFO [ ] No Art [ ] No Subs [ ] No Trailer [ ] Duplicates           |
|   [Watched v] [Res v] [Codec v] [From: Any] [To: Any] [More v]              |
|   [Presets... v] [Save...] [Del]                                            |
|   [Genre v] [Tag v] [Cert v] [Studio v] [Media v] [Source v] [Set v]        |
+-----------------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    PAGE["MainWindow::selectPage(index)"] --> ISMEDIA{"index == 1 (Movies)<br/>or index == 2 (TV Shows)?"}
    ISMEDIA -->|No| HIDE["facetBar_->setVisible(false)"]
    ISMEDIA -->|Yes| SHOW["facetBar_->setVisible(true)<br/>syncFacetOptions() + applyFacetFilter()"]

    SHOW --> ROW0["Summary Row (Always visible on media pages)<br/>[Filters (N)] [Clear (if N>0)] Showing X / Y"]
    ROW0 -->|"filtersBtn_ toggled"| DRAWER["drawerRow_ (Default: hidden)<br/>Row 1: checkboxes, combos, year spins, presets, More"]
    DRAWER -->|"moreBtn_ toggled"| EXT["extendedRow_ (Default: hidden)<br/>Row 2: Genre, Tag, Cert, Studio, Media, Source, Set"]
```

---

## 3. Active Filter Count Rules

Add a private helper `int countActiveFacets(const tfm::media::MediaFilterCriteria& c) noexcept` in `FacetFilterBar.cpp` (pure, zero heap allocation, checks every UI-bound facet):

| Field | Counted when |
| :--- | :--- |
| `hasNfo` | `== TriFilter::OnlyNo` |
| `hasArtwork` | `== TriFilter::OnlyNo` |
| `hasSubtitles` | `== TriFilter::OnlyNo` |
| `hasTrailer` | `== TriFilter::OnlyNo` |
| `isDuplicate` | `== TriFilter::OnlyYes` |
| `watched` | `!= TriFilter::Any` |
| `resolution` | `!= ResolutionFilter::Any` |
| `videoCodec` | `!empty()` |
| `minYear` | `> 0U` |
| `maxYear` | `> 0U` |
| `genre` | `!empty()` |
| `tag` | `!empty()` |
| `certification` | `!empty()` |
| `studio` | `!empty()` |
| `mediaSource` | `!= MediaSource::Unknown` |
| `dataSourceId` | `!= 0U` |
| `hasMovieSet` or `movieSet` | `hasMovieSet != TriFilter::Any \|\| !movieSet.empty()` |

Summary row badge update (`updateSummaryControls()`):
- `n == 0`: `filtersBtn_->setText(tr("Filters"))`, `clearBtn_->setVisible(false)`.
- `n > 0`: `filtersBtn_->setText(tr("Filters (%1)").arg(n))`, `clearBtn_->setVisible(true)`.

Note: `textQuery` is owned by `MainWindow::filterEdit_` (not `FacetFilterBar`), so it is intentionally excluded from `n`.

---

## 4. File-by-File Code Changes

### 4.1 [FacetFilterBar.h](../apps/gui-qt/FacetFilterBar.h)
- Add public methods (all `< 30` chars, `[[nodiscard]]` on getters):
  - `void setDrawerVisible(bool visible);`
  - `[[nodiscard]] bool isDrawerVisible() const noexcept;`
  - `[[nodiscard]] int activeFilterCount() const;`
- Add private helper:
  - `void updateSummaryControls();`
- Add private member pointers (initialized with `{nullptr}`):
  - `QPushButton* filtersBtn_{nullptr};`
  - `QWidget* drawerRow_{nullptr};`
- Assign object names for deterministic testing and QSS styling:
  - `filtersBtn_` -> `"facetFiltersBtn"`
  - `clearBtn_` -> `"facetClearBtn"`
  - `drawerRow_` -> `"facetDrawerRow"`
  - `extendedRow_` -> `"facetExtendedRow"`
  - `countLabel_` -> `"facetCountLabel"`

### 4.2 [FacetFilterBar.cpp](../apps/gui-qt/FacetFilterBar.cpp)
- Reorganize constructor layout into 3 vertical bands inside `outer`:
  1. `summaryLayout` (`QHBoxLayout`, always visible): `filtersBtn_` (checkable, default `false`), `clearBtn_` (default hidden), stretch, `countLabel_`.
  2. `drawerRow_` (`QWidget`, default `setVisible(false)`):
     - Row 1a: `missingNfoCheck_`, `missingArtCheck_`, `missingSubsCheck_`, `missingTrailerCheck_`, `duplicatesCheck_`, stretch.
     - Row 1b: `watchedCombo_`, `resCombo_`, `codecCombo_`, `minYearSpin_`, `maxYearSpin_`, `moreBtn_`, `presetCombo_`, `savePresetBtn_`, `delPresetBtn_`, stretch.
  3. `extendedRow_` (`QWidget`, default `setVisible(false)`, parented inside `drawerRow_` or directly under `outer` — parent under `drawerRow_` so hiding the drawer hides both rows together cleanly!).
- Wire `filtersBtn_::toggled` -> `drawerRow_->setVisible(checked)`.
- In `setExtendedVisible(bool visible)`:
  - If `visible` is `true`, also ensure `setDrawerVisible(true)`?
  - **Careful contract check:** Existing test [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp#L438-L444) calls:
    ```cpp
    bar->setExtendedVisible(false);
    EXPECT_FALSE(bar->isExtendedVisible());
    bar->applyCriteria(extLoaded);
    EXPECT_TRUE(bar->isExtendedVisible());
    ```
  - Calling `extendedRow_->isVisibleTo(this)` returns `false` when an ancestor (`drawerRow_`) is hidden!
  - Therefore, inside `applyCriteria()`: when `hasExtended` is `true`, call `setDrawerVisible(true);` and `setExtendedVisible(true);`. And inside `setExtendedVisible(true)`, if `drawerRow_` is hidden, call `setDrawerVisible(true)` so `isExtendedVisible()` stays consistent with `setExtendedVisible(true)`.
- Call `updateSummaryControls()`:
  - Inside `emitCurrent()` (immediately on user change, before debounce timer fires, so badge updates feel instant).
  - Inside `applyCriteria()` (after `updating_ = false`).
  - Inside `flushCriteria()`.
  - At end of constructor.
- **Note on `clearFilters()`:** Calls `applyCriteria(MediaFilterCriteria{})`, which resets every control, updates badge to `Filters` / hides `Clear`, and leaves `drawerRow_` in its current open/closed state (does not abruptly snap shut under the user).

### 4.3 [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp)
- Define a small local helper `isMediaPage(int index) noexcept { return index == 1 || index == 2; }`.
- In `setupUi()`: initialize `facetBar_->setVisible(false);` before `navRail_->setCurrentRow(0);` (since page 0 is `Files`).
- In `MainWindow::selectPage(int index)`:
  - Update `if (facetBar_ != nullptr) { facetBar_->setVisible(isMediaPage(index)); }`.
  - Call `syncFacetOptions()` and `applyFacetFilter()` only when `isMediaPage(index)` is true.
- In `MainWindow::applyFacetFilter()`:
  - Keep updating `movieProxy_.setCriteria(crit)` and `tvShowProxy_.setCriteria(crit)` so switching back to `Movies`/`TV Shows` preserves active filters.
  - Only call `facetBar_->updateMatchCount(...)` when `isMediaPage(currentPage())` is true (prevents misleading Movie counts on `Files`).

### 4.4 Existing Test Impact & New Tests ([TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp))
- **Existing tests (zero weakening):**
  - `bar->applyCriteria(extLoaded)` auto-expand test (`TestMainWindow.cpp:438-444`) continues to pass unchanged because `applyCriteria()` opens both `drawerRow_` and `extendedRow_` when extended facets are present.
  - Debounce coalescing test (`TestMainWindow.cpp:1849-1872`) continues to pass unchanged because `bar.findChildren<QCheckBox*>()` finds all checkboxes regardless of drawer visibility, and `emitTimer_` behavior is untouched.
- **New regression & edge-case tests to add:**
  1. `FacetFilterBarContextualVisibilityByPage`:
     - Verify `facetFilterBar()->isHidden()` on pages `0` (`Files`), `3` (`Music`), `4` (`Sync Conflicts`), `5` (`Duplicates`), `6` (`Storage Map`).
     - Verify `!facetFilterBar()->isHidden()` on pages `1` (`Movies`) and `2` (`TV Shows`).
     - Verify `drawerRow_` and `extendedRow_` are collapsed by default on initial switch to `Movies`.
  2. `FacetFilterBarDrawerToggleBadgeAndClear`:
     - Verify `filtersBtn_` reads `"Filters"` and `clearBtn_` is hidden when `activeFilterCount() == 0`.
     - Toggle `filtersBtn_` on/off and assert `isDrawerVisible()` tracks it.
     - Activate 3 facets (e.g. `hasNfo`, `resolution`, `genre`) -> verify `activeFilterCount() == 3`, `filtersBtn_` reads `"Filters (3)"`, and `clearBtn_` is visible.
     - Click `clearBtn_` -> verify `activeFilterCount() == 0`, `filtersBtn_` reads `"Filters"`, `clearBtn_` is hidden, and drawer open state is preserved.
     - Verify `setExtendedVisible(true)` also opens `drawerRow_` so `isExtendedVisible() == true`.
     - Verify `hasMovieSet != Any` and `movieSet != ""` together count as 1 active facet (not double-counted).

---

## 5. Verification Steps

1. **Build:** `cmake --build build -j$(nproc)` -> verify: zero warnings under `-Wall -Wextra -pedantic -Werror`.
2. **Full test suite:** `ctest --test-dir build --output-on-failure` -> verify: 100% pass, including existing preset/debounce tests and new contextual/collapsible tests.
3. **Static checks:**
   - `python3 scripts/verify_function_lengths.py apps tests`
   - `python3 scripts/verify_type_conversions.py apps tests`
   - `python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files apps/gui-qt/FacetFilterBar.h apps/gui-qt/FacetFilterBar.cpp apps/gui-qt/MainWindow.cpp tests/FileManagerQtTests/TestMainWindow.cpp --strict`
   - `python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict --files docs/ui_step2_facet_filter_plan.md docs/ui_simplification_plan.md docs/faceted_filtering_plan.md docs/extended_facet_filters_plan.md`
4. **Visual check:** Launch `tfm-gui` at `1100x700` and confirm:
   - `Files`, `Music`, `Sync Conflicts`, `Duplicates`, `Storage Map` show no facet bar.
   - `Movies` and `TV Shows` show only `[Filters]   Showing X / Y` by default.
   - Expanding `Filters` reveals Row 1 + presets cleanly with no horizontal overflow; expanding `More` reveals Row 2 cleanly.
