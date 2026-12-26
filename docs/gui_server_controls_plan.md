# Implementation Plan: GUI HTTP REST API Server Controls in `ScanSettingsDialog`

> Related docs: [codebase_architecture_review.md](codebase_architecture_review.md), [http_rest_api_plan.md](http_rest_api_plan.md), [http_api_ipv6_plan.md](http_api_ipv6_plan.md)

## 1. Problem Statement

`FileManagerController::{startApiServer, stopApiServer, isApiServerRunning, apiServerPort}()` are already implemented and unit-tested in [FileManagerControllerApi.cpp](../libs/FileManagerQt/FileManagerControllerApi.cpp), but [ScanSettingsDialog.cpp](../apps/gui-qt/ScanSettingsDialog.cpp) / `MainWindow` have no UI controls to enable, configure, or stop the embedded HTTP REST API server.

---

## 2. Target Architecture

### ASCII Diagram: Dedicated `"REST API"` Tab in `ScanSettingsDialog`

```
+-------------------------------------------------------------------------------+
|  ScanSettingsDialog (QTabWidget)                                              |
|    Tab 1: Parallel & Comparison   (unchanged)                                 |
|    Tab 2: Media Grouping          (unchanged)                                 |
|    Tab 3: REST API                (new)                                       |
|      • [ ] Enable HTTP REST API Server  (apiEnabledCheck_)                    |
|      • Bind Host:  [ 127.0.0.1        ] (apiHostEdit_, supports ::1 / [::1])  |
|      • Port:       [ 7878             ] (apiPortSpin_, 0..65535)              |
|      • API Key:    [ **************** ] (apiKeyEdit_, Password echo mode)     |
|      • Status:     Stopped / Running on port <N>  (apiStatusLabel_)           |
|                                                                               |
|  applyAndAccept()                                                             |
|    • enabled == true  -> controller_.startApiServer(cfg, apiKey())            |
|    • enabled == false -> controller_.stopApiServer()                          |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Apply & Toggle Lifecycle

```mermaid
flowchart TD
    UI["ScanSettingsDialog 'REST API' Tab"] --> APPLY["applyAndAccept()"]
    APPLY --> CHK{"apiEnabled()?"}
    CHK -->|Yes| KEY{"apiKey() non-empty?"}
    KEY -->|No| WARN["Keep stopped; update status label"]
    KEY -->|Yes| START["controller_.startApiServer(cfg, apiKey())"]
    CHK -->|No| STOP["controller_.stopApiServer()"]
    START --> STAT["Update apiStatusLabel_"]
    STOP --> STAT
```

---

## 3. Detailed Component Design

### 3.1 [ScanSettingsDialog.h](../apps/gui-qt/ScanSettingsDialog.h)

Add public accessors mirroring the existing `autoWatch*` pattern:

```cpp
[[nodiscard]] bool apiEnabled() const;
[[nodiscard]] QString apiHost() const;
[[nodiscard]] std::uint16_t apiPort() const;
[[nodiscard]] QString apiKey() const;
void setApiOptions(bool enabled, const QString& host, std::uint16_t port, const QString& key);
```

Add private widget pointers:
- `QCheckBox* apiEnabledCheck_{nullptr};`
- `QLineEdit* apiHostEdit_{nullptr};`
- `QSpinBox* apiPortSpin_{nullptr};`
- `QLineEdit* apiKeyEdit_{nullptr};`
- `QLabel* apiStatusLabel_{nullptr};`

### 3.2 [ScanSettingsDialog.cpp](../apps/gui-qt/ScanSettingsDialog.cpp)

- Add a 3rd tab `"REST API"` with a `QGroupBox("HTTP REST API Server")` and `QFormLayout`.
- In constructor, initialize from `controller_.isApiServerRunning()` / `controller_.apiServerPort()` (host default `"127.0.0.1"`, port default `7878`).
- In `applyAndAccept()`:
  - If `apiEnabled()` is `true`: build `tfm::media::HttpServerConfig` (`host`, `port`), call `controller_.startApiServer(cfg, apiKey())`.
  - If `apiEnabled()` is `false`: call `controller_.stopApiServer()`.
  - Refresh `apiStatusLabel_` (`Running on port <N>` / `Stopped` / `Failed (API key required or bind error)`).
- In `resetDefaults()`: call `setApiOptions(false, QStringLiteral("127.0.0.1"), 7878U, QString{})`.

### 3.3 Testing Plan ([TestFileManagerQt.cpp](../tests/FileManagerQtTests/TestFileManagerQt.cpp))

Add `ScanSettingsDialogApiServerControlsAndFailClosed`:
- Defaults: `apiEnabled() == false`, `apiHost() == "127.0.0.1"`, `apiPort() == 7878U`, `apiKey().isEmpty()`.
- Fail-closed: `setApiOptions(true, "127.0.0.1", 0U, "")` + `applyAndAccept()` -> `ctrl.isApiServerRunning() == false`.
- Start: `setApiOptions(true, "127.0.0.1", 0U, "gui-secret")` + `applyAndAccept()` -> `ctrl.isApiServerRunning() == true`, `ctrl.apiServerPort() > 0U`.
- Stop: `setApiOptions(false, "127.0.0.1", 0U, "gui-secret")` + `applyAndAccept()` -> `ctrl.isApiServerRunning() == false`.
- `resetDefaults()` restores `false`, `"127.0.0.1"`, `7878U`, `""`.

---

## 4. Safety & Compliance Invariants

- **Strict Tier 3 -> Tier 2 boundary:** `ScanSettingsDialog` calls only `FileManagerController` (never `HttpApiServer` sockets directly).
- **Fail-closed default:** Disabled by default; empty `apiKey` refuses to start the listener.
- **Password masking:** `apiKeyEdit_->setEchoMode(QLineEdit::Password)`.
- **RAII ownership:** Standard `std::make_unique` -> `release()` Qt parent handoff.

---

## 5. Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `"REST API"` tab and accessors in `ScanSettingsDialog.{h,cpp}` | `GuiQtCore` & `tfm-gui` build with `0` warnings |
| **2** | Add `ScanSettingsDialogApiServerControlsAndFailClosed` in `TestFileManagerQt.cpp` | `ctest -R TestFileManagerQt` passes `100%` |
| **3** | Run static checks (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_relative_paths.py --strict`) | `0` errors, `0` warnings |
| **4** | Mark P2 item done in [codebase_architecture_review.md](codebase_architecture_review.md) | `verify_relative_paths.py --strict` passes |
