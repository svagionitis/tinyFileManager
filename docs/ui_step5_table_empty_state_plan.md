# Step 5 Detailed Plan: Fix Center Table Column Proportions & Add Empty State

Detailed implementation plan for **Step 5** of [ui_simplification_plan.md](ui_simplification_plan.md): make `Path` the stretching primary column on `fileView_` (avoiding `ResizeToContents`) and replace the blank dark rectangle on empty `Files` views with an actionable empty-state prompt.

Related docs:
- [ui_simplification_plan.md](ui_simplification_plan.md)
- [qt_header_resize_mode_plan.md](qt_header_resize_mode_plan.md)

---

## 1. Goals & Non-Goals

**Goals**
- On `fileView_` (`FileTableModel`: `Path`, `Kind`, `Size`, `Modified`), stretch **`Path`** instead of `Modified` so file paths receive the majority of horizontal space.
- Use `QHeaderView::Interactive` with explicit default widths for `Kind` (`72 px`), `Size` (`88 px`), and `Modified` (`140 px`) to preserve the repository's zero-`ResizeToContents` invariant.
- Replace the blank `Files` viewport when empty with a centered, minimal empty-state widget supporting two states:
  1. **No data scanned** (`sourceModel->rowCount() == 0`): `"No sources scanned yet"` + **`Add Data Source...`** button (`openDataSourcesDialog()`).
  2. **Filter hides all rows** (`sourceModel->rowCount() > 0 && proxyModel->rowCount() == 0`): `"No items match the current filter"` + **`Clear Filter`** button (`filterEdit_->clear()`).
- Keep all `centerStack_` indices (`0..6`) and `MainWindow::tableViewForKey("files")` returning `fileView_` completely unchanged.

**Non-Goals**
- Do not change `TaskProgressBarWidget` (Step 6).
- Do not alter `MovieTableModel`, `TvShowTableModel`, `MusicTableModel`, or persisted `TableColumnLayout` schema.
- Do not use `QHeaderView::ResizeToContents` anywhere.

---

## 2. Target Layout & State Flow

### ASCII Diagram (`Files` Page, Index 0)

```
+-----------------------------------------------------------------------------+
| When fileModel->rowCount() == 0:                                            |
|                                                                             |
|                        No sources scanned yet                               |
|                         [Add Data Source...]                                |
|                                                                             |
+-----------------------------------------------------------------------------+
| When fileModel->rowCount() > 0 && fileProxy_.rowCount() == 0:               |
|                                                                             |
|                   No items match the current filter                         |
|                            [Clear Filter]                                   |
|                                                                             |
+-----------------------------------------------------------------------------+
| When fileProxy_.rowCount() > 0:                                             |
| +------------------------------------------+--------+---------+-----------+ |
| | Path (Stretch)                           | Kind   | Size    | Modified  | |
| +------------------------------------------+--------+---------+-----------+ |
| | /movies/Arrival/Arrival.mkv              | Video  | 4.2 GiB | 2026-12.. | |
| +------------------------------------------+--------+---------+-----------+ |
+-----------------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    UPD["updateFileEmptyState()<br/>(modelReset / rowsInserted / rowsRemoved / layoutChanged)"] --> SRC{"fileModel->rowCount() == 0?"}
    SRC -->|Yes| E_NOSRC["Show empty page:<br/>'No sources scanned yet'<br/>+ 'Add Data Source...'"]
    SRC -->|No| PRX{"fileProxy_.rowCount() == 0?"}
    PRX -->|Yes| E_NOFIT["Show empty page:<br/>'No items match the current filter'<br/>+ 'Clear Filter'"]
    PRX -->|No| TBL["Show fileView_<br/>(Path=Stretch, Kind=72, Size=88, Mod=140)"]
```

---

## 3. File-by-File Code Changes

### 3.1 [MainWindow.h](../apps/gui-qt/MainWindow.h)
- Add private helper (`< 30` chars):
  - `void updateFileEmptyState();`
- Add private member pointers (initialized with `{nullptr}`):
  - `QStackedWidget* filePageStack_{nullptr};`
  - `QWidget* fileEmptyPage_{nullptr};`
  - `QLabel* fileEmptyLabel_{nullptr};`
  - `QPushButton* fileEmptyBtn_{nullptr};`

