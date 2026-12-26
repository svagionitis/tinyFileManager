# Implementation Plan: Fix `CliApp::runServe()` Signal-Wait Loop (Bug #1)

> Related docs: [codebase_architecture_review.md](codebase_architecture_review.md) | [http_rest_api_plan.md](http_rest_api_plan.md)

## 1. Problem Statement

In [CliApp.cpp](../apps/cli/CliApp.cpp#L2218-L2224), `CliApp::runServe()` calls `server.start()`, prints `Listening on http://<host>:<port>`, and **immediately executes `server.stop(); return CliExitCode::Ok;`**.

As a result, `tfm-cli serve` exits in milliseconds without ever serving HTTP requests. It also needs a clean, testable stop seam so unit tests can terminate the loop deterministically without sending real OS signals.

---

## 2. Target Architecture

### ASCII Diagram: Async-Signal-Safe Wait & Clean Shutdown

```
+-------------------------------------------------------------------------------+
|  CliApp::runServe(req, stopFlag)                                              |
|                                                                               |
|   1) Validate apiKey (fail closed -> UsageError)                              |
|   2) Install RAII SigGuard for SIGINT & SIGTERM (restores prior handlers)     |
|        -> handler sets `volatile std::sig_atomic_t gServeStop = 1;` ONLY      |
|   3) server.start() (if false -> restore signals & return RuntimeError)       |
|   4) Print "Listening on http://<host>:<boundPort>\n" & flush out_            |
|   5) Wait loop:                                                               |
|        while (gServeStop == 0 && !externalStop) {                             |
|          std::this_thread::sleep_for(50ms);                                   |
|        }                                                                      |
|   6) server.stop() -> joins accept thread cleanly                             |
|   7) SigGuard dtor restores previous SIGINT/SIGTERM handlers                  |
|   8) Print "HTTP API stopped\n" & return CliExitCode::Ok                      |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Lifecycle Flow

```mermaid
flowchart TD
    START["tfm-cli serve"] --> KEY{"apiKey non-empty?"}
    KEY -->|No| E2["UsageError (2)"]
    KEY -->|Yes| SIG["Install RAII SigGuard (SIGINT/SIGTERM)"]
    SIG --> BIND{"server.start()"}
    BIND -->|No| E1["RuntimeError (1)"]
    BIND -->|Yes| LOOP["Sleep 50ms until signal or cancel"]
    LOOP --> STOP["server.stop() (join accept thread)"]
    STOP --> RESTORE["Restore prior signal handlers"]
    RESTORE --> OK["CliExitCode::Ok (0)"]
```

---

## 3. Detailed Component Design

### 3.1 Async-Signal-Safe Flag & RAII Guard (`apps/cli/CliApp.cpp`)

Per C++17 `[support.signal]` and **SEI CERT SIG30-C**, a signal handler must only assign to `volatile std::sig_atomic_t` (no heap allocation, no `std::mutex`, no `std::ostream`, no `std::condition_variable`):

```cpp
namespace {

volatile std::sig_atomic_t gServeStop{0};

void onServeSignal(int) noexcept {
    gServeStop = 1;
}

class ServeSigGuard final {
public:
    ServeSigGuard() noexcept
        : prevInt_{std::signal(SIGINT, onServeSignal)}
        , prevTerm_{std::signal(SIGTERM, onServeSignal)} {
        gServeStop = 0;
    }

    ~ServeSigGuard() noexcept {
        static_cast<void>(std::signal(SIGINT, prevInt_));
        static_cast<void>(std::signal(SIGTERM, prevTerm_));
    }

    ServeSigGuard(const ServeSigGuard&) = delete;
    ServeSigGuard& operator=(const ServeSigGuard&) = delete;

private:
    using SigFn = void (*)(int);
    SigFn prevInt_{SIG_DFL};
    SigFn prevTerm_{SIG_DFL};
};

} // namespace
```

### 3.2 `runServe()` Wait Loop (`apps/cli/CliApp.cpp`)

- Flush `out_` immediately after printing `Listening on http://<host>:<port>\n` so Docker/automation scripts waiting on stdout observe readiness right away.
- Poll `gServeStop == 0` with `std::this_thread::sleep_for(std::chrono::milliseconds{50})` (zero CPU spin, <= 50 ms shutdown latency).
- Support an optional `std::atomic<bool>* stopToken` parameter (or `setServeStopFlag()` helper on `CliApp`) so `TestCliApp` can verify:
  1. `runServe()` actually **stays alive** serving live HTTP requests (`GET /api/v1/health` -> `200 OK`) while running.
  2. Setting the stop flag cleanly unblocks the loop, calls `server.stop()`, restores signal handlers, and returns `CliExitCode::Ok`.
- Also allow `req.apiPort == 0` in `CliParser` only? No — keep CLI `--port` strictly in `1..65535` (safe for users), and let unit tests verify `runServe()` on a real port or an ephemeral internal helper. Better yet, expose a small helper `waitServeLoop(std::atomic<bool>* externalStop)` or test with a `CancelToken` hook via `runServeUntil(req, cancel)` so we don't weaken CLI `--port` validation!

---

## 4. Safety & Compliance Invariants

- **SEI CERT SIG30-C:** Signal handler touches only `volatile std::sig_atomic_t`.
- **RAII handler restoration:** `ServeSigGuard` restores prior `SIGINT`/`SIGTERM` handlers on every exit path (including `server.start()` failure).
- **Zero Qt in `apps/cli`.**
- **Strict `<cstdint>`/`<csignal>`/`<chrono>`/`<thread>` IWYU, `{}` on all `if`, function names `< 30` chars.**
- **Existing `CliParser` `--port` validation (`1..65535`) remains unchanged.**

---

## 5. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `gServeStop`, `onServeSignal`, and RAII `ServeSigGuard` in `apps/cli/CliApp.cpp` | Compiles cleanly with 0 warnings |
| **2** | Replace immediate `server.stop()` in `CliApp::runServe()` with `while` wait loop + `out_.flush()` (using optional `CancelToken` seam for deterministic tests) | `tfm-cli` builds cleanly with 0 warnings |
| **3** | Add unit tests in `tests/CliTuiTests/TestCliApp.cpp` | Missing `apiKey` -> `UsageError`; `runServe()` stays running until canceled, serves `GET /api/v1/health` `200`, and exits `Ok` cleanly |
| **4** | Mark Bug #1 *Fixed* in [codebase_architecture_review.md](codebase_architecture_review.md) | `TestCliTui` + static checks + `verify_relative_paths.py --strict` pass |

---

## 6. Edge-Case & Fault-Injection Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestCliApp.cpp` | 1. Missing `apiKey` (CLI & `config.json`) returns `CliExitCode::UsageError` without binding.<br>2. Pre-canceled `CancelToken` returns `CliExitCode::Ok` promptly after `start()` + `stop()`.<br>3. Active `runServe()` stays alive on a background thread while serving `GET /api/v1/health` (`200 OK`) until canceled, then exits cleanly with `CliExitCode::Ok` and prints `HTTP API stopped`.<br>4. Signal handler (`SIGINT`) sets stop flag and restores prior handler on scope exit. |
