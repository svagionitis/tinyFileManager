# Implementation Plan: TUI Keybindings for Movie Sets & HTTP API Server

> Related docs: [codebase_architecture_review.md](codebase_architecture_review.md), [http_rest_api_plan.md](http_rest_api_plan.md), [movie_sets_module_plan.md](movie_sets_module_plan.md)

## 1. Problem Statement

`TuiActions::listMovieSets()`, `TuiActions::startApiServer()`, and `TuiActions::stopApiServer()` are already implemented and unit-tested in [TuiActions.h](../apps/tui/TuiActions.h), but have no interactive hotkey bindings in [TuiState.cpp](../apps/tui/TuiState.cpp) / [TuiApp.cpp](../apps/tui/TuiApp.cpp).

---

## 2. Keybinding Design (Zero Collisions)

| Key | Check Order | Action | Modal / State |
| :-: | :--- | :--- | :--- |
| **`M`** | Exact `ev.ch == 'M'` (before `low == 'm'` on Duplicates) | `TuiPendingAction::ListMovieSets` | Opens `TuiModalKind::MovieSets`, calls `TuiActions::listMovieSets()` |
| **`S`** | Exact `ev.ch == 'S'` (before `low == 's'` ScrapePicker) | `TuiPendingAction::ToggleApiServer` | Calls `TuiActions::stopApiServer()` if running, else `startApiServer()` (fail-closed when `apiKey` is empty) |

### ASCII Diagram: TUI Dispatch Flow

```
+-------------------------------------------------------------------------------+
|  TuiController::handleKey(state, ev)                                          |
|    • 'M' -> modal = MovieSets, pendingAction = ListMovieSets                  |
|    • 'S' -> pendingAction = ToggleApiServer                                   |
|         │                                                                     |
|         ▼                                                                     |
|  TuiApp::executeParityAction(action)                                          |
|    • ListMovieSets   -> TuiActions::listMovieSets(state_, actionCtx_)         |
|    • ToggleApiServer -> running ? stopApiServer() : startApiServer(cfg, key)  |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Key Event to Tier 1 Action

```mermaid
flowchart TD
    KEY["KeyEvent"] --> CHK_M{"ev.ch == 'M'?"}
    CHK_M -->|Yes| M["modal = MovieSets<br/>pendingAction = ListMovieSets"]
    CHK_M -->|No| CHK_S{"ev.ch == 'S'?"}
    CHK_S -->|Yes| S["pendingAction = ToggleApiServer"]
    CHK_S -->|No| REST["Existing keymap ('m','s',...)"]
    M --> APP_M["TuiActions::listMovieSets()"]
    S --> APP_S{"apiServer running?"}
    APP_S -->|Yes| STOP["TuiActions::stopApiServer()"]
    APP_S -->|No| START["TuiActions::startApiServer(cfg, key)"]
```

---

## 3. Detailed Component Changes

1. **[TuiTypes.h](../apps/tui/TuiTypes.h):**
   - Add `MovieSets` to `TuiModalKind`.
   - Add `ListMovieSets` and `ToggleApiServer` to `TuiPendingAction`.
   - Add lightweight API config fields to `TuiState`:
     - `std::string apiHost{"127.0.0.1"};`
     - `std::uint16_t apiPort{7878U};`
     - `std::string apiKey{};`
     - `bool apiServerActive{false};`
2. **[TuiState.cpp](../apps/tui/TuiState.cpp):**
   - Handle `ev.ch == 'M'` before `low == 'm'`: sets `modal = TuiModalKind::MovieSets`, `modalIdx = 0U`, `modalLines = {"Loading movie sets..."}`, `pendingAction = TuiPendingAction::ListMovieSets`.
   - Handle `ev.ch == 'S'` before `low == 's'`: sets `pendingAction = TuiPendingAction::ToggleApiServer`.
   - Add `MovieSets` modal navigation (Up/Down/Esc/Enter closes cleanly) in `handleModalKey()`.
3. **[TuiApp.cpp](../apps/tui/TuiApp.cpp):**
   - Route `ListMovieSets` and `ToggleApiServer` inside `executePendingAction()` -> `executeParityAction()`.
   - In `ToggleApiServer`: if `actionCtx_.apiServer && actionCtx_.apiServer->isRunning()`, call `TuiActions::stopApiServer()` and set `state_.apiServerActive = false`; otherwise build `HttpServerConfig{state_.apiHost, state_.apiPort}` and call `TuiActions::startApiServer(state_, actionCtx_, cfg, state_.apiKey)`, setting `state_.apiServerActive` from the return value.
4. **Tests (`tests/CliTuiTests/TestTuiParity.cpp`):**
   - Pressing `'M'` opens `MovieSets` modal and sets `ListMovieSets` (does not conflict with `'m'` on Duplicates).
   - Pressing `'S'` sets `ToggleApiServer` (does not conflict with `'s'` ScrapePicker).
   - Esc closes `MovieSets` modal cleanly.
   - `TuiApp` executes `ListMovieSets` against a populated workspace and toggles `apiServerActive` fail-closed on empty `apiKey` vs active on valid `apiKey` (ephemeral port `0`).

---

## 4. Safety & Compliance Invariants

- **Zero Qt in `apps/tui`.**
- **Fail-closed API server:** Empty `apiKey` never starts a listener; `state_.apiServerActive` stays `false`.
- **No keybinding regressions:** Exact-case checks preserve `'m'` (media dup scan) and `'s'` (scrape picker).
- **Strict `<cstdint>`/`<cstddef>` IWYU** and function names `< 30` chars.

---

## 5. Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Update `TuiTypes.h`, `TuiState.cpp`, `TuiApp.cpp` | `TuiCore` builds cleanly with `0` warnings |
| **2** | Add hotkey + modal + fail-closed toggle tests in `TestTuiParity.cpp` | `TestCliTui` passes `100%` |
| **3** | Run static checks (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_relative_paths.py --strict`) | `0` errors, `0` warnings |
| **4** | Mark P2 item done in [codebase_architecture_review.md](codebase_architecture_review.md) | `verify_relative_paths.py --strict` passes |
