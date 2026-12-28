# Qt Subtle Micro-Feedback Implementation Plan

Plan to introduce lightweight, opt-out-safe `QPropertyAnimation` transitions in `apps/gui-qt/` for occasional UI state changes (recovery banner show/hide, transient toast notifications, and inspector tab switches) without risking focus steals, layout thrashing, or flaky headless tests.

---

## 1. Current Baseline & Gaps

- **Zero animations exist in `apps/gui-qt/`:** no `QPropertyAnimation` or `QGraphicsOpacityEffect` usage is present.
- **Recovery banner pops abruptly:** `recoveryBanner_->setVisible(pending)` in [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) toggles visibility instantaneously on startup detection and dismissal.
- **Inspector tab switches are abrupt:** `inspectorTabs_` (`QTabWidget`) snaps between `Media Files`, `Details`, `Raw NFO`, and `Traffic`.
- **No transient toast helper:** non-blocking feedback currently relies solely on `statusBar()->showMessage(...)`.

---

## 2. Architecture & Design

### ASCII Diagram

```text
+-----------------------------------------------------------------------+
|                    SUBTLE MICRO-FEEDBACK ARCHITECTURE                 |
|                                                                       |
|  [ThemePalette.h]                                                     |
|    • kBannerFadeMs = 160 ms                                           |
|    • kTabFadeMs    = 120 ms                                           |
|    • kToastFadeMs  = 180 ms                                           |
|    • kToastHoldMs  = 2400 ms                                          |
|                     │                                                 |
|                     ▼                                                 |
|  [apps/gui-qt/UiMotion.{h,cpp}]                                       |
|    • setMotionEnabled(bool) / motionEnabled()                         |
|    • animateReveal(widget, visible, durationMs)                       |
|      - Cancels any prior animation on widget (no flicker/race)        |
|      - Shows immediately & fades 0 -> 1 on show                       |
|      - Fades 1 -> 0 then hides on hide                                |
|    • animateTabFade(page, durationMs)                                 |
|      - Subtle 0.72 -> 1.0 fade on currentChanged                      |
|    • showToast(parent, message, holdMs)                               |
|      - Non-modal QLabel overlay, fade in -> QTimer hold -> fade out   |
|                     │                                                 |
|         ┌───────────┼───────────┐                                     |
|         ▼           ▼           ▼                                     |
|  [recoveryBanner_] [inspectorTabs_] [Transient Toast]                 |
|   show / dismiss    currentChanged   status/action feedback           |
+-----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart LR
    TP["ThemePalette.h (Duration Tokens)"] --> UM["UiMotion.{h,cpp}"]
    UM --> RB["MainWindow: recoveryBanner_ (animateReveal)"]
    UM --> IT["MainWindow: inspectorTabs_ (animateTabFade)"]
    UM --> TT["MainWindow: Toast overlay (showToast)"]
```

---

## 3. Design Decisions & Safety Invariants

1. **Respect reduced-motion & headless determinism:**
   - `motionEnabled()` defaults to `true`, checks `QApplication::isEffectEnabled(Qt::UI_General)` (when `qApp != nullptr`), and supports explicit override via `setMotionEnabled(bool)`.
   - When disabled (or when target widget is `nullptr`), `animateReveal()` sets visibility synchronously and `animateTabFade()` is a clean no-op.
2. **Synchronous visibility contract on show:**
   - `animateReveal(widget, true)` calls `widget->setVisible(true)` **before** starting the `0.0 -> 1.0` fade. Existing tests checking `recoveryBanner()->isVisible()` immediately after `refreshRecoveryBanner()` continue to pass without waiting for timers.
3. **In-flight animation cancellation:**
   - Track active `QPropertyAnimation*` as a child property or `QPointer` per widget. Starting a new reveal/fade stops and deletes any in-flight animation on that widget before starting the next, preventing opacity jumps or stale `finished` lambdas hiding a newly shown banner.
4. **Scoped opacity effect ownership:**
   - Attach `QGraphicsOpacityEffect` to the target widget only when missing, with the widget as Qt parent (`std::make_unique` + `.release()`). Never replace an unrelated custom graphics effect if one is already set.
5. **Non-blocking toast placement:**
   - Anchor toast inside the parent's bottom-right corner using `WA_TransparentForMouseEvents` and `WA_ShowWithoutActivating` so it never steals focus or blocks clicks.
   - Delete toast via `deleteLater()` after fade-out completes (guarded by `QPointer`).
