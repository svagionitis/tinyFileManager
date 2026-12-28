# Detailed Plan: Empty States (Movies/TV/Music) & Contextual Filter Bar

Detailed implementation plan for items **#3 (Empty States for Movies, TV Shows, and Music)** and **#4 (Contextual `filterEdit_` Visibility & Placeholder)** of [ui_followup_optimizations_plan.md](ui_followup_optimizations_plan.md).

Related docs:
- [ui_followup_optimizations_plan.md](ui_followup_optimizations_plan.md)
- [ui_step5_table_empty_state_plan.md](ui_step5_table_empty_state_plan.md)

---

## 1. Goals & Non-Goals

**Goals**
- Replace the blank dark rectangles on **Movies** (1), **TV Shows** (2), and **Music** (3) with the same clean two-state empty prompt already used on **Files** (0):
  1. Source model empty (`source->rowCount() == 0`): `"No sources scanned yet"` + **`Add Data Source...`** (`openDataSourcesDialog()`).
  2. Source non-empty, proxy empty (`proxy->rowCount() == 0`): `"No items match the current filter"` + **`Clear Filter`** (clears `filterEdit_` and, on Movies/TV, also clears `facetBar_->clearFilters()`).
- Reuse a single private struct/helper (`EmptyStateSlot` + `setupEmptyState()` / `updateEmptyState()`) for all 4 catalog pages (`Files`, `Movies`, `TV Shows`, `Music`) — eliminating duplication with Step 5's `filePageStack_` code.
- Show `filterEdit_` **only** on filterable catalog pages (`0..3`); hide it on `Sync Conflicts` (4), `Duplicates` (5), and `Storage Map` (6).
- Update `filterEdit_` placeholder text per active page:
  - `0`: `Filter files... (Ctrl+F)`
  - `1`: `Filter movies... (Ctrl+F)`
  - `2`: `Filter TV shows... (Ctrl+F)`
  - `3`: `Filter music... (Ctrl+F)`
- Keep `Sets View` (Movies) and `Tree View` (TV Shows) toggles working cleanly by toggling the page's inner `QStackedWidget` rather than the raw `QTableView`.
- Preserve all `centerStack_` indices (`0..6`) and `MainWindow::tableViewForKey(...)` return pointers.

