# Implementation Plan: Consolidate `IApiJobSink` into Worker-Backed `BoundedApiJobQueue` (Bug #3)

> Related docs: [codebase_architecture_review.md](codebase_architecture_review.md) | [http_rest_api_plan.md](http_rest_api_plan.md)

## 1. Problem Statement

Currently, three near-identical stub classes implement `IApiJobSink`:
- `QtApiJobSink` in [FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp#L3229)
- `CliJobSink` in [CliApp.cpp](../apps/cli/CliApp.cpp#L2184)
- `TuiJobSink` in [TuiActions.cpp](../apps/tui/TuiActions.cpp#L1010)

All three have the same two defects:
1. **No consumer worker:** queued `{id, kind}` entries are never drained or executed.
2. **Permanent `429` exhaustion:** once `jobs_.size() == maxQueuedJobs` (`64`), every subsequent `POST /api/v1/queue/*` returns `429 Queue full` forever until process restart.

---

## 2. Target Architecture

### ASCII Diagram: Single Shared `BoundedApiJobQueue`

```
+-------------------------------------------------------------------------------+
|  Tier 1 (Zero Qt) — libs/MediaCore/BoundedApiJobQueue.{h,cpp}                 |
|                                                                               |
|   using ApiJobHandler = std::function<bool(ApiJobKind, std::string_view)>;    |
|                                                                               |
|   class BoundedApiJobQueue final : public IApiJobSink {                       |
|     - std::deque<QueuedJob> pending_   (bounded by maxQueuedJobs = 64)        |
|     - std::deque<JobRecord> history_   (ring-capped at maxHistory = 128)      |
|     - std::thread worker_              (drains pending_ FIFO via CV wait)     |
|     - std::mutex + std::condition_variable                                    |
|                                                                               |
|     enqueue(kind, body) -> 202 (jobId) if pending_.size() < maxQueuedJobs     |
|                            429 if pending_.size() >= maxQueuedJobs            |
|     statusJson()        -> {"queued":Q,"running":R,"completed":C,"failed":F}  |
|     stop()              -> signals shutdown, wakes CV, joins worker_ cleanly  |
|   }                                                                           |
+-------------------------------------------------------------------------------+
        ^                         ^                         ^
        |                         |                         |
  FileManagerController        CliApp::runServe()     TuiActions::startApiServer()
  (dispatches to               (dispatches real CLI   (dispatches via
   scheduler_/statusChanged)    action handler)        TuiActionContext)
```

### Mermaid Diagram: Job Lifecycle

```mermaid
stateDiagram-v2
    [*] --> Queued: POST /api/v1/queue/* (pending < max)
    Queued --> Running: worker_ pops FIFO
    Running --> Completed: handler returns true
    Running --> Failed: handler returns false
    Completed --> [*]: evicted from history_ ring (max 128)
    Failed --> [*]: evicted from history_ ring (max 128)
```

---

## 3. Detailed Component Design

### 3.1 `BoundedApiJobQueue` (`libs/MediaCore/BoundedApiJobQueue.{h,cpp}`)

```cpp
using ApiJobHandler = std::function<bool(ApiJobKind kind, std::string_view payload)>;

struct ApiJobQueueConfig final {
    std::size_t maxPending{64U};  ///< Reject with 429 when pending queue reaches this cap.
    std::size_t maxHistory{128U}; ///< Bounded completed/failed history ring size.
};

class BoundedApiJobQueue final : public IApiJobSink {
public:
    explicit BoundedApiJobQueue(ApiJobQueueConfig cfg, ApiJobHandler handler = {});
    ~BoundedApiJobQueue() override; // Calls stop() cleanly via RAII.

    BoundedApiJobQueue(const BoundedApiJobQueue&) = delete;
    BoundedApiJobQueue& operator=(const BoundedApiJobQueue&) = delete;

    /// @brief Start background FIFO consumer thread (idempotent).
    void start();

    /// @brief Signal stop, wake condition variable, and join worker thread.
    void stop() noexcept;

    [[nodiscard]] ApiQueueResult enqueue(ApiJobKind kind,
                                         std::string_view jsonBody) override;
    [[nodiscard]] std::string statusJson() const override;
};
```

- **Backpressure without permanent wedge:** `maxPending` bounds only *active pending* items, so once the worker drains jobs, new requests are accepted again.
- **Exception safety:** Worker wraps `handler(...)` invocation cleanly (returns `false` -> `failed` counter) and never lets exceptions terminate the thread.
- **Deterministic shutdown:** Destructor calls `stop()`, ensuring `worker_` finishes before captured references in `handler` are destroyed.
- **Default no-op handler:** When `handler` is empty, marks drained jobs `completed` cleanly (useful for simple smoke tests).

### 3.2 Replacing All 3 Duplicated Sinks

1. **`libs/FileManagerQt/FileManagerController.cpp`:** Delete local `QtApiJobSink`; instantiate `BoundedApiJobQueue` forwarding `ApiJobKind::Scan` -> `scanAllSources()` (queued onto GUI thread via `Qt::QueuedConnection`) and emitting `statusChanged()` for all job kinds.
2. **`apps/cli/CliApp.cpp`:** Delete local `CliJobSink`; instantiate `BoundedApiJobQueue` with `worker_` active inside `runServe()`, stopping it before `server.stop()` returns.
3. **`apps/tui/TuiActions.cpp`:** Delete local `TuiJobSink`; instantiate `BoundedApiJobQueue` on `ctx.apiSink` and call `stop()` cleanly on `stopApiServer()`.

---

## 4. Safety & Compliance Invariants

- **Zero Qt in Tier 1 (`MediaCore`).**
- **Bounded memory:** `pending_` <= `maxPending` (`64`), `history_` <= `maxHistory` (`128`).
- **RAII thread lifetime:** `~BoundedApiJobQueue()` joins `worker_`; `stop()` is idempotent.
- **Lock hygiene:** Never hold `mu_` while invoking user `handler_`.
- **Strict `<cstdint>`/`<cstddef>` IWYU, `{}` on all `if`, function names `< 30` chars.**

---

## 5. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `libs/MediaCore/BoundedApiJobQueue.{h,cpp}` and register in `libs/MediaCore/CMakeLists.txt` | `MediaCore` compiles cleanly with 0 warnings |
| **2** | Replace `QtApiJobSink`, `CliJobSink`, and `TuiJobSink` with `BoundedApiJobQueue` | All 3 local sink classes deleted; `FileManagerQt`, `CliCore`, `TuiCore` compile cleanly |
| **3** | Add unit & concurrency tests in `tests/MediaCoreTests/TestHttpApiRouter.cpp` | FIFO execution, handler ok/fail counters, `429` backpressure & recovery after drain, `maxHistory` cap, and clean RAII `stop()` pass |
| **4** | Mark Bug #3 *Fixed* in [codebase_architecture_review.md](codebase_architecture_review.md) | `TestMediaCore`, `TestCliTui`, and `ctest -R TestFileManagerQt` all pass |
