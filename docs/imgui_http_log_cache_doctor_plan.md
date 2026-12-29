# Implementation Plan: `tfm-scraper-gui` Redacted HTTP Logging, Cache Controls & Doctor Table (*Implemented*)

> Parent plan: [imgui_scraper_features_plan.md](imgui_scraper_features_plan.md) (Section 3.2) | Related: [imgui_schema_widgets_plan.md](imgui_schema_widgets_plan.md) | [imgui_scraper_app_plan.md](imgui_scraper_app_plan.md) | [persistent_response_cache_plan.md](persistent_response_cache_plan.md)

Focused implementation plan for Section 3.2 of [imgui_scraper_features_plan.md](imgui_scraper_features_plan.md):

1. Wire `HttpClientConfig::onLog` into a thread-safe, bounded, redacted ring buffer drained once per UI frame.
2. Add live cache entry + byte readout and **Prune Expired** / **Clear Cache** controls.
3. Expand **Doctor** into a sortable `ImGui::BeginTable` with **Check Active** and asynchronous **Check All** (32 providers) supporting cooperative **Cancel**.

---

## 1. Current Gap

In [apps/scraper-imgui/main.cpp](../apps/scraper-imgui/main.cpp):
- `tfm::scraper::makeHttpClient(tfm::scraper::HttpClientConfig{})` leaves `onLog` unset, so HTTP activity is invisible in the UI log pane.
- The header prints `Cache: %zu entries` only; `cacheStore->totalBytes()`, `pruneExpired()`, and `responseCache.clear()` are not exposed.
- **Run Doctor** probes only the active provider and appends a single text line to `logs` rather than updating a structured, sortable table.

---

## 2. Target Architecture

### ASCII Diagram: Thread-Safe Log & Doctor Data Flow

```
+-------------------------------------------------------------------------------+
|  [Worker / CurlHttpClient Threads]            [UI Thread (SDL2 + ImGui 1.86)] |
|                                                                               |
|  HttpClientConfig::onLog(HttpLogEvent)                                        |
|         │  (method, host, status, ms, bytes, error only)                      |
|         ▼                                                                     |
|  formatHttpLog() ──► HttpLogBuffer (mutex + deque, max 256) ──drain()──► Logs |
|                                                                               |
|  ScraperDoctor::probeOne()                                                    |
|         │  (one task per provider for fast Cancel)                            |
|         ▼                                                                     |
|  ScraperUiWorker ──WorkerTaskResult{diag?}──► DoctorState (rows + sort)       |
|                                                      │                        |
|                                                      ▼                        |
|                                         ImGui::BeginTable (Sortable)          |
|                                                                               |
|  Cache Controls:                                                              |
|    • Prune Expired ──► cacheStore->pruneExpired(nowUtcMs())                   |
|    • Clear Cache   ──► responseCache.clear()  (clears L1 AND L2 store)        |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Request Logging & Doctor Sequence

```mermaid
flowchart TD
    HTTP["CurlHttpClient / WinHttpClient"] --> EVT["HttpLogEvent (no path/query/keys)"]
    EVT --> FMT["formatHttpLog() (ASCII-safe)"]
    FMT --> BUF["HttpLogBuffer (std::shared_ptr, cap 256)"]
    BUF -->|"drain() each frame"| LOGS["UI Log Ring Pane"]

    BTN_ALL["Check All (32)"] --> LOOP["Queue 1 worker job per provider"]
    BTN_ONE["Check Active"] --> ONE["Queue 1 worker job"]
    LOOP & ONE --> DOC["ScraperDoctor::probeOne()"]
    DOC --> RES["WorkerTaskResult (optional ProviderDiag)"]
    RES -->|"drainResults()"| TBL["Sortable ImGui::BeginTable"]
