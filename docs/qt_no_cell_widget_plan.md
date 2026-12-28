# Qt Avoid `setIndexWidget()` / `setCellWidget()` Implementation Plan

Audit and plan to eliminate the remaining `setCellWidget()` calls in `apps/gui-qt/` by replacing persistent per-row child `QWidget`s with on-demand `QStyledItemDelegate` editors.

---

## 1. Current Baseline Audit

- **All large tables & trees are already clean:** zero `setIndexWidget()` or `setCellWidget()` calls exist in `MainWindow`, `movieView_`, `tvShowView_`, `musicView_`, `fileView_`, `mediaFilesView_`, `movieSetTreeView_`, `tvShowTreeView_`, or `duplicateView_`.
- **Only 3 small dialog `QTableWidget` cells remain:**

| Widget | Col | File | Current Child Widget | Replacement Delegate |
| :--- | :-: | :--- | :--- | :--- |
| `deviceTable_` | 2 | [ScanSettingsDialog.cpp](../apps/gui-qt/ScanSettingsDialog.cpp) | `QSpinBox` (`setCellWidget`) | `SpinBoxDelegate` (`createEditor` on demand) |
| `artworkTable_` | 0 | [EntityEditDialog.cpp](../apps/gui-qt/EntityEditDialog.cpp) | `QComboBox` (`setCellWidget`) | `ComboBoxDelegate` (`ArtworkKind` choices) |
| `extIdTable_` | 0 | [EntityEditDialog.cpp](../apps/gui-qt/EntityEditDialog.cpp) | `QComboBox` (`setCellWidget`) | `ComboBoxDelegate` (`ExternalProvider` choices) |

---

## 2. Architecture & Design

### ASCII Diagram

```text
+-----------------------------------------------------------------------+
|               ON-DEMAND DELEGATE EDITOR ARCHITECTURE                  |
|                                                                       |
|  Before: persistent QSpinBox / QComboBox alive in every row cell      |
|  After : plain QTableWidgetItem data + QStyledItemDelegate editor     |
|          spawned only while editing a single cell                     |
|                                                                       |
|  [apps/gui-qt/EditorDelegates.{h,cpp}]                                |
|    • SpinBoxDelegate (min, max)                                       |
|        createEditor()   -> QSpinBox(parent)                           |
|        setEditorData()  -> read Qt::EditRole (int)                    |
|        setModelData()   -> write Qt::EditRole + Qt::DisplayRole       |
|    • ComboBoxDelegate (QVector<ComboChoice{label, value}>)            |
|        createEditor()   -> QComboBox(parent)                          |
|        setEditorData()  -> match Qt::UserRole                         |
|        setModelData()   -> write Qt::DisplayRole + Qt::UserRole       |
|                     │                                                 |
|         ┌───────────┴───────────┐                                     |
|         ▼                       ▼                                     |
|  [ScanSettingsDialog.cpp]  [EntityEditDialog.cpp]                     |
|   deviceTable_ col 2        artworkTable_ col 0 & extIdTable_ col 0   |
+-----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart LR
    ED["EditorDelegates.{h,cpp}"]
    ED --> SD["SpinBoxDelegate"]
    ED --> CD["ComboBoxDelegate"]
    SD --> SS["ScanSettingsDialog::deviceTable_ (col 2)"]
    CD --> EA["EntityEditDialog::artworkTable_ (col 0)"]
    CD --> EE["EntityEditDialog::extIdTable_ (col 0)"]
```

---

## 3. Design Decisions & Safety Invariants

1. **Preserve exact model/dialog round-trip behavior:**
   - `ScanSettingsDialog`: store integer parallel-ops value in `QTableWidgetItem` (`Qt::EditRole` / `Qt::DisplayRole`), clamping to the existing spinbox range in `SpinBoxDelegate`. Update the reader that previously called `qobject_cast<QSpinBox*>(deviceTable_->cellWidget(row, 2))` to read `item->data(Qt::EditRole).toInt()`.
   - `EntityEditDialog`: store display label in `Qt::DisplayRole` and enum integer (`static_cast<int>(kind)` / `static_cast<int>(provider)`) in `Qt::UserRole`. Update the readers that previously called `qobject_cast<QComboBox*>(table->cellWidget(r, 0))` to read `item->data(Qt::UserRole).toInt()`.
2. **Smooth single-click editing:** set `QAbstractItemView::DoubleClicked | QAbstractItemView::SelectedClicked | QAbstractItemView::EditKeyPressed` (or keep default `QAbstractItemView::AllEditTriggers` if desired) so dialogs remain keyboard- and mouse-friendly.
3. **Co-located reusable module:** place `SpinBoxDelegate` and `ComboBoxDelegate` together in `apps/gui-qt/EditorDelegates.{h,cpp}` and register in `apps/gui-qt/CMakeLists.txt`.
4. **Zero raw `new`/`delete`:** allocate delegate instances with `std::make_unique<...>()` and transfer ownership via `.release()` to Qt views; `createEditor()` uses Qt's parent ownership contract (`QStyledItemDelegate` requires returning `QWidget*` parented to `parent`).
5. **Permanent guard:** keep tests checking that `table->cellWidget(r, c) == nullptr` for all populated rows in `EntityEditDialog` and `ScanSettingsDialog` so `setCellWidget()` does not creep back in.
6. **Strict compliance:** `#pragma once`, explicit IWYU includes, `static_cast`, `{}` initialization, `[[nodiscard]]`, and function names `< 30` chars.

