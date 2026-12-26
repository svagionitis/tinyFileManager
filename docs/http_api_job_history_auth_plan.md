# Implementation Plan: HTTP API Job History (`GET /api/v1/jobs/{id}`), `X-Request-Id`, & Fail-Closed Duplicate Auth Headers

> Related docs: [codebase_architecture_review.md](codebase_architecture_review.md), [bounded_api_job_queue_plan.md](bounded_api_job_queue_plan.md), [http_api_ipv6_plan.md](http_api_ipv6_plan.md)

## 1. Problem Statement

The remaining P2 HTTP REST API polish items in [codebase_architecture_review.md](codebase_architecture_review.md) cover three small, high-value hardening/observability gaps in [HttpApiRouter.h](../libs/MediaCore/HttpApiRouter.h) / [HttpApiRouter.cpp](../libs/MediaCore/HttpApiRouter.cpp) and [BoundedApiJobQueue.h](../libs/MediaCore/BoundedApiJobQueue.h) / [BoundedApiJobQueue.cpp](../libs/MediaCore/BoundedApiJobQueue.cpp):

1. **No per-job lookup endpoint:** Callers receive `{"queued":true,"jobId":"job-1"}` on `POST /api/v1/queue/*` but have no `GET /api/v1/jobs/{id}` endpoint to poll completion or failure.
2. **No `X-Request-Id` correlation header:** Clients cannot correlate responses back to request IDs for logging/retry tracing.
3. **First-header-wins auth check:** `HttpApiRouter::verifyApiKey()` returns on the **first** `api-key` or `X-Api-Key` header instead of verifying **every** auth header present (duplicate conflicting headers should fail closed with `401`).

---

## 2. Target Architecture

### ASCII Diagram: Hardened Request Pipeline

```
+-------------------------------------------------------------------------------+
|  HttpApiRouter::handle(req)                                                   |
|                                                                               |
|   1) Sanitize optional inbound `X-Request-Id` ([A-Za-z0-9._-], <= 64 chars)   |
|   2) Reject unsafe paths (400)                                                |
|   3) Public route: GET /api/v1/health (200)                                   |
|   4) Fail-closed auth: verifyApiKey(req, auth_.apiKey)                        |
|        • Check ALL `api-key` and `X-Api-Key` headers in constant time         |
|        • 0 headers OR any mismatch -> 401 Unauthorized                        |
|   5) Routes:                                                                  |
|        • GET  /api/v1/status      -> sink_.statusJson()          (200)        |
|        • GET  /api/v1/jobs/{id}   -> sink_.jobStatusJson(id)     (200 / 404)  |
|        • POST /api/v1/queue/*     -> sink_.enqueue(kind, body)   (202 / 429)  |
|   6) Attach `requestId` to ApiResponse -> emit `X-Request-Id:` on wire        |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Auth & Job Lookup Flow

```mermaid
flowchart TD
    REQ["ApiRequest"] --> RID["Extract safe X-Request-Id<br/>([A-Za-z0-9._-], &lt;= 64 chars)"]
    RID --> PATH{"Safe path?"}
    PATH -->|No| E400["400 Bad Request"]
    PATH -->|Yes| HEALTH{"/api/v1/health?"}
    HEALTH -->|Yes| OK200["200 OK"]
    HEALTH -->|No| AUTH["Check ALL api-key / X-Api-Key headers<br/>(constant-time)"]
    AUTH -->|0 found or any mismatch| E401["401 Unauthorized"]
    AUTH -->|All match| ROUTE{"Route"}
    ROUTE -->|"GET /api/v1/jobs/{id}"| JLOOKUP["sink_.jobStatusJson(id)"]
    JLOOKUP -->|Found| J200["200 Job JSON"]
    JLOOKUP -->|Empty / unknown| E404["404 Not Found"]
    ROUTE -->|"GET /api/v1/status"| S200["200 Status JSON"]
    ROUTE -->|"POST /api/v1/queue/*"| Q202["202 Queued / 429 Full"]