```

---

## 3. File Layout & API Changes

Keep headless logic inside `ScraperUiCore` (zero Qt / zero ImGui) and ImGui table rendering in `tfm-scraper-gui`:

```
apps/scraper-imgui/
├── ScraperUiTypes.h         # + std::optional<tfm::scraper::ProviderDiag> diag{} on WorkerTaskResult
├── HttpLogBuffer.h/.cpp     # NEW (ScraperUiCore): HttpLogBuffer, formatHttpLog(), formatByteSize()
├── DoctorView.h/.cpp        # NEW (tfm-scraper-gui): DoctorState, drawDoctorPanel()
├── CMakeLists.txt           # + HttpLogBuffer.{h,cpp} in ScraperUiCore; DoctorView.{h,cpp} in tfm-scraper-gui
└── main.cpp                 # Wire onLog, Cache Prune/Clear, DoctorPanel, and clear/drain Logs
tests/ScraperImGuiTests/
└── TestScraperImGui.cpp     # Unit + concurrency + fault-injection tests for HttpLogBuffer & helpers
```

### 3.1 `apps/scraper-imgui/HttpLogBuffer.{h,cpp}` (`ScraperUiCore`)

- **`[[nodiscard]] std::string formatHttpLog(const tfm::scraper::HttpLogEvent& ev)`**
  - Success (`statusCode != 0`): `"GET api.themoviedb.org -> 200 (142 ms, 1234 B)"`
  - Failure (`statusCode == 0`): `"GET api.themoviedb.org -> 0 (timeout, 10002 ms)"` (uses `ev.error` if non-empty, else `"error"`).
  - Defaults empty `method` to `"HTTP"` and empty `host` to `"unknown"`.
  - Strips/replaces ASCII control chars (`< 0x20` or `0x7F`) with `'?'` and bounds copied `host` / `error` length so untrusted values cannot corrupt the log pane or allocate unboundedly. No `std::regex` and no `<cctype>` (CERT STR37-C).
- **`[[nodiscard]] std::string formatByteSize(std::size_t bytes)`**
  - Formats `< 1024` as `"X B"`, `< 1 MiB` as `"X.Y KiB"`, else `"X.Y MiB"` (integer arithmetic, locale-independent).
- **`class HttpLogBuffer final`**
  - Holds `std::mutex`, `std::deque<std::string>`, and `std::size_t capacity_` (default `kMaxUiLogLines = 256U`, clamped `>= 1U`).
  - `void push(std::string line)`: evicts oldest line when `size() >= capacity_`.
  - `void pushEvent(const tfm::scraper::HttpLogEvent& ev)`: calls `push(formatHttpLog(ev))`.
  - `void drain(std::vector<std::string>& out)`: clears `out`, moves queued lines under lock, releases lock immediately.
  - `void clear()`: empties buffer.
  - `[[nodiscard]] std::size_t size() const`: locked count.

**Lifetime Invariant:** `main.cpp` owns `auto httpLog{std::make_shared<tfm::scraperui::HttpLogBuffer>()}` and `httpLog` is captured by `std::weak_ptr` inside `HttpClientConfig::onLog`. If a late worker event fires during shutdown, `lock()` safely returns `nullptr` without dangling references.

### 3.2 `apps/scraper-imgui/ScraperUiTypes.h` (`ScraperUiCore`)

- Add `#include <optional>` and `#include "ScraperDoctor.h"`.
- Add `std::optional<tfm::scraper::ProviderDiag> diag{};` to `WorkerTaskResult` (default `std::nullopt`, backward-compatible with existing aggregate initializers if defaulted — check all existing call sites in `ScraperUiWorker.cpp` and `TestScraperImGui.cpp` to confirm brace-init compiles cleanly).

### 3.3 `apps/scraper-imgui/DoctorView.{h,cpp}` (`tfm-scraper-gui`)

- **`struct DoctorState final`**
  - `std::vector<tfm::scraper::ProviderDiag> rows{}`
  - `void upsert(tfm::scraper::ProviderDiag diag)`: replaces existing row matching `diag.providerId`, else appends.
  - `void clear()`: clears table rows.
  - `bool showDetails{false}` (controls collapsing/toggling Doctor panel or tab).
- **`void drawDoctorPanel(DoctorState& state, std::size_t totalProviders, ...)`**
  - Summary line: `Checked: N / 32 | Ok: X | Unconfigured: Y | Issues: Z`.
  - Buttons: **Check Active**, **Check All**, **Cancel**, **Clear Table**.
  - Sortable `ImGui::BeginTable("DoctorTable", 6, ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)`:
    - Columns: `Provider`, `Status`, `HTTP`, `Latency (ms)`, `Quota`, `Detail`.
    - Color coding (`ImVec4`):
      - `Ok`: green `(0.35F, 0.85F, 0.45F, 1.0F)`
      - `Unconfigured`: muted `(0.65F, 0.65F, 0.70F, 1.0F)`
      - `RateLimited` / `CircuitOpen`: amber `(0.95F, 0.75F, 0.25F, 1.0F)`
      - `AuthFailed` / `BlockedUrl` / `Unreachable` / `NoHttpClient`: red `(0.95F, 0.35F, 0.35F, 1.0F)`
    - Compatible with Ubuntu `libimgui-dev 1.86` (uses `TableGetSortSpecs()`, `TableSetupColumn()`, `TableHeadersRow()`).

