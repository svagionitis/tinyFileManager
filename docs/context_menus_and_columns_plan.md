# Right-Click Context Menus & Column Customization — Detailed Implementation Plan

> Parent gap analysis: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | Roadmap: [future_features.md](future_features.md)

## 1. Goal & Scope

Close the **Right-Click Context Menus & Column Customization** gap in Section 2.8 of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) by delivering:

1. **Table Row Right-Click Context Menus** across `Files`, `Movies`, `TV Shows`, and `Music` views in `tfm-gui` (`MainWindow`), exposing context-sensitive actions matching the selected entity kind.
2. **Column Show / Hide / Reorder / Width Persistence** via movable `QHeaderView` sections and a header right-click column-chooser menu (with "Reset Columns to Default") backed by JSON persistence (`ui_prefs.json`).
3. **Saved Filter Presets** in `FacetFilterBar` backed by portable `MediaFilter` DSL expressions persisted in `ui_prefs.json` (shareable across `tfm-gui`, `tfm-tui`, and `tfm-cli`).

---

## 2. Architecture & Data Flow

```
+---------------------------------------------------------------------------------+
|            CONTEXT MENUS, COLUMN CUSTOMIZATION & FILTER PRESETS                 |
|                                                                                 |
|  [Tier 3: apps/gui-qt]                                                          |
|   MainWindow                                                                    |
|     |-- Table Rows (CustomContextMenu)  -> Context-sensitive QMenu per tab      |
|     |-- QHeaderView (Movable + Menu)    -> Column show/hide/reorder/reset       |
|     +-- FacetFilterBar                  -> Preset selector + Save / Delete      |
|                 │                                                               |
|                 ▼                                                               |
|  [Tier 2: libs/FileManagerQt]                                                   |
|   FileManagerController                                                         |
|     |-- tableLayout() / saveTableLayout() / resetTableLayout()                  |
|     +-- filterPresets() / saveFilterPreset() / deleteFilterPreset()             |
|                 │                                                               |
|                 ▼                                                               |
|  [Tier 1: libs/MediaCore (Pure C++17, Zero Qt)]                                 |
|   UiViewPrefs.{h,cpp}  (TableColumnLayout, SavedFilterPreset, ui_prefs.json)    |
|   MediaFilter          (parseQueryExpr() <-> formatCriteriaQuery() round-trip)  |
+---------------------------------------------------------------------------------+
```

```mermaid
flowchart TD
    subgraph Tier3["Tier 3: apps/gui-qt"]
        MW["MainWindow<br/>(Row Context Menus + Header Menus)"]
        FB["FacetFilterBar<br/>(Saved Filter Presets)"]
    end

    subgraph Tier2["Tier 2: libs/FileManagerQt"]
        CTRL["FileManagerController"]
    end

    subgraph Tier1["Tier 1: libs/MediaCore (Zero Qt)"]
        UIP["UiViewPrefs<br/>(ui_prefs.json)"]
        MF["MediaFilter<br/>(DSL Parse / Format)"]
    end

    MW --> CTRL
    FB --> CTRL
    CTRL --> UIP
    UIP --> MF
```

---

## 3. Detailed Component Design

### 3.1 Tier 1 — `libs/MediaCore/UiViewPrefs.{h,cpp}` (Pure C++17, Zero Qt)

- **`struct TableColumnLayout final`:**
  - `std::string tableKey{};` (`"files"`, `"movies"`, `"tvshows"`, `"music"`)
  - `std::vector<std::uint16_t> visualOrder{};` (logical column indices in visual order)
  - `std::vector<std::uint16_t> hiddenColumns{};` (hidden logical column indices)
  - `std::vector<std::uint16_t> columnWidths{};` (pixel widths indexed by logical column; `0` = default)
  - `std::uint16_t sortColumn{0U};`
  - `bool sortDescending{false};`
  - `[[nodiscard]] bool isHidden(std::uint16_t logicalCol) const noexcept;` (zero-heap)
  - `void normalize(std::uint16_t columnCount);` — clamps/drops out-of-range indices, deduplicates `visualOrder`/`hiddenColumns`, and guarantees at least 1 visible column (never allows hiding all columns).
- **`struct SavedFilterPreset final`:**
  - `std::string name{};` (trimmed, bounded `1..64` chars)
  - `std::string queryExpr{};` (canonical `MediaFilter` DSL string, e.g. `"missing:nfo res:4k watched:no"`)
- **`struct UiViewPrefs final`:**
  - Limits: `kCurrentVersion = 1U`, `kMaxPrefsBytes = 256 KiB`, `kMaxTables = 16U`, `kMaxColumns = 64U`, `kMaxPresets = 64U`.
  - `std::vector<TableColumnLayout> tables{};`
  - `std::vector<SavedFilterPreset> filterPresets{};`
  - `[[nodiscard]] const TableColumnLayout* findTable(std::string_view key) const noexcept;`
  - `void upsertTable(TableColumnLayout layout);`
  - `bool resetTable(std::string_view key);`
  - `[[nodiscard]] const SavedFilterPreset* findPreset(std::string_view name) const noexcept;`
  - `[[nodiscard]] bool upsertPreset(std::string name, std::string queryExpr);`
  - `[[nodiscard]] bool removePreset(std::string_view name);`
  - `[[nodiscard]] static std::string formatCriteriaQuery(const MediaFilterCriteria& crit);`
  - `[[nodiscard]] static std::string toJson(const UiViewPrefs& prefs);`
  - `[[nodiscard]] static bool fromJson(std::string_view jsonText, UiViewPrefs& outPrefs);`
  - `[[nodiscard]] static tfm::file::FileError load(const tfm::file::IFileSystem& fs, std::string_view path, UiViewPrefs& outPrefs);`
  - `[[nodiscard]] static tfm::file::FileError save(tfm::file::IFileSystem& fs, std::string_view path, const UiViewPrefs& prefs);`