**Non-Goals**
- Do not change `mediaFilesView_` column sizing (item #5) or `Movies`/`TV`/`Music` default column widths (item #6).
- Do not persist window/splitter state (item #7).
- Do not touch Tier 1 Core or Tier 2 `FileManagerQt`.

---

## 2. Architecture & State Flow

### ASCII Diagram

```
+-----------------------------------------------------------------------------+
|  MainWindow::selectPage(index)                                              |
|    index in [0..3] -> filterEdit_ visible + page-specific placeholder       |
|    index in [4..6] -> filterEdit_ hidden                                    |
+-----------------------------------------------------------------------------+
|  EmptyStateSlot (4 instances: Files, Movies, TV Shows, Music)               |
|    stack: QStackedWidget [0: QTableView | 1: emptyPage (label + button)]    |
|                                                                             |
|    source->rowCount() == 0 -> "No sources scanned yet" + [Add Data Source]  |
|    proxy->rowCount()  == 0 -> "No items match..."      + [Clear Filter]     |
|    otherwise               -> show QTableView (index 0)                     |
+-----------------------------------------------------------------------------+
|  Movies Sets View toggle  -> movieSlot_.stack->setVisible(!useSets)         |
|  TV Tree View toggle      -> tvSlot_.stack->setVisible(!useTree)            |
+-----------------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    SEL["MainWindow::selectPage(index)"] --> FLT{"index in [0..3]?"}
    FLT -->|Yes| SHOW_F["filterEdit_->setVisible(true)<br/>page-specific placeholder"]
    FLT -->|No| HIDE_F["filterEdit_->setVisible(false)"]

    SIG["source / proxy model signals<br/>(modelReset / rowsInserted / rowsRemoved / layoutChanged)"] --> UPD["updateEmptyState(slot)"]
    UPD --> SRC{"source->rowCount() == 0?"}
    SRC -->|Yes| E1["stack index 1:<br/>'No sources scanned yet'<br/>+ 'Add Data Source...'"]
    SRC -->|No| PRX{"proxy->rowCount() == 0?"}
    PRX -->|Yes| E2["stack index 1:<br/>'No items match the current filter'<br/>+ 'Clear Filter'"]
    PRX -->|No| TBL["stack index 0: QTableView"]
```

---

## 3. File-by-File Code Changes

### 3.1 [MainWindow.h](../apps/gui-qt/MainWindow.h)
- Add a small private struct `EmptyStateSlot`:
  ```cpp
  struct EmptyStateSlot final {
      QStackedWidget* stack{nullptr};
      QLabel* label{nullptr};
      QPushButton* button{nullptr};
      QAbstractItemModel* source{nullptr};
      QAbstractItemModel* proxy{nullptr};
      bool hasFacets{false};
  };
  ```
- Forward-declare `class QAbstractItemModel;` if not already declared/included.
- Replace `filePageStack_`, `fileEmptyPage_`, `fileEmptyLabel_`, `fileEmptyBtn_` and `updateFileEmptyState()` with:
  - `EmptyStateSlot fileSlot_{};`
  - `EmptyStateSlot movieSlot_{};`
  - `EmptyStateSlot tvSlot_{};`
  - `EmptyStateSlot musicSlot_{};`
  - `void setupEmptyState(EmptyStateSlot& slot, QTableView* view, QAbstractItemModel* source, QAbstractItemModel* proxy, const QString& prefix, bool hasFacets, QWidget* parent);` -> wait, keep parameter count tidy and name `< 30` chars (`setupEmptyState` is 15 chars, `updateEmptyState` is 16 chars, `updateFilterChrome` is 18 chars).
  - `void updateEmptyState(EmptyStateSlot& slot);`
  - `void updateFilterChrome(int page);`

### 3.2 [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp)
- In `setupEmptyState(...)`:
  - Assign deterministic object names using `prefix` (`"file"`, `"movie"`, `"tv"`, `"music"`):
    - `stack`: `<prefix>PageStack` (keeps `"filePageStack"`, adds `"moviePageStack"`, `"tvPageStack"`, `"musicPageStack"` — zero breakage for Step 5 tests!)
    - `emptyPage`: `<prefix>EmptyPage`
    - `label`: `<prefix>EmptyLabel`
    - `button`: `<prefix>EmptyBtn`
  - Wire `button::clicked`:
    - If `source->rowCount() == 0`: call `openDataSourcesDialog()`.
    - Else: clear `filterEdit_`, call `setFilterText(QString{})`, and if `slot.hasFacets && facetBar_ != nullptr`: call `facetBar_->clearFilters()`.
  - Connect `source` (`modelReset`, `rowsInserted`, `rowsRemoved`) and `proxy` (`modelReset`, `rowsInserted`, `rowsRemoved`, `layoutChanged`) to `updateEmptyState(slot)`.
  - Call `updateEmptyState(slot)`.
- Mount the 4 slots:
  - Page 0 (`Files`): `centerStack_->addWidget(fileSlot_.stack);` (`hasFacets = false`)
  - Page 1 (`Movies`): `movieLayout->addWidget(movieSlot_.stack, 1);` (`hasFacets = true`); update `setsToggleBtn` lambda to toggle **`movieSlot_.stack->setVisible(!useSets)`**.
  - Page 2 (`TV Shows`): `tvLayout->addWidget(tvSlot_.stack, 1);` (`hasFacets = true`); update `treeToggle` lambda to toggle **`tvSlot_.stack->setVisible(!useTree)`**.
  - Page 3 (`Music`): `centerStack_->addWidget(musicSlot_.stack);` (`hasFacets = false`).
- Implement `updateFilterChrome(int page)`:
  - Show `filterEdit_` when `page >= 0 && page <= 3`; hide otherwise.
  - Set placeholder per page (`Filter files... (Ctrl+F)`, `Filter movies... (Ctrl+F)`, `Filter TV shows... (Ctrl+F)`, `Filter music... (Ctrl+F)`).
- Call `updateFilterChrome(index)` inside `MainWindow::selectPage(int index)`.
- Call `updateFilterChrome(currentPage())` and `updateEmptyState(...)` for all 4 slots inside `MainWindow::retranslateUi()`.
- **Important edge case on `Clear Filter` for Movies/TV:** Clearing `facetBar_->clearFilters()` fires `criteriaChanged` which calls `applyFacetFilter()`, updating both the proxy and match count cleanly in sync.

### 3.3 [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp)
- **Existing tests:** `FilePageEmptyStateSwitchesBetweenNoSourcesFilterMissAndRows` stays **unchanged and passing** because `"filePageStack"`, `"fileEmptyLabel"`, and `"fileEmptyBtn"` object names and strings are preserved identically.
- **New regression & edge-case tests:**
  1. `CatalogEmptyStatesCoverMoviesTvShowsAndMusic`:
     - Verify `moviePageStack`, `tvPageStack`, and `musicPageStack` all start on index 1 (`"No sources scanned yet"` + `"Add Data Source..."`).
     - Seed 1 Movie, 1 TV Show, and 1 Song -> verify all 3 switch to index 0 (table visible).
     - Apply non-matching filter `"zzz_no_match"` -> verify all 3 switch to index 1 (`"No items match the current filter"` + `"Clear Filter"`).
     - Click `movieEmptyBtn` -> verify filter clears and all 3 return to index 0.
     - Verify Movie `facetBar_` filter miss (e.g. `hasNfo = OnlyNo` when movie has NFO or `resolution = Uhd4K` with no video streams) triggers `"Clear Filter"` and clicking it clears the facet filter too!
     - Clear models -> verify all 3 return to `"No sources scanned yet"`.
  2. `FilterEditVisibilityAndPlaceholderTrackActivePage`:
     - Assert `filterEdit` is visible on pages `0..3` with distinct page-specific placeholders containing `(Ctrl+F)`.
     - Assert `filterEdit->isHidden()` on pages `4` (`Sync Conflicts`), `5` (`Duplicates`), and `6` (`Storage Map`).
     - Switch back to page `1` -> assert `filterEdit` is visible again with `"Filter movies... (Ctrl+F)"`.
  3. `MoviesSetsToggleAndTvTreeToggleRespectPageStacks`:
     - Seed 1 Movie and 1 TV Show; switch to `Movies`, toggle `Sets View` ON then OFF -> assert `movieSlot.stack` hides while `movieSetTreeView` shows, and vice versa.
     - Same for `TV Shows` `Tree View`.

---

## 4. Verification Steps

1. **Build:** `cmake --build build -j$(nproc)` -> verify: zero warnings under `-Wall -Wextra -pedantic -Werror`.
2. **Full test suite:** `ctest --test-dir build --output-on-failure` -> verify: 100% pass.
3. **Static checks:**
   - `python3 scripts/verify_function_lengths.py apps tests`
   - `python3 scripts/verify_type_conversions.py apps tests`
   - `python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files apps/gui-qt/MainWindow.h apps/gui-qt/MainWindow.cpp tests/FileManagerQtTests/TestMainWindow.cpp --strict`
   - `python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict --files docs/ui_followup_empty_filter_plan.md docs/ui_followup_optimizations_plan.md`
4. **Manual spot check:** Verify `Movies`, `TV Shows`, and `Music` show the empty-state prompt, `Sets View` / `Tree View` still toggle properly, and `filterEdit_` hides on `Sync Conflicts` / `Duplicates` / `Storage Map`.
