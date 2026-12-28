# Qt Coalesce Updates & Debounce Filter Plan

Plan to debounce keystroke filtering in [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) and coalesce rapid facet changes in [FacetFilterBar.cpp](../apps/gui-qt/FacetFilterBar.cpp) (~150 ms single-shot `QTimer`) so typing or rapid clicks trigger one `invalidateFilter()` pass instead of stalling on every event.

---

## 1. Current Baseline & Gaps

- **Un-debounced text filter:** `filterEdit_->textChanged` connects directly to `MainWindow::setFilterText()`, running `fileProxy_.setFilterFixedString()`, `musicProxy_.setFilterFixedString()`, and `applyFacetFilter()` on every keystroke.
- **Un-coalesced facet updates:** `FacetFilterBar::emitCurrent()` emits `criteriaChanged` immediately on every spinbox keystroke, checkbox toggle, or dropdown change.
- **Preserved synchronous API:** programmatic `MainWindow::setFilterText(text)` and `FacetFilterBar::applyCriteria()` must remain synchronous so presets and existing tests stay deterministic.

---

## 2. Architecture & Design

### ASCII Diagram

```text
+-----------------------------------------------------------------------+
|                DEBOUNCE & UPDATE COALESCING ARCHITECTURE              |
|                                                                       |
|  [ThemePalette.h]                                                     |
|    • kFilterDebounceMs = 150 ms                                       |
|                                                                       |
|  [MainWindow.{h,cpp}]                                                 |
|    • filterEdit_::textChanged  -> restart filterDebounceTimer_ (150ms)|
|    • timer::timeout            -> apply pending filter text once      |
|    • setFilterText(text)       -> cancel timer & apply synchronously  |
|                                                                       |
|  [FacetFilterBar.{h,cpp}]                                             |
|    • Interactive facet changes -> restart emitTimer_ (150 ms)         |
|    • timer::timeout            -> emit criteriaChanged once           |
|    • applyCriteria()/flush()   -> cancel timer & emit synchronously   |
+-----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart LR
    KEY["User types in filterEdit_"] --> T1["filterDebounceTimer_ (150 ms single-shot)"]
    T1 -->|timeout| APPLY["applyFilterText() -> proxies invalidateFilter() once"]
    PROG["Programmatic setFilterText()"] --> CANCEL1["Stop timer"] --> APPLY

    FACET["Rapid facet toggles / year spin"] --> T2["emitTimer_ (150 ms single-shot)"]
    T2 -->|timeout| EMIT["emit criteriaChanged() once"]
    PRESET["applyCriteria() / clearFilters()"] --> CANCEL2["Stop timer"] --> EMIT
```

---

## 3. Design Decisions & Safety Invariants

1. **Preserve direct/programmatic call semantics:**
   - Calling `MainWindow::setFilterText(text)` directly stops `filterDebounceTimer_` and applies the filter immediately (keeps existing tests green).
   - Calling `FacetFilterBar::applyCriteria()` or `clearFilters()` stops `emitTimer_` and emits `criteriaChanged` immediately (keeps presets and Clear button instant).
2. **Coalesce interactive bursts:**
   - Typing `"matrix"` quickly (6 keystrokes within 150 ms) triggers **1** `invalidateFilter()` pass instead of 6.
   - Toggling multiple facet controls within 150 ms emits **1** `criteriaChanged` signal instead of N.
3. **Expose lightweight flush & state hooks:**
   - `FacetFilterBar::flushCriteria()` cancels `emitTimer_` and emits immediately if pending.
   - `[[nodiscard]] bool hasPendingEmit() const noexcept` lets unit tests verify coalescing deterministically without flaky sleeps.
4. **Zero raw `new`/`delete`, strict IWYU, function length `< 30` chars.**

---

## 4. Planned File Changes

1. **`apps/gui-qt/ThemePalette.h`**
   - Add `inline constexpr int kFilterDebounceMs{150};`.
2. **`apps/gui-qt/MainWindow.h` & `apps/gui-qt/MainWindow.cpp`**
   - Add `QTimer* filterDebounceTimer_{nullptr};` (parented to `this`, `setSingleShot(true)`, `setInterval(kFilterDebounceMs)`).
   - Connect `filterEdit_->textChanged` to restart `filterDebounceTimer_`.
   - Connect `filterDebounceTimer_->timeout` to apply `filterEdit_->text()`.
   - Stop `filterDebounceTimer_` inside `setFilterText()` before applying synchronously.
3. **`apps/gui-qt/FacetFilterBar.h` & `apps/gui-qt/FacetFilterBar.cpp`**
   - Add `QTimer* emitTimer_{nullptr};` (`setSingleShot(true)`, `setInterval(kFilterDebounceMs)`).
   - Update `emitCurrent()` to restart `emitTimer_` for interactive edits.
   - Add `void flushCriteria();` and `[[nodiscard]] bool hasPendingEmit() const noexcept;`.
   - Call `emitTimer_->stop()` + immediate `emit criteriaChanged(currentCriteria())` in `applyCriteria()` and `clearFilters()`.
4. **`tests/FileManagerQtTests/TestMainWindow.cpp`**
   - Add `FilterDebounceAndFacetCoalescingBatchUpdates`:
     - Emits 5 rapid `filterEdit_->textChanged` signals -> verifies proxy filter is unchanged until timer fires, then applies the final text once.
     - Calls `MainWindow::setFilterText()` directly -> cancels pending timer and applies synchronously.
     - Toggles multiple `FacetFilterBar` checkboxes rapidly -> verifies `criteriaChanged` count stays `0` while pending (`hasPendingEmit() == true`), then emits exactly `1` signal after timeout.
     - Verifies `applyCriteria()` / `clearFilters()` cancel any pending timer and emit synchronously.

---

## 5. Rollout Phases (Verifiable Steps)

1. **Step 1 — Add `kFilterDebounceMs{150}`** in [ThemePalette.h](../apps/gui-qt/ThemePalette.h).
   - *verify:* `GuiQtCore` builds cleanly.
2. **Step 2 — Add debounce timer in `MainWindow` and coalescing timer in `FacetFilterBar`**.
   - *verify:* `GuiQtCore` builds with 0 warnings.
3. **Step 3 — Add edge-case unit tests** in [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp).
   - *verify:* static checks and `TestFileManagerQt` pass with zero regressions.

---

## 6. Verification Commands

```bash
# Static compliance checks
python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py \
  --files apps/gui-qt/ThemePalette.h apps/gui-qt/FacetFilterBar.h apps/gui-qt/FacetFilterBar.cpp apps/gui-qt/MainWindow.h apps/gui-qt/MainWindow.cpp tests/FileManagerQtTests/TestMainWindow.cpp \
  --strict
python3 scripts/verify_function_lengths.py apps/gui-qt tests/FileManagerQtTests
python3 scripts/verify_type_conversions.py apps/gui-qt tests/FileManagerQtTests
python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict

# Build & targeted Qt tests
cmake --build build --target TestFileManagerQt -j 4
env LD_LIBRARY_PATH=/home/theon/Qt/6.4.2/gcc_64/lib QT_QPA_PLATFORM=offscreen \
  ./build/tests/FileManagerQtTests/TestFileManagerQt \
  --gtest_filter="*FilterDebounce*:*ContextMenusColumnCustomization*" --gtest_brief=1
```