```

---

## 3. Detailed Component Design

### 3.1 `IApiJobSink::jobStatusJson()` (Backward-Compatible Seam)

In [HttpApiRouter.h](../libs/MediaCore/HttpApiRouter.h):

```cpp
/// @brief Return JSON status for a single job id, or empty string if unknown/expired.
[[nodiscard]] virtual std::string jobStatusJson(std::string_view jobId) const {
    (void)jobId;
    return {};
}
```

- Default implementation preserves compatibility with any existing `IApiJobSink` subclasses (`StubJobSink`, etc.).
- In [BoundedApiJobQueue.cpp](../libs/MediaCore/BoundedApiJobQueue.cpp), implement `jobStatusJson(std::string_view jobId)`:
  - Lock `mu_`.
  - Search `pending_` first -> `{"jobId":"...","kind":"...","state":"queued"}`.
  - Search `history_` next -> `{"jobId":"...","kind":"...","state":"completed"|"failed"}`.
  - Otherwise return `{}` (`404` from router).

### 3.2 `HttpApiRouter::verifyApiKey()` Fail-Closed All-Headers Check

In [HttpApiRouter.cpp](../libs/MediaCore/HttpApiRouter.cpp):

```cpp
bool HttpApiRouter::verifyApiKey(const ApiRequest& req, std::string_view expectedKey) noexcept {
    if (expectedKey.empty()) {
        return false;
    }
    bool sawAuthHeader{false};
    bool allMatch{true};
    for (const auto& h : req.headers) {
        if (tfm::file::equalsIgnoreCase(h.first, "api-key") ||
            tfm::file::equalsIgnoreCase(h.first, "x-api-key")) {
            sawAuthHeader = true;
            if (!constTimeEq(h.second, expectedKey)) {
                allMatch = false;
            }
        }
    }
    return sawAuthHeader && allMatch;
}
```

- No early return on first match, preventing timing leaks and duplicate-header bypasses.

### 3.3 `X-Request-Id` Correlation Header

- Add `std::string requestId{};` to `ApiResponse` in [HttpApiRouter.h](../libs/MediaCore/HttpApiRouter.h).
- Helper `extractRequestId(const ApiRequest& req)`:
  - Finds `X-Request-Id` (case-insensitive).
  - Accepts only non-empty values `<= 64U` chars strictly matching `[A-Za-z0-9._-]` (prevents CRLF/header injection).
- `HttpApiRouter::handle()` copies the sanitized ID into `resp.requestId` for **every** response (including `200`, `202`, `400`, `401`, `404`, `405`, `429`).
- `HttpApiRouter::formatHttpResponse()` emits `X-Request-Id: <id>\r\n` when `!resp.requestId.empty()`.

### 3.4 `GET /api/v1/jobs/{id}` Route

- Match prefix `"/api/v1/jobs/"` after auth check.
- Validate `jobId` is non-empty, `<= 64U` chars, and strictly `[A-Za-z0-9_-]`; otherwise return `400`.
- Non-`GET` returns `405`.
- Call `sink_.jobStatusJson(jobId)`: empty -> `404`, non-empty -> `200 application/json`.

---

## 4. Safety & Compliance Invariants

- **Zero Qt in `MediaCore`.**
- **Header-injection protection:** `X-Request-Id` strictly allow-listed to `[A-Za-z0-9._-]` (`<= 64` bytes).
- **Fail-closed constant-time auth:** Checks every auth header with no early exit on mismatch.
- **Backward compatibility:** Existing `IApiJobSink` subclasses compile unchanged; existing `/health`, `/status`, and `/queue/*` contracts preserved.
- **Strict `<cstdint>`/`<cstddef>` IWYU** and function names `< 30` chars.

---

## 5. Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `IApiJobSink::jobStatusJson()`, `ApiResponse::requestId`, fail-closed `verifyApiKey()`, `GET /api/v1/jobs/{id}`, and `X-Request-Id` echo | `MediaCore` builds cleanly with `0` warnings |
| **2** | Add tests in `TestHttpApiRouter.cpp` (queued/completed/failed/404 job lookup, duplicate matching & conflicting auth headers, valid/invalid/oversized `X-Request-Id`, CRLF rejection) | `TestMediaCore` passes `100%` |
| **3** | Run static checks (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_relative_paths.py --strict`) | `0` errors, `0` warnings |
| **4** | Mark P2 item done in [codebase_architecture_review.md](codebase_architecture_review.md) | `verify_relative_paths.py --strict` passes |
