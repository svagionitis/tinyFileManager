# Implementation Plan: Built-in Authenticated HTTP REST API

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [folder_watcher_autoscan_plan.md](folder_watcher_autoscan_plan.md) | [post_processing_scripts_plan.md](post_processing_scripts_plan.md)

## 1. Problem Statement

Section **2.7 (Headless HTTP API & Automation)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L142) notes that while `tinyFileManager` provides a full headless CLI ([CliTypes.h](../apps/cli/CliTypes.h)) and OS folder watcher ([folder_watcher_autoscan_plan.md](folder_watcher_autoscan_plan.md)), there is no embedded authenticated HTTP REST API for remote automation, Docker health/control, or `*arr`-stack integration.

---

## 2. Target Architecture

### ASCII Diagram: Embedded HTTP REST API Pipeline

```
+-------------------------------------------------------------------------------+
|  Transport Layer (POSIX / Winsock2 loopback-default listener)                  |
|    - Default bind: 127.0.0.1:7878 (explicit opt-in for non-loopback bind)     |
|    - Hard limits: max request line 4 KiB, max headers 16 KiB, max body 64 KiB |
|    - Request timeout: 5 s read / write; single-request Connection: close      |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  Tier 1 (Zero Qt) — libs/MediaCore/HttpApiRouter.{h,cpp}                      |
|                                                                               |
|   struct ApiRequest  { method, path, headers[], body }                        |
|   struct ApiResponse { statusCode, contentType, body }                        |
|                                                                               |
|   1) parseHttpRequest(raw) -> bounded RFC 9112 parser (no std::regex)         |
|   2) Constant-time api-key header check (`api-key` or `X-Api-Key`)            |
|      - Public endpoint: GET /api/v1/health (returns ok + uptime/version only) |
|      - All other /api/v1/* endpoints require valid api-key (401 on mismatch)  |
|   3) Dispatch via IApiJobSink seam:                                           |
|      - GET  /api/v1/health          -> 200 {"ok":true,"version":"..."}        |
|      - GET  /api/v1/status          -> 200 queue/task snapshot                |
|      - POST /api/v1/queue/scan      -> 202 {"queued":true,"jobId":"..."}      |
|      - POST /api/v1/queue/scrape    -> 202                                    |
|      - POST /api/v1/queue/rename    -> 202                                    |
|      - POST /api/v1/queue/subs      -> 202                                    |
|      - POST /api/v1/queue/export    -> 202                                    |
|      - POST /api/v1/queue/postproc  -> 202                                    |
|   4) formatHttpResponse(resp) -> RFC 9112 HTTP/1.1 response with JSON body    |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  Tier 3 (Optional Follow-up)                                                  |
|    - `tfm-cli serve --host 127.0.0.1 --port 7878 --api-key <secret>`          |
|    - AppConfig persistence: apiEnabled, apiHost, apiPort, apiKey              |
|    - Optional Qt6 `FileManagerController` start/stop adapter                  |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Request Authentication & Dispatch Flow

```mermaid
flowchart TD
    RAW["Raw HTTP/1.1 Request Bytes"] --> PARSE["parseHttpRequest() (bounded, 0 regex)"]
    PARSE -->|Malformed / Too Large| E400["400 Bad Request / 413 Payload Too Large"]
    PARSE --> ROUTE{"GET /api/v1/health?"}
    ROUTE -->|Yes| H200["200 OK (no secrets)"]
    ROUTE -->|No| AUTH{"Constant-Time api-key Match?"}
    AUTH -->|No / Empty Key| E401["401 Unauthorized"]
    AUTH -->|Yes| EP{"Endpoint"}
    EP -->|GET /api/v1/status| S200["200 OK (queued jobs snapshot)"]
    EP -->|POST /api/v1/queue/*| SINK["IApiJobSink::enqueue(kind, payload)"]
    EP -->|Unknown Path| E404["404 Not Found"]
    EP -->|Wrong Method| E405["405 Method Not Allowed"]
    SINK -->|Accepted| A202["202 Accepted (jobId)"]
    SINK -->|Queue Full / Invalid| E429["429 Too Many Requests / 400"]
```

---

## 3. Detailed Component Design

### 3.1 `HttpApiRouter` (`libs/MediaCore/HttpApiRouter.{h,cpp}`)

```cpp
enum class ApiJobKind : std::uint8_t {
    Scan = 0U,
    Scrape,
    Rename,
    Subs,
    Export,
    PostProcess
};

struct ApiRequest final {
    std::string method{};
    std::string path{};
    std::vector<std::pair<std::string, std::string>> headers{};
    std::string body{};
};

struct ApiResponse final {
    std::uint16_t statusCode{200U};
    std::string contentType{"application/json"};
    std::string body{};
};

struct ApiAuthConfig final {
    std::string apiKey{}; ///< Required secret for protected endpoints (empty = deny all).
};

struct ApiQueueResult final {
    bool accepted{false};
    std::string jobId{};
    std::string message{};
};

class IApiJobSink {
public:
    virtual ~IApiJobSink() = default;
    [[nodiscard]] virtual ApiQueueResult enqueue(ApiJobKind kind,
                                                 std::string_view jsonBody) = 0;
    [[nodiscard]] virtual std::string statusJson() const = 0;
};
```

- **Bounded HTTP parsing (`parseHttpRequest()`):**
  - Enforces `kMaxHeaderBytes = 16U * 1024U`, `kMaxBodyBytes = 64U * 1024U`, `kMaxHeaders = 64U`.
  - Strips query string when routing `path`; rejects paths containing `..` or `\0` (`400`).
  - Parses `Content-Length` strictly with ASCII digits and range check (`INT31-C` / `STR37-C`).
  - Rejects `Transfer-Encoding: chunked` cleanly with `400` in v1 (avoids chunk smuggling complexity).
- **Constant-time auth (`verifyApiKey()`):**
  - Looks up header case-insensitively (`api-key` or `x-api-key`) via `AsciiUtils::equalsIgnoreCase`.
  - Empty configured `apiKey` **fails closed** (`401 Unauthorized` — never disables auth implicitly).
  - Compares byte-by-byte with a bitwise XOR accumulator (`diff |= a ^ b`) and length XOR so timing does not leak key prefix matches.
- **JSON escaping:** Reuses `CatalogExporter::escapeJson()` for every dynamic string in responses.
- **Method handling:** Returns `405 Method Not Allowed` when a known path is called with the wrong HTTP verb (e.g., `GET /api/v1/queue/scan`).

### 3.2 `AppConfig` Persistence (`libs/MediaCore/AppConfig.{h,cpp}`)

Add four backward-compatible fields in [AppConfig.h](../libs/MediaCore/AppConfig.h) (serialized in `AppConfig::toJson()` / `fromJson()`; absent keys keep safe defaults):

```cpp
bool apiEnabled{false};
std::string apiHost{"127.0.0.1"};
std::uint16_t apiPort{7878U};
std::string apiKey{}; ///< Redacted in logs/diagnostics; never echoed by any HTTP endpoint.
```

- Validate `apiPort > 0U` on load (fall back to `7878U` if `0` or out of `[1, 65535]`).
- Empty `apiHost` falls back to `"127.0.0.1"`.

### 3.3 Cross-Platform Loopback Socket Listener (`libs/MediaCore/HttpApiServer.{h,cpp}`)

Keep networking isolated in `HttpApiServer` behind RAII socket ownership (zero raw `new`/`delete`, zero Qt, compiles on both **Linux POSIX** and **Windows Winsock2**):

```cpp
struct HttpServerConfig final {
    std::string host{"127.0.0.1"};       ///< Default loopback bind (explicit opt-in for 0.0.0.0).
    std::uint16_t port{7878U};           ///< Listening port (0 allowed for ephemeral test port).
    std::uint32_t ioTimeoutMs{5000U};    ///< Per-connection read/write timeout.
    std::size_t maxQueuedJobs{64U};      ///< Bounded queue capacity before returning 429.
};

class HttpApiServer final {
public:
    HttpApiServer(HttpServerConfig cfg, HttpApiRouter& router);
    ~HttpApiServer(); // Calls stop() cleanly via RAII.

    /// @brief Bind, listen, and start background accept loop thread.
    [[nodiscard]] bool start();

    /// @brief Signal stop, close listen socket to unblock accept(), and join worker thread.
    void stop() noexcept;

    [[nodiscard]] bool isRunning() const noexcept;
    [[nodiscard]] std::uint16_t boundPort() const noexcept;
};
```

- **Connection handling:**
  - Single-request `Connection: close` per accept (no keep-alive state leakage or Slowloris thread exhaustion).
  - Applies `SO_RCVTIMEO` / `SO_SNDTIMEO` (`ioTimeoutMs`).
  - Reads incrementally up to `HttpApiRouter::kMaxHeaderBytes + HttpApiRouter::kMaxBodyBytes + 4U` bytes, stopping early once `\r\n\r\n` + declared `Content-Length` bytes arrive.
  - Passes bytes directly to `router_.handleRaw()` -> `HttpApiRouter::formatHttpResponse()` and sends response.
- **Shutdown safety:** `stop()` uses `std::atomic<bool>` + closing the listen socket so `accept()` exits deterministically without busy-polling or detached threads.
- **Ephemeral port support:** `port == 0` binds an OS-chosen free port retrievable via `boundPort()` for collision-free unit/loopback tests.
- **CMake link:** On Windows (`WIN32`), link `ws2_32` privately to `MediaCore` (if not already linked by `SyncCore`).

### 3.4 Tier 3 `tfm-cli serve` (`apps/cli`)

```text
tfm-cli serve [--host 127.0.0.1] [--port 7878] [--api-key <secret>] [--data-dir <dir>]
```

- **`CliTypes.h`:** Add `CliCommandKind::Serve`, `std::string apiHost{"127.0.0.1"}`, `std::uint16_t apiPort{7878U}`, `std::string apiKey{}`.
- **`CliParser.cpp`:** Parse `serve` command and flags (validate port in `[1, 65535]`; group flags cleanly to avoid MSVC `C1061`).
- **`CliApp.cpp`:**
  - Load `apiKey` from `--api-key`, fallback to `AppConfig::apiKey` (`config.json`).
  - Require non-empty `apiKey` unless explicitly testing health-only mode (print clear warning/error and exit `UsageError` when empty).
  - Bind an `IApiJobSink` backed by a bounded FIFO queue (`maxQueuedJobs = 64U`) tracking `jobId`, `kind`, `state` (`queued`/`running`/`done`/`failed`), and exposing `statusJson()`.
  - Run until `SIGINT`/`SIGTERM` (or `CancelToken` in tests), stopping `HttpApiServer` cleanly before exit.

### 3.5 Tier 2 Qt Adapter (`libs/FileManagerQt/FileManagerController.{h,cpp}`)

Add a lightweight start/stop wrapper owning `std::unique_ptr<tfm::media::HttpApiRouter>` and `std::unique_ptr<tfm::media::HttpApiServer>` (plus a small `IApiJobSink` forwarding queued requests to `statusChanged` / `scheduler_`):

```cpp
/// @brief Start the embedded HTTP REST API server on cfg.host:cfg.port.
/// @param[in] cfg Bind/timeout/queue settings (default loopback 127.0.0.1:7878).
/// @param[in] apiKey Non-empty secret required on protected /api/v1/* routes.
/// @return True if running; false if apiKey is empty or bind fails.
[[nodiscard]] bool startApiServer(const tfm::media::HttpServerConfig& cfg,
                                  const QString& apiKey);

/// @brief Stop the embedded HTTP REST API server and join its accept thread.
void stopApiServer() noexcept;

/// @brief Check whether the embedded HTTP REST API server is running.
[[nodiscard]] bool isApiServerRunning() const noexcept;

/// @brief Return the actual bound port (0 when stopped).
[[nodiscard]] std::uint16_t apiServerPort() const noexcept;
```

- **Fail-closed guard:** Empty trimmed `apiKey` returns `false` without starting the listener.
- **Idempotent restart:** Calling `startApiServer()` while already running calls `stopApiServer()` first cleanly.
- **Destructor safety:** `~FileManagerController()` calls `stopApiServer()` so background threads never outlive the controller.
- **Job sink:** Bounded FIFO (`cfg.maxQueuedJobs`), mutex-protected, returns `202` with `jobId` (or `429` when full) and reports `{"queued":N}` on `GET /api/v1/status`. Emits `statusChanged()` via `Qt::QueuedConnection` when a remote job arrives.

### 3.6 Tier 3 TUI Parity (`apps/tui/TuiActions.{h,cpp}`)

- `TuiActions::startApiServer(state, ctx, cfg, apiKey)` / `stopApiServer(state, ctx)` manage a `HttpApiRouter` + `HttpApiServer` owned by `TuiActionContext` with the same fail-closed empty-`apiKey` guard and bounded `TuiJobSink`.

---

## 4. Safety & Compliance Invariants

- **Zero Qt in Tier 1 (`MediaCore`).**
- **Fail-closed authentication:** Empty `apiKey` rejects all protected endpoints (`401`).
- **Constant-time secret comparison** (`verifyApiKey()`).
- **Secret redaction:** `apiKey` is never echoed in responses or logs.
- **Bounded request sizes:** `16 KiB` headers, `64 KiB` body, `64` headers max; rejects chunked encoding.
- **Zero `std::regex` on untrusted network input; STR37-C (`AsciiUtils`), strict `<cstdint>`/`<cstddef>` IWYU, `{}` on all `if`, function names `< 30` chars.**

---

## 5. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | *(Done)* Add `libs/MediaCore/HttpApiRouter.{h,cpp}` and register in `libs/MediaCore/CMakeLists.txt` | `MediaCore` compiles cleanly with 0 warnings |
| **2** | *(Done)* Add unit, MC/DC auth, and fault-injection tests in `tests/MediaCoreTests/TestHttpApiRouter.cpp` | Health/auth/401/404/405/413/202/429, constant-time compare, all 6 job kinds, traversal/chunked rejection pass |
| **3** | *(Done)* Add `apiEnabled`/`apiHost`/`apiPort`/`apiKey` in `libs/MediaCore/AppConfig.{h,cpp}` | `TestAppConfigAndSqliteScan` JSON round-trip + port clamping + default fallback pass |
| **4** | *(Done)* Add `libs/MediaCore/HttpApiServer.{h,cpp}` (POSIX/Winsock2 loopback listener, RAII stop, ephemeral port `0`) | Live loopback tests (`GET /api/v1/health`, auth `401`, `POST /api/v1/queue/scan` `202`, clean `stop()`) pass |
| **5** | *(Done)* Add `tfm-cli serve` (`CliTypes.h`, `CliParser.cpp`, `CliApp.cpp`) with bounded `IApiJobSink` queue | `TestCliParser` & `TestCliApp` tests pass |
| **6** | Add `FileManagerController::{start,stop}ApiServer()` + `apiServerPort()` | `TestFileManagerQt` & `tfm-gui` build cleanly with 0 warnings |
| **7** | Add `ApiServerLifecycleAndAuth` in `tests/FileManagerQtTests/TestFileManagerQt.cpp` and mark gap *None* in [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L145) | All checks pass |

---

## 6. Edge-Case & Fault-Injection Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestHttpApiRouter.cpp` | *(Done)* 1. `GET /api/v1/health` succeeds (`200`) without `api-key` and never leaks secrets.<br>2. Empty configured `apiKey` fails closed (`401`) on all protected routes.<br>3. Wrong/missing `api-key` returns `401`; valid `api-key` or `X-Api-Key` (case-insensitive header name) succeeds.<br>4. All 6 `POST /api/v1/queue/{scan,scrape,rename,subs,export,postproc}` routes dispatch matching `ApiJobKind` and return `202` with JSON `jobId`.<br>5. Queue sink rejection returns `429`.<br>6. Unknown path returns `404`; wrong verb returns `405`.<br>7. Path traversal (`..`, `\0`), malformed request line, `Transfer-Encoding: chunked`, and oversized header/body return `400`/`413`.<br>8. `formatHttpResponse()` emits valid `HTTP/1.1 <status>` with accurate `Content-Length`. |
| `TestHttpApiRouter.cpp` (loopback) | *(Done)* 1. `HttpApiServer` binds `127.0.0.1:0`, reports non-zero `boundPort()`, serves `/api/v1/health` `200`, rejects missing key `401`, queues `scan` `202`, and exits cleanly on `stop()`.<br>2. Calling `start()` twice is safe; destructor calls `stop()` without hanging. |
| `TestCliParser.cpp` / `TestAppConfigAndSqliteScan.cpp` | *(Done)* 1. Parses `serve --host 127.0.0.1 --port 8080 --api-key secret`.<br>2. Rejects out-of-range port (`0`, `70000`) with `UsageError`.<br>3. `AppConfig` JSON round-trips `apiEnabled`/`apiHost`/`apiPort`/`apiKey` with safe defaults on absent keys. |
| `TestFileManagerQt.cpp` | 1. `startApiServer()` rejects empty/whitespace `apiKey` cleanly.<br>2. `startApiServer()` with port `0` sets `isApiServerRunning() == true` and non-zero `apiServerPort()`.<br>3. `stopApiServer()` is idempotent and resets `apiServerPort()` to `0`. |
