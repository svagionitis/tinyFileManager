# Implementation Plan: Automatic Batch Retry Scheduler (`BatchRetryRunner`) (*Implemented*)

> Parent roadmap: [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md) (Section 2.8) | Related: [scraper_net_new_capabilities_plan.md](scraper_net_new_capabilities_plan.md) | [scraper_resiliency_plan.md](scraper_resiliency_plan.md)

Detailed plan for adding a **bounded, cooperative, zero-Qt retry scheduler** (`BatchRetryRunner.{h,cpp}`) that periodically drains due items from [BatchRetryQueue](../libs/ScraperCore/BatchRetryQueue.h) while respecting `CancelToken`, provider circuit breakers (`RateLimiter`), exponential/`Retry-After` backoff, and atomic persistence.

---

## 1. Current State & Exact Gap

| Component | Current State | Gap |
| :--- | :--- | :--- |
| [BatchRetryQueue.h](../libs/ScraperCore/BatchRetryQueue.h) / `.cpp` | Persists failed/rate-limited (`429`/`5xx`/circuit-open) items atomically to `<dataDir>/batch_retry.json` with `enqueue()`, `collectDue()`, `markSucceeded()`, and `pruneExhausted()`. | Passive store only; callers must invoke `collectDue()` and dispatch retries manually. |
| `apps/cli`, `apps/tui`, `apps/gui-qt` | Support `scraper retry list|prune` (CLI) and `loadRetryQueue()`/`pruneRetryQueue()` (Qt controller). | No background runner/timer or one-shot `scraper retry run` command to process due items automatically. |

---

## 2. Target Architecture

### ASCII Diagram: `BatchRetryRunner` Lifecycle

```
+-------------------------------------------------------------------------------+
|               BatchRetryRunner (libs/ScraperCore, Zero Qt)                    |
|                                                                               |
|  [Config]                                                                     |
|    • pollIntervalMs  (default 30 s, clamped [100 ms, 1 h])                    |
|    • maxBatchPerTick (default 16, clamped [1, 64])                            |
|    • maxAttempts     (default BatchRetryQueue::kDefaultMaxAttempts = 5)       |
|    • saveAfterTick   (true -> atomic queue.save() after each non-empty tick)  |
|                                                                               |
|  [Single Tick: runOnce(nowMs, cancel)]                                        |
|    1. collectDue(nowMs, maxBatchPerTick)                                      |
|    2. For each item (stopping immediately if cancel.isCanceled()):            |
|       • Skip if limiter != nullptr && !limiter->tryAcquire(providerId)        |
|       • Invoke caller RetryHandlerFn(item, cancel) -> RetryOutcome            |
|       • Ok               -> markSucceeded(itemKey)                            |
|       • RetryableError   -> enqueue(..., retryAfterMs) (bumps attempts)       |
|       • PermanentError   -> markSucceeded(itemKey) (drop unrecoverable item)  |
|       • Canceled         -> stop tick without bumping attempts                |
|    3. pruneExhausted(maxAttempts)                                             |
|    4. If dirty && !queuePath.empty() -> atomic queue.save(fs, queuePath)      |
|                                                                               |
|  [Optional Background Loop: start() / stop()]                                 |
|    • Single worker thread waiting on condition_variable with stop + interval  |
|    • Zero busy-spin; instant wakeup & join on stop() / destructor (RAII)      |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Retry Tick & Outcome Classification

```mermaid
flowchart TD
    TICK["runOnce(nowMs, cancel)"] --> DUE["queue.collectDue(nowMs, maxBatchPerTick)"]
    DUE --> EMPTY{"Any due?"}
    EMPTY -->|No| STATS["Return RetryTickStats (0 work)"]
    EMPTY -->|Yes| LOOP["Next due RetryItem"]
    LOOP --> CANCEL{"cancel.isCanceled()?"}
    CANCEL -->|Yes| SAVE["pruneExhausted() &amp; save if dirty"]
    CANCEL -->|No| LIM{"RateLimiter allows<br/>providerId?"}
    LIM -->|No / Circuit Open| SKIP["Count skipped; leave queued"] --> NEXT
    LIM -->|Yes| EXEC["handler(item, cancel) -> RetryOutcome"]
    EXEC -->|Succeeded| OK["markSucceeded(itemKey)"] --> NEXT
    EXEC -->|RetryableFail| RE["enqueue(itemKey, err, nowMs, retryAfterMs)"] --> NEXT
    EXEC -->|PermanentFail| DROP["markSucceeded(itemKey)"] --> NEXT
    EXEC -->|Canceled| SAVE
    NEXT{"More items?"} -->|Yes| LOOP
    NEXT -->|No| SAVE --> STATS
```

---

## 3. API & File Layout (`libs/ScraperCore/`)

```
libs/ScraperCore/
├── BatchRetryRunner.h/.cpp    # Pure C++17 tick engine + optional RAII background thread
└── CMakeLists.txt             # Add BatchRetryRunner.{h,cpp} to ScraperCore
```

### Core Types

```cpp
enum class RetryDisposition : std::uint8_t {
    Succeeded = 0U,   ///< Remove item from queue.
    RetryableFail,    ///< Keep in queue with bumped attempt count & backoff.
    PermanentFail,    ///< Remove item (e.g. 404/Unauthorized/InvalidConfig).
    Canceled          ///< Abort tick without incrementing attempt count.
};

struct RetryOutcome final {
    RetryDisposition disposition{RetryDisposition::RetryableFail};
    ScraperError error{ScraperError::NetworkError};
    std::int64_t retryAfterMs{0}; ///< Optional server Retry-After override (0 = backoff).
};