---

## 4. Planned File Changes

1. **`apps/gui-qt/EditorDelegates.h` & `apps/gui-qt/EditorDelegates.cpp`** (new, add to `apps/gui-qt/CMakeLists.txt`)
   - `struct ComboChoice final { QString label{}; QVariant value{}; };`
   - `class SpinBoxDelegate final : public QStyledItemDelegate` (`minVal`, `maxVal`, `createEditor`, `setEditorData`, `setModelData`, `updateEditorGeometry`).
   - `class ComboBoxDelegate final : public QStyledItemDelegate` (`std::vector<ComboChoice>`, `createEditor`, `setEditorData`, `setModelData`, `updateEditorGeometry`).
2. **`apps/gui-qt/ScanSettingsDialog.cpp`**
   - Attach `SpinBoxDelegate` to `deviceTable_` column `2`.
   - Replace `setCellWidget(row, 2, spin)` with a `QTableWidgetItem` carrying `Qt::EditRole` / `Qt::DisplayRole`.
   - Update `buildSettings()` (or wherever `deviceTable_` is read) to read `item->data(Qt::EditRole)` instead of `cellWidget()`.
3. **`apps/gui-qt/EntityEditDialog.cpp`**
   - Attach `ComboBoxDelegate` to `artworkTable_` column `0` and `extIdTable_` column `0`.
   - Replace `setCellWidget(r, 0, combo)` with a `QTableWidgetItem` carrying label (`Qt::DisplayRole`) and enum value (`Qt::UserRole`).
   - Update `buildMovie()` / `buildTvShow()` (wherever `artworkTable_` and `extIdTable_` are read) to read `item->data(Qt::UserRole)` instead of `cellWidget()`.
4. **`tests/FileManagerQtTests/TestMainWindow.cpp`**
   - Add `EditorDelegatesReplaceCellWidgetsAndRoundTrip`:
     - Tests `SpinBoxDelegate` create/load/commit/geometry and clamping bounds (`min - 1`, `max + 1`).
     - Tests `ComboBoxDelegate` create/load/commit/geometry and unknown value fallback.
     - Verifies `EntityEditDialog` artwork & external-ID rows round-trip cleanly with `cellWidget(r, 0) == nullptr`.
     - Verifies zero `setCellWidget` / `setIndexWidget` calls remain in `apps/gui-qt/` (`grep` audit).

---

## 5. Rollout Phases (Verifiable Steps)

1. **Step 1 — Add `EditorDelegates.{h,cpp}`** and register in [CMakeLists.txt](../apps/gui-qt/CMakeLists.txt).
   - *verify:* `GuiQtCore` compiles cleanly with 0 warnings.
2. **Step 2 — Migrate `EntityEditDialog`** (`artworkTable_` and `extIdTable_`) off `setCellWidget()`.
   - *verify:* existing `EntityEditDialogRoundTripValidationAndPersistence` test passes unchanged.
3. **Step 3 — Migrate `ScanSettingsDialog`** (`deviceTable_`) off `setCellWidget()`.
   - *verify:* `GuiQtCore` compiles with 0 warnings; zero `setCellWidget` calls remain in `apps/gui-qt/`.
4. **Step 4 — Add edge-case unit tests** in [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp).
   - *verify:* static checks and `TestFileManagerQt` pass with zero regressions.

---

## 6. Verification Commands

```bash
# Confirm zero remaining setCellWidget / setIndexWidget calls
grep -rn "setIndexWidget\|setCellWidget" apps/gui-qt

# Static compliance checks
python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py \
  --files apps/gui-qt/EditorDelegates.h apps/gui-qt/EditorDelegates.cpp apps/gui-qt/ScanSettingsDialog.cpp apps/gui-qt/EntityEditDialog.cpp tests/FileManagerQtTests/TestMainWindow.cpp \
  --strict
python3 scripts/verify_function_lengths.py apps/gui-qt tests/FileManagerQtTests
python3 scripts/verify_type_conversions.py apps/gui-qt tests/FileManagerQtTests
python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict

# Build & targeted Qt tests
cmake --build build --target TestFileManagerQt -j 4
env LD_LIBRARY_PATH=/home/theon/Qt/6.4.2/gcc_64/lib QT_QPA_PLATFORM=offscreen \
  ./build/tests/FileManagerQtTests/TestFileManagerQt \
  --gtest_filter="*EditorDelegates*:*EntityEditDialog*" --gtest_brief=1
```
