# Step 6 Detailed Plan: Hide Idle Progress Bar in Status Bar

Detailed implementation plan for **Step 6** of [ui_simplification_plan.md](ui_simplification_plan.md): hide the `0%` `QProgressBar` inside `TaskProgressBarWidget` when no background jobs are running, keeping the clickable `Jobs: Idle` label intact.

Related docs:
- [ui_simplification_plan.md](ui_simplification_plan.md)
- [multi_source_and_task_bar_plan.md](multi_source_and_task_bar_plan.md)

---

## 1. Goals & Non-Goals

**Goals**
- Hide `bar_` (`QProgressBar`) on startup and whenever `remainingCount <= 0` so the status bar shows only `Jobs: Idle`.
- Show `bar_` immediately whenever `remainingCount > 0`, preserving determinate (`0..100` + `%p%`) and indeterminate (`aggregatePercent < 0` -> range `0, 0`) behavior.
- Keep `TaskProgressBarWidget` clickable at all times so users can still open `TaskPopupDialog` while idle.
- Add a lightweight read-only check or explicit object name (`"taskProgressBar"`) so unit tests verify visibility without peeking into private members.

**Non-Goals**
- Do not change `TaskPopupDialog`, `TaskListModel`, `TaskTracker`, or `MainWindow` wiring.
- Do not hide the entire `TaskProgressBarWidget` (only its child `QProgressBar`).

---

## 2. Target Behavior & State Flow

### ASCII Diagram

```
+-----------------------------------------------------------------------------+
| Idle (remainingCount <= 0):                                                 |
|   Ready                                                          Jobs: Idle |
+-----------------------------------------------------------------------------+

+-----------------------------------------------------------------------------+
| Active determinate (remainingCount > 0, aggregatePercent in [0, 100]):      |
|   Ready                        Scan /movies [12/48]  [=====>        ] 25%   |
+-----------------------------------------------------------------------------+

+-----------------------------------------------------------------------------+
| Active indeterminate (remainingCount > 0, aggregatePercent < 0):            |
|   Ready                        Probing metadata...   [   <===>      ]       |
+-----------------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    INIT["Constructor"] --> IDLE["label = 'Jobs: Idle'<br/>bar_->setVisible(false)"]
    UPD["updateStatus(remaining, pct, headline)"] --> CHK{"remaining <= 0?"}
    CHK -->|Yes| IDLE_R["label = 'Jobs: Idle'<br/>bar_->setRange(0, 100); bar_->setValue(0)<br/>bar_->setVisible(false)"]
    CHK -->|No| ACT["bar_->setVisible(true)<br/>update headline & pct/indeterminate"]
```

---

## 3. File-by-File Code Changes

### 3.1 [TaskProgressBarWidget.cpp](../apps/gui-qt/TaskProgressBarWidget.cpp)
- In constructor:
  - Set `bar_->setObjectName(QStringLiteral("taskProgressBar"));`
  - Call `bar_->setVisible(false);`
- In `updateStatus(int remainingCount, int aggregatePercent, const QString& headline)`:
  - When `remainingCount <= 0`:
    - Existing reset (`label_`, tooltip, `bar_->setRange(0, 100)`, `bar_->setValue(0)`).
    - Add `bar_->setVisible(false);`
  - When `remainingCount > 0`:
    - Add `bar_->setVisible(true);`
    - Existing headline truncation, tooltip, and determinate/indeterminate range logic stay unchanged.

### 3.2 [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp)
- **Existing tests:** Zero changes required (`MainWindowSwitchesPagesAndFiltersOffscreen` continues to pass unchanged).
- **New regression & edge-case test:** `TaskProgressBarHidesWhenIdleAndHandlesTransitions`
  1. Construct `TaskProgressBarWidget barWidget{}` and locate child `QProgressBar*` (`"taskProgressBar"`).
  2. Startup idle: assert `labelText() == "Jobs: Idle"` and `bar->isHidden()`.
  3. Determinate active (`updateStatus(1, 40, "Hashing")`): assert `!bar->isHidden()`, `bar->value() == 40`, `bar->minimum() == 0`, `bar->maximum() == 100`.
  4. Indeterminate active (`updateStatus(2, -1, "Probing")`): assert `!bar->isHidden()`, `bar->minimum() == 0`, `bar->maximum() == 0`.
  5. Clamped/edge idle (`updateStatus(0, 100, "Done")` and `updateStatus(-3, 50, "Negative")`): assert `bar->isHidden()`, `bar->value() == 0`, `labelText() == "Jobs: Idle"`.
  6. Long headline truncation (`remainingCount = 1`, `headline.size() > 64`): assert `!bar->isHidden()` and `labelText()` contains `"..."`.

---

## 4. Verification Steps

1. **Build:** `cmake --build build -j$(nproc)` -> verify: zero warnings under `-Wall -Wextra -pedantic -Werror`.
2. **Full test suite:** `ctest --test-dir build --output-on-failure` -> verify: 100% pass across all 449 tests (final sign-off for Steps 1-6).
3. **Static checks:**
   - `python3 scripts/verify_function_lengths.py apps tests`
   - `python3 scripts/verify_type_conversions.py apps tests`
   - `python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files apps/gui-qt/TaskProgressBarWidget.cpp tests/FileManagerQtTests/TestMainWindow.cpp --strict`
   - `python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict --files docs/ui_step6_idle_progress_plan.md docs/ui_simplification_plan.md docs/multi_source_and_task_bar_plan.md`
4. **Visual check:** Launch `tfm-gui` and verify the status bar displays `Jobs: Idle` cleanly with no `0%` bar, and shows the bar during active scans.