6. **Sparing use:** apply animations **only** to occasional transitions (`recoveryBanner_`, `inspectorTabs_`, transient toast). Never animate table/tree row scrolling, delegate painting, or high-frequency progress updates.
7. **Strict compliance:** `#pragma once`, co-located `.h`/`.cpp` under `apps/gui-qt/`, explicit IWYU includes, `{}` initialization, `[[nodiscard]]`, and function names `< 30` chars.

---

## 4. Planned File Changes

1. **`apps/gui-qt/ThemePalette.h`**
   - Add duration tokens:
     - `inline constexpr int kBannerFadeMs{160};`
     - `inline constexpr int kTabFadeMs{120};`
     - `inline constexpr int kToastFadeMs{180};`
     - `inline constexpr int kToastHoldMs{2400};`
2. **`apps/gui-qt/UiMotion.h` & `apps/gui-qt/UiMotion.cpp`** (new files, add to `apps/gui-qt/CMakeLists.txt`)
   - `void setMotionEnabled(bool enabled) noexcept;`
   - `[[nodiscard]] bool motionEnabled() noexcept;`
   - `void animateReveal(QWidget* widget, bool visible, int durationMs = kBannerFadeMs);`
   - `void animateTabFade(QWidget* page, int durationMs = kTabFadeMs);`
   - `void showToast(QWidget* parent, const QString& message, int holdMs = kToastHoldMs);`
3. **`apps/gui-qt/MainWindow.cpp`**
   - Replace `recoveryBanner_->setVisible(false)` in the Dismiss handler and `recoveryBanner_->setVisible(pending)` in `refreshRecoveryBanner()` with `animateReveal(recoveryBanner_, ...)`.
   - Connect `inspectorTabs_->currentChanged` to `animateTabFade(inspectorTabs_->widget(index))`.
4. **`tests/FileManagerQtTests/TestMainWindow.cpp`**
   - Add `UiMotionHandlesNullDisabledRapidToggleAndTabFade`:
     - Verifies `nullptr` guards for `animateReveal`, `animateTabFade`, and `showToast`.
     - Verifies `setMotionEnabled(false)` applies visibility immediately with no running animation.
     - Verifies `animateReveal(widget, true)` makes `widget->isVisible()` immediately `true`.
     - Verifies rapid `true -> false -> true` toggles leave widget visible (stale fade-out must not hide it).
     - Verifies `animateTabFade` handles switching tabs cleanly without crashing.
     - Verifies `showToast` creates a non-focus-stealing overlay (`WA_TransparentForMouseEvents`, `WA_ShowWithoutActivating`).
     - Restores `setMotionEnabled(true)` at test exit.

---

## 5. Rollout Phases (Verifiable Steps)

1. **Step 1 — Add motion duration tokens** in [ThemePalette.h](../apps/gui-qt/ThemePalette.h).
   - *verify:* `GuiQtCore` builds cleanly.
2. **Step 2 — Add `UiMotion.{h,cpp}`** and register in [CMakeLists.txt](../apps/gui-qt/CMakeLists.txt).
   - *verify:* static checks pass and `GuiQtCore` builds with 0 warnings.
3. **Step 3 — Wire `recoveryBanner_` and `inspectorTabs_`** in [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp).
   - *verify:* existing `StartupRecoveryBannerDiagnosticsAndTempSweep` test passes unchanged.
4. **Step 4 — Add edge-case unit tests** in [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp).
   - *verify:* `TestFileManagerQt` passes with zero regressions.

---

## 6. Verification Commands

```bash
# Static compliance checks
python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py \
  --files apps/gui-qt/ThemePalette.h apps/gui-qt/UiMotion.h apps/gui-qt/UiMotion.cpp apps/gui-qt/MainWindow.cpp tests/FileManagerQtTests/TestMainWindow.cpp \
  --strict
python3 scripts/verify_function_lengths.py apps/gui-qt tests/FileManagerQtTests
python3 scripts/verify_type_conversions.py apps/gui-qt tests/FileManagerQtTests
python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict

# Build & targeted Qt tests
cmake --build build --target TestFileManagerQt -j 4
env LD_LIBRARY_PATH=/home/theon/Qt/6.4.2/gcc_64/lib QT_QPA_PLATFORM=offscreen \
  ./build/tests/FileManagerQtTests/TestFileManagerQt \
  --gtest_filter="*UiMotion*:*StartupRecoveryBanner*" --gtest_brief=1
```