### 3.4 `apps/scraper-imgui/main.cpp`

- Construct `httpLog` (`std::shared_ptr<HttpLogBuffer>`) and configure `HttpClientConfig::onLog` before calling `makeHttpClient(httpCfg)`.
- Each frame: drain `httpLog` into `logs` (bounded to `kMaxUiLogLines`) and drain `worker.drainResults(completed)` — if `res.diag.has_value()`, call `doctorState.upsert(*res.diag)`.
- Header bar:
  - Readout: `Cache: X entries (Y KiB)` using `cacheStore->entryCount()` and `cacheStore->totalBytes()`.
  - **Prune Expired**: calls `cacheStore->pruneExpired(nowUtcMs())`, appends `"Pruned N expired cache entries"`.
  - **Clear Cache**: calls `responseCache.clear()`, appends `"Cleared HTTP cache"`.
  - Both disabled via `ImGui::BeginDisabled(!cacheStore->isOpen())` / `EndDisabled()` if SQLite store failed to open.
- **Check All**: snapshots each provider's saved config from `cfgStore` (using `p->id().str()`, `p->configSchema()`), and submits **one** `worker.submit(...)` task per provider so clicking **Cancel** halts queued probes immediately and the table fills in progressively.
- Log pane header: **Clear Logs** button and auto-scroll-to-bottom when new lines arrive.

---

## 4. Security & Safety Invariants

- **Zero secret leakage:** `HttpLogEvent` carries only `method`, `host`, `statusCode`, `elapsedMs`, `bodyBytes`, `error`. Query strings, headers, and API keys never enter `HttpLogBuffer`.
- **Control-char sanitization:** `formatHttpLog()` replaces ASCII control characters (`< 0x20`, `0x7F`) with `'?'` and truncates overly long `host`/`error` fields.
- **Zero UI blocking:** All `ScraperDoctor::probeOne()` calls run on `ScraperUiWorker`; `Prune Expired` and `Clear Cache` are fast local SQLite statements under mutex.
- **Safe shutdown:** `worker.stop()` runs before destroying ImGui/SDL/OpenGL contexts; `onLog` uses `std::weak_ptr<HttpLogBuffer>`.
- **Zero Qt / IWYU / `-Werror`:** `HttpLogBuffer` stays pure C++17 in `ScraperUiCore`; explicit `<cstddef>`, `<cstdint>`, `<deque>`, `<memory>`, `<mutex>`, `<optional>`, `<string>`, `<string_view>`, `<vector>`.

---

## 5. Verifiable Implementation Steps

Each step follows `Step -> verify: [check]`:

1. **Add `HttpLogBuffer.{h,cpp}` and `WorkerTaskResult::diag`:**
   - Update `apps/scraper-imgui/CMakeLists.txt` (`ScraperUiCore`).
   - Verify: `ScraperUiCore` compiles with zero warnings and zero Qt.
2. **Add `DoctorView.{h,cpp}` and wire `main.cpp`:**
   - Hook `HttpClientConfig::onLog`, `Prune Expired`, `Clear Cache`, `Check Active`, `Check All`, and `Clear Logs`.
   - Verify: `tfm-scraper-gui` links cleanly and `tfm-scraper-gui --help` exits `0`.
3. **Add unit, boundary, and concurrency tests in `TestScraperImGui.cpp`:**
   - Cover `formatHttpLog()`, `formatByteSize()`, `HttpLogBuffer` FIFO/eviction/drain/MT stress, `DoctorState::upsert()`, and `ResponseCache` + `SqliteResponseCacheStore` clear/prune round-trip.
   - Verify: full `ctest` passes (`100%`) and `TestScraperImGui` passes cleanly.
4. **Run static compliance checks & update doc status:**
   - Run `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.
   - Mark this plan `(*Implemented*)`.