### 3.2 [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp)
- Include `FileTableModel.h` if not already included transitively (IWYU check).
- After `fileView_ = makeTable(&fileProxy_);` and `setupTableMenus(fileView_, ...)`:
  - Configure `fileView_->horizontalHeader()`:
    - `header->setStretchLastSection(false);`
    - `header->setSectionResizeMode(tfm::qt::FileTableModel::kColPath, QHeaderView::Stretch);`
    - `header->setSectionResizeMode(tfm::qt::FileTableModel::kColKind, QHeaderView::Interactive);`
    - `header->setSectionResizeMode(tfm::qt::FileTableModel::kColSize, QHeaderView::Interactive);`
    - `header->setSectionResizeMode(tfm::qt::FileTableModel::kColModified, QHeaderView::Interactive);`
    - `fileView_->setColumnWidth(tfm::qt::FileTableModel::kColKind, 72);`
    - `fileView_->setColumnWidth(tfm::qt::FileTableModel::kColSize, 88);`
    - `fileView_->setColumnWidth(tfm::qt::FileTableModel::kColModified, 140);`
  - Build `filePageStack_` (`objectName = "filePageStack"`) containing:
    - Index 0: `fileView_`
    - Index 1: `fileEmptyPage_` (`objectName = "fileEmptyPage"`) with centered `QVBoxLayout` containing `fileEmptyLabel_` (`"fileEmptyLabel"`) and `fileEmptyBtn_` (`"fileEmptyBtn"`).
  - Add `filePageStack_` to `centerStack_` at index 0 (preserving all other page indices `1..6`).
  - Connect `fileEmptyBtn_::clicked`:
    - If `controller_.fileModel()->rowCount() == 0`: call `openDataSourcesDialog()`.
    - Else: call `setFilterText(QString{});` and clear `filterEdit_` (`filterEdit_->clear()`).
  - Connect `controller_.fileModel()` and `&fileProxy_` signals (`modelReset`, `rowsInserted`, `rowsRemoved`) plus `&fileProxy_::layoutChanged` to `updateFileEmptyState()`.
  - Call `updateFileEmptyState();` at the end of `setupUi()`.
- Implement `MainWindow::updateFileEmptyState()`:
  - Guard `if (filePageStack_ == nullptr || fileEmptyLabel_ == nullptr || fileEmptyBtn_ == nullptr) { return; }`.
  - If `controller_.fileModel()->rowCount() == 0`:
    - `fileEmptyLabel_->setText(tr("No sources scanned yet"));`
    - `fileEmptyBtn_->setText(tr("Add Data Source..."));`
    - `filePageStack_->setCurrentIndex(1);`
  - Else if `fileProxy_.rowCount() == 0`:
    - `fileEmptyLabel_->setText(tr("No items match the current filter"));`
    - `fileEmptyBtn_->setText(tr("Clear Filter"));`
    - `filePageStack_->setCurrentIndex(1);`
  - Else:
    - `filePageStack_->setCurrentIndex(0);`
- Update `MainWindow::retranslateUi()` to call `updateFileEmptyState()` so empty-state strings retranslate live.

### 3.3 [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp)
- **Existing tests:** Zero changes required (`HeaderResizeModesAvoidResizeToContentsAndSampleBound` continues to pass because `fileView_` uses only `Stretch` and `Interactive`).
- **New regression & edge-case tests:**
  1. `FileTableColumnProportionsFavorPathAndAvoidResizeToContents`:
     - Assert `fileView_` header has `stretchLastSection() == false`.
     - Assert `kColPath` is `QHeaderView::Stretch`.
     - Assert `kColKind`, `kColSize`, `kColModified` are `QHeaderView::Interactive` with widths `72`, `88`, `140`.
     - Assert `win.tableViewForKey("files")` still returns the exact same `fileView_`.
  2. `FilePageEmptyStateSwitchesBetweenNoSourcesFilterMissAndRows`:
     - On startup (0 entries), assert `filePageStack->currentIndex() == 1`, label is `"No sources scanned yet"`, button is `"Add Data Source..."`.
     - Seed 1 entry into `ctrl.fileModel()` -> assert `filePageStack->currentIndex() == 0` (table shown).
     - Apply non-matching filter (`win.setFilterText("zzz_no_match")`) -> assert `filePageStack->currentIndex() == 1`, label is `"No items match the current filter"`, button is `"Clear Filter"`.
     - Click `fileEmptyBtn` -> assert filter is cleared and `filePageStack->currentIndex() == 0`.
     - Clear entries -> assert it returns to `"No sources scanned yet"`.

---

## 4. Verification Steps

1. **Build:** `cmake --build build -j$(nproc)` -> verify: zero warnings under `-Wall -Wextra -pedantic -Werror`.
2. **Full test suite:** `ctest --test-dir build --output-on-failure` -> verify: 100% pass (including `HeaderResizeModesAvoidResizeToContentsAndSampleBound` and both new tests).
3. **Static checks:**
   - `python3 scripts/verify_function_lengths.py apps tests`
   - `python3 scripts/verify_type_conversions.py apps tests`
   - `python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files apps/gui-qt/MainWindow.h apps/gui-qt/MainWindow.cpp tests/FileManagerQtTests/TestMainWindow.cpp --strict`
   - `python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict --files docs/ui_step5_table_empty_state_plan.md docs/ui_simplification_plan.md`
4. **Visual check:** Launch `tfm-gui` at `1100x700` with an empty library and verify the centered empty-state prompt, then scan a folder and confirm `Path` stretches cleanly.