### 3.2 Tier 2 — `libs/FileManagerQt/FileManagerController.{h,cpp}`

- Owns `tfm::media::UiViewPrefs uiPrefs_{}` loaded from `<dataDir>/ui_prefs.json` on `setDataDir()` (missing or corrupt file falls back cleanly to defaults without failing startup).
- **APIs:**
  - `[[nodiscard]] const tfm::media::UiViewPrefs& uiPrefs() const noexcept;`
  - `[[nodiscard]] const tfm::media::TableColumnLayout* tableLayout(const QString& key) const noexcept;`
  - `void saveTableLayout(const tfm::media::TableColumnLayout& layout);`
  - `void resetTableLayout(const QString& key);`
  - `[[nodiscard]] QStringList filterPresetNames() const;`
  - `[[nodiscard]] bool saveFilterPreset(const QString& name, const tfm::media::MediaFilterCriteria& criteria);`
  - `[[nodiscard]] bool loadFilterPreset(const QString& name, tfm::media::MediaFilterCriteria& outCriteria) const;`
  - `[[nodiscard]] bool deleteFilterPreset(const QString& name);`
- **Signals:**
  - `void uiPrefsChanged();`

### 3.3 Tier 3 — `apps/gui-qt/MainWindow.{h,cpp}` & `FacetFilterBar.{h,cpp}`

- **Row Right-Click Context Menus (`MainWindow`):**
  - Enable `Qt::CustomContextMenu` on `fileView_`, `movieView_`, `tvShowView_`, and `musicView_`.
  - Factor menu construction into `std::unique_ptr<QMenu> buildRowContextMenu(int page)` so unit tests can inspect exact action lists offscreen without blocking on `QMenu::exec()`:
    - **Movies (`page == 1`):** `Scrape & Match...`, `Artwork & Trailers...`, `Subtitles...`, `Bulk Edit...`, `Rename Preview...`, `NFO Tools...`, separator, `Re-probe Media`, `Detect Aspect`, `Grab Still`, separator, `Export Catalog...`.
    - **TV Shows (`page == 2`):** `Scrape & Match...`, `Artwork & Trailers...`, `Bulk Edit...`, `Export Catalog...`.
    - **Music (`page == 3`):** `Scrape & Match...`, `Bulk Edit...`, `Re-probe Media`, `Export Catalog...`.
    - **Files (`page == 0`):** `Scan All Sources`, `Export Catalog...`.
- **Column Show/Hide/Reorder Persistence (`MainWindow`):**
  - Enable `horizontalHeader()->setSectionsMovable(true)` and `Qt::CustomContextMenu` on all 4 table headers.
  - `std::unique_ptr<QMenu> buildHeaderMenu(QTableView* view, const QString& tableKey)`:
    - Adds one checkable `QAction` per logical column; toggling hides/shows that column (disabling uncheck when only 1 column remains visible) and persists via `saveTableLayout()`.
    - Adds separator + `Reset Columns to Default` calling `resetTableLayout(tableKey)` and restoring visual order and visibility.
  - Connect `QHeaderView::sectionMoved` and `QHeaderView::sectionResized` to persist layout automatically; apply persisted layout via `applyTableLayout(view, key)` on startup and when `dataDir` reloads.
- **Saved Filter Presets (`FacetFilterBar`):**
  - Add `QComboBox* presetCombo_` (`Presets...` + saved names), `QPushButton* savePresetBtn_`, `QPushButton* delPresetBtn_`.
  - Add `void applyCriteria(const tfm::media::MediaFilterCriteria& crit)` to restore checkboxes, combos, and year spinboxes cleanly without signal storms (`blockSignals`).
  - Add `void setPresetNames(const QStringList& names)` and signals `savePresetRequested(const QString& name, const tfm::media::MediaFilterCriteria& crit)`, `loadPresetRequested(const QString& name)`, `deletePresetRequested(const QString& name)`.

---

## 4. Safety, Compliance & Verification Plan

- **Zero-Qt Tier 1:** `UiViewPrefs` lives in `libs/MediaCore` with zero Qt headers; corrupt JSON falls back cleanly to defaults.
- **MISRA C++:2023 / SEI CERT C++:** Strict IWYU (`<cstdint>`/`<cstddef>`, `std::` qualification), explicit `static_cast`, zero `std::regex`, zero-heap `TableColumnLayout::isHidden() noexcept`, function names `< 30` chars, `{}` on all `if` statements, no raw `new`/`delete`.
- **Edge-Case Unit Tests:**
  - `tests/MediaCoreTests/TestUiViewPrefs.cpp`:
    - `TableColumnLayout::normalize()` out-of-range column indices, duplicate visual order, never hides last remaining visible column, zero-heap `isHidden()`.
    - `SavedFilterPreset` upsert/overwrite/remove/cap (`kMaxPresets`), `formatCriteriaQuery()` <-> `MediaFilter::parseQueryExpr()` round-trip across all facets.
    - `UiViewPrefs` JSON round-trip, corrupt JSON rejection, missing file returns default `Ok`, oversized payload rejected.
  - `tests/FileManagerQtTests/TestFileManagerQt.cpp`:
    - `MainWindow` row context menu action verification per page (`Files`, `Movies`, `TV Shows`, `Music`).
    - Header column show/hide/reorder persistence across `MainWindow` / `FileManagerController` reload + "at least 1 visible column" guard + reset to defaults.
    - `FacetFilterBar` `applyCriteria()` + save/load/delete preset round-trip through `FileManagerController`.
  - Full `ctest --test-dir build -C RelWithDebInfo --output-on-failure` + all 4 static compliance scripts.