struct RetryTickStats final {
    std::size_t attempted{0U};
    std::size_t succeeded{0U};
    std::size_t rescheduled{0U};
    std::size_t dropped{0U};
    std::size_t skippedRateLimit{0U};
    std::size_t pruned{0U};
    bool canceled{false};
    bool saved{false};
};

struct RetryRunnerConfig final {
    std::string queuePath{};
    std::uint32_t pollIntervalMs{30000U}; ///< Clamped [100, 3600000].
    std::size_t maxBatchPerTick{16U};     ///< Clamped [1, 64].
    std::uint32_t maxAttempts{BatchRetryQueue::kDefaultMaxAttempts};
    bool autoSave{true};
};
```

### Key Methods on `BatchRetryRunner`

- `RetryTickStats runOnce(std::int64_t nowMs, const tfm::file::CancelToken& cancel);` — deterministic single-pass execution (zero threads, directly unit-testable with injectable `clockFn`).
- `bool start();` — launches single background thread (idempotent if already running).
- `void stop() noexcept;` — signals stop + wakes `condition_variable` + joins cleanly (also called from destructor).
- `bool isRunning() const noexcept;`
- `std::size_t queueSize() const;`

---

## 4. Safety, Concurrency & Operational Invariants

1. **Thread safety:** A single internal `std::mutex` guards `BatchRetryQueue` state. The caller-supplied `RetryHandlerFn` is invoked **without** holding the mutex so slow HTTP calls never block `stop()`, `enqueue()`, or `queueSize()` checks.
2. **Cooperative cancellation:** Check `CancelToken` before each item and pass it into `RetryHandlerFn`. A `Canceled` outcome must **never** increment the item's attempt counter.
3. **Deterministic clock & testability:** Inject optional `ClockMsFn` (`steady_clock` or `system_clock` default; UTC epoch ms in production to match `BatchRetryQueue::nextRetryAtMs`).
4. **No busy loops:** Background thread sleeps on `std::condition_variable::wait_for()` using `pollIntervalMs`; `stop()` notifies immediately and joins without hanging.
5. **Respect `RateLimiter` circuit breakers:** Skip items whose provider circuit is open (`tryAcquire() == false`) without bumping attempt counts so offline/cooldown providers are never prematurely exhausted.
6. **Exception containment:** Never allow exceptions to escape the background thread (catch and treat as `RetryableFail`).
7. **Atomic persistence:** When `autoSave == true` and at least one item changed state, persist via `BatchRetryQueue::save(fs, config.queuePath)`.

---

## 5. Tier 2/3 Integration

| Layer | Integration |
| :--- | :--- |
| **`apps/cli` (`tfm-cli`)** | *Implemented:* `scraper retry run [--data-dir <dir>] [--json]` executing one `runOnce()` tick with JSON/text stats. |
| **`libs/FileManagerQt` (`tfm-gui`)** | *Implemented:* `FileManagerController::runRetryTickOnce()` delegating to `BatchRetryRunner` over `retryQueue_` and `retryQueuePath_`. |
| **`apps/tui` & `apps/scraper-imgui`** | Expose manual "Retry Due" action and optional toggle using the same `BatchRetryRunner`. |

---

## 6. Verifiable Implementation Steps

Each step follows `Step -> verify: [check]`:

1. **Implement `BatchRetryRunner.{h,cpp}` and register in `libs/ScraperCore/CMakeLists.txt`:**
   - Implement `runOnce()` (with `CancelToken`, `RateLimiter` skip, outcome classification, `pruneExhausted()`, and atomic `save()`), plus RAII `start()` / `stop()` background loop.
   - Verify: new unit tests in `tests/ScraperCoreTests/TestBatchRetryRunner.cpp` pass under ASan/UBSan and TSan.
2. **Add CLI `scraper retry run` command (follow-up):**
   - Wire `BatchRetryRunner::runOnce()` into `CliParser.cpp` and `CliAppScrape.cpp`.
   - Verify: `TestCliApp` covers `retry run --json` and invalid `--max-items`.
3. **Full compliance & regression gate:**
   - Verify: full `ctest --test-dir build --output-on-failure`, `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.

---

## 7. Edge-Case & Concurrency Test Matrix

| Area | Case | Expected Result |
| :--- | :--- | :--- |
| **Empty queue** | `runOnce()` with no due items | Returns zero stats; does not call `save()` |
| **Succeeded** | Handler returns `Succeeded` | Item removed, `succeeded == 1`, saved atomically |
| **RetryableFail** | Handler returns `RetryableFail` with `retryAfterMs = 90000` | Attempt bumped, `nextRetryAtMs == now + 90000` |
| **PermanentFail** | Handler returns `PermanentFail` | Item dropped without exhausting attempts |
| **Canceled** | `CancelToken` set mid-batch | Remaining items untouched; attempt counts unchanged; `canceled == true` |
| **RateLimiter open** | Provider tripped / unavailable | Item skipped (`skippedRateLimit == 1`); attempts unchanged |
| **Prune exhausted** | Item reaches `maxAttempts` after `RetryableFail` | Pruned at end of tick (`pruned == 1`) |
| **No double start** | Calling `start()` twice | Second call returns `false`; single thread only |
| **Fast shutdown** | `stop()` with `pollIntervalMs = 3600000` | Wakes immediately and joins cleanly |
| **Concurrency** | Background ticks + concurrent `enqueue()` / `queueSize()` | Zero races under TSan |

---

## 8. Out of Scope / Deferred

- **OS-level cron/systemd/Task Scheduler installation:** Users can schedule `tfm-cli scraper retry run` externally if desired.
- **Cross-process file locking on `batch_retry.json`:** Single-writer atomic rename via `IFileSystem::writeAtomic()` prevents corruption.
