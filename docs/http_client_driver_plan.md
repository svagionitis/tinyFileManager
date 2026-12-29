# Implementation Plan: Production Cross-Platform `IHttpClient` Driver (*Implemented*)

> Parent roadmap: [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md) (Section 2.8) | Related: [imgui_scraper_app_plan.md](imgui_scraper_app_plan.md) | [scraper_security_hardening_plan.md](scraper_security_hardening_plan.md) | [scraper_resiliency_plan.md](scraper_resiliency_plan.md)

Detailed plan for implementing the first real, cross-platform HTTP/TLS driver satisfying [IHttpClient](../libs/ScraperCore/IHttpClient.h) so `apps/cli`, `apps/tui`, `apps/gui-qt`, and the planned `apps/scraper-imgui` can execute live queries against all 32 built-in providers, `TraktAuth`, `TraktSyncClient`, `ActorThumbCache`, `KodiRpcClient`, and `MediaServerRefresh`.

---

## 1. Current State & Exact Gap

| Component | Current State | Gap |
| :--- | :--- | :--- |
| [IHttpClient.h](../libs/ScraperCore/IHttpClient.h) | Defines `HttpRequest` (`url`, `headers`, `maxBodyBytes`, `timeoutMs`), `HttpResponse` (`body`, `retryAfterSec`, `statusCode`), `get()`, and `post()`. | No concrete production implementation exists anywhere in `libs/` or `apps/`. |
| [CliAppScrape.cpp](../apps/cli/CliAppScrape.cpp) | Defines `CliNullHttpClient` returning `false`. | Live CLI scraping commands have no real transport. |
| `apps/tui`, `apps/gui-qt` | Expose `setHttpClient(IHttpClient*)` defaulting to `nullptr`. | Never wired in production `main()` / startup paths. |
| [ScraperUtils.h](../libs/ScraperCore/ScraperUtils.h) | Provides `validateBaseUrl(url, allowPrivate)` and `parseRetryAfterMs(headerVal)`. | Literal-IP/scheme SSRF check only; no DNS rebinding guard on resolved socket IPs. |
| `KodiRpcClient`, `MediaServerRefresh` | Issue requests to user-configured LAN/loopback media servers. | Must opt into private/loopback targets via a separate configured client instance or additive flag. |

---

## 2. Backend Selection & Trade-Offs

| Option | Pros | Cons | Decision |
| :--- | :--- | :--- | :--- |
| **`libcurl` (Linux + Windows optional)** | Single battle-tested TLS/HTTP2/redirect/IPv6/proxy stack; explicit `CURLOPT_RESOLVE` IP pinning defeats DNS rebinding; exact streaming `CURLOPT_WRITEFUNCTION` enforces `maxBodyBytes`. | External dependency (`libcurl4-openssl-dev` / vcpkg `curl`). | **Recommended primary backend** behind `TFM_ENABLE_CURL` (Linux default when available, optional on Windows). |
| **WinHTTP (Windows native)** | Zero extra DLLs on Windows; uses OS Schannel TLS + system proxy settings; clean Win32 API. | Windows-only; requires careful manual redirect handling to validate each hop against SSRF. | **Recommended native Windows backend** behind `TFM_ENABLE_WINHTTP` (auto-selected on Windows when `TFM_ENABLE_CURL=OFF`). |
| **Custom POSIX/Win32 socket + TLS** | Full control. | Writing/auditing HTTP/1.1 + TLS/X.509 from scratch is high risk and unnecessary. | **Rejected.** |

Both backends sit behind one pure C++17 factory and shared helper layer with **zero Qt dependencies** and **zero changes to any of the 32 scrapers**.

---

## 3. Target Architecture

### ASCII Diagram: `IHttpClient` Driver Stack

```
+-------------------------------------------------------------------------------+
|                     TIER 3 CALLERS (cli / tui / gui-qt / imgui)               |
|  • Public scraper client:  allowPrivate = false (SSRF + DNS pinning ON)       |
|  • Local server client:    allowPrivate = true  (Kodi/Jellyfin/Plex LAN)      |
+-------------------------------------------------------------------------------+
                                       │
                                       ▼
+-------------------------------------------------------------------------------+
|                     libs/ScraperCore (Zero Qt, Pure C++17)                    |
|                                                                               |
|  [IHttpClient]  (unchanged vtable ABI)                                        |
|    • HttpClientConfig (allowPrivate, maxRedirects, caBundlePath, userAgent,   |
|                        followRedirects, onLogCallback)                        |
|    • HttpClientFactory::createDefault(config) -> std::unique_ptr<IHttpClient> |
|                                                                               |
|  [Shared Transport Policy Helpers] (HttpClientUtils.{h,cpp})                  |
|    • parseHttpUrlHostPort() -> scheme, host, port, path                       |
|    • isBlockedIpAddr(sockaddr) -> IPv4/IPv6/v4-mapped loopback/RFC1918/LL     |
|    • validateRedirectHop() -> scheme, userinfo, host, maxRedirects            |
|    • parseRetryAfterHeader() -> reuses ScraperUtils::parseRetryAfterMs()      |
|    • sanitizeHeaderLine() -> strips CR/LF (header injection guard)            |
|                                                                               |
|         ┌────────────────────────────┴────────────────────────────┐           |
|         ▼                                                         ▼           |
|  [CurlHttpClient] (Linux + opt. Win)                     [WinHttpClient]      |
|  • Guarded by TFM_ENABLE_CURL                            • Guarded by WIN32   |
|  • CURLOPT_RESOLVE IP pinning                            • Manual redirects   |
|  • Schannel/OpenSSL cert verify                          • Schannel verify    |
|  • Streaming maxBodyBytes cap                            • Bounded read loop  |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Request Execution & SSRF Defense Flow

```mermaid
flowchart TD
    REQ["HttpRequest (GET or POST)"] --> HDR["Sanitize headers (reject CR/LF)<br/>Clamp timeoutMs &amp; maxBodyBytes"]
    HDR --> URL["validateBaseUrl(url, allowPrivate)"]
    URL -->|Blocked| FAIL["Return false, statusCode = 0<br/>Emit redacted log"]
    URL -->|Ok| DNS["Resolve hostname once (getaddrinfo)<br/>Filter blocked IPs if !allowPrivate"]
    DNS -->|All blocked / fail| FAIL
    DNS -->|Pinned IP| TX["Connect with TLS verification ON<br/>(Pin IP via CURLOPT_RESOLVE / connect)"]
    TX --> REDIR{"3xx Redirect?"}
    REDIR -->|Yes &amp; hops &lt; max| HOP["Re-check target URL + DNS<br/>Strip Authorization on cross-origin"]
    HOP --> DNS
    REDIR -->|Yes &amp; limit hit| FAIL
    REDIR -->|No| BODY["Stream body into outResp.body<br/>Abort if bytes &gt; maxBodyBytes"]
    BODY --> RA["Parse Retry-After -> outResp.retryAfterSec<br/>(if HTTP 429 or 503)"]
    RA --> LOG["Emit redacted log (method, host, status, ms, bytes)"]
    LOG --> OK["Return true + HttpResponse"]
```

---

## 4. API & File Layout (`libs/ScraperCore/`)

Keep [IHttpClient.h](../libs/ScraperCore/IHttpClient.h) binary- and source-compatible with all existing callers and test mocks. Add only:

```
libs/ScraperCore/
├── HttpClientConfig.h          # HttpClientConfig + HttpLogEvent + makeDefaultHttpClient()
├── HttpClientUtils.h/.cpp      # URL host/port split, CR/LF header guard, IP/sockaddr SSRF
│                               # classifier, redirect helper, Retry-After header extractor
├── CurlHttpClient.h/.cpp       # libcurl backend (compiled when TFM_ENABLE_CURL=ON)
├── WinHttpClient.h/.cpp        # WinHTTP backend (compiled on WIN32 when TFM_ENABLE_WINHTTP=ON)
└── NullHttpClient.h            # Reusable offline/disabled fallback (replaces ad-hoc CliNullHttpClient)
```

### `HttpClientConfig` (Additive)

```cpp
struct HttpLogEvent final {
    std::string_view method{};    ///< "GET" or "POST".
    std::string_view host{};      ///< Target host only (no query string / secrets).
    std::uint16_t statusCode{0U}; ///< HTTP status (0 on transport error).
    std::uint32_t elapsedMs{0U};  ///< Wall-clock duration in milliseconds.
    std::size_t bodyBytes{0U};    ///< Received body bytes.
    std::string_view error{};     ///< Static short reason on failure.
};

struct HttpClientConfig final {
    std::string userAgent{"tinyFileManager/0.1"};
    std::string caBundlePath{};           ///< Optional custom CA bundle path.
    std::uint32_t maxRedirects{5U};       ///< Hard cap on 3xx hops (clamped <= 10).
    std::uint32_t defaultTimeoutMs{10000U};
    std::size_t hardMaxBodyBytes{64U * 1024U * 1024U}; ///< Absolute ceiling (64 MiB).
    bool allowPrivateTargets{false};      ///< False for public scrapers; true for LAN servers.
    bool verifyTls{true};                 ///< Always true in production; test opt-out only.
    std::function<void(const HttpLogEvent&)> onLog{};
};
```

### Factory

```cpp
[[nodiscard]] std::unique_ptr<IHttpClient> makeHttpClient(const HttpClientConfig& config);
```

- Returns `CurlHttpClient` when `TFM_ENABLE_CURL=ON`.
- Else returns `WinHttpClient` on Windows when `TFM_ENABLE_WINHTTP=ON`.
- Else returns `nullptr` (callers fall back to `NullHttpClient` and report `ScraperError::NetworkError` / `NoHttpClient`).

---

## 5. Security & Safety Invariants

1. **Header injection guard (CRLF):** Reject or drop any header name/value containing `\r`, `\n`, or `\0` before passing to `libcurl` or `WinHTTP`.
2. **DNS rebinding defense (single resolution + IP pinning):**
   - Resolve the target hostname via `getaddrinfo()` (POSIX/Win32).
   - When `allowPrivateTargets == false`, reject **every** address classified as blocked:
     - IPv4: `0.0.0.0/8`, `10.0.0.0/8`, `100.64.0.0/10`, `127.0.0.0/8`, `169.254.0.0/16`, `172.16.0.0/12`, `192.168.0.0/16`, `224.0.0.0/4`, `240.0.0.0/4`.
     - IPv6: `::/128`, `::1/128`, `fc00::/7`, `fe80::/10`, `ff00::/8`, and IPv4-mapped `::ffff:a.b.c.d` checked against the IPv4 rules above.
   - Pin the validated numeric IP (`CURLOPT_RESOLVE` in `libcurl`, with `CURLOPT_PROXY` cleared so ambient proxies cannot bypass pinning) while preserving the original hostname for TLS SNI and certificate validation.
3. **Manual redirect validation:**
   - Disable automatic redirect following (`CURLOPT_FOLLOWLOCATION = 0L` / `WINHTTP_DISABLE_REDIRECTS`).
   - Loop up to `maxRedirects` (hard ceiling `10`), resolving relative `Location` headers safely, re-running `validateBaseUrl()` + DNS pinning on every hop, and rejecting scheme downgrades (`https -> http`).
   - Strip sensitive headers (`Authorization`, `X-Api-Key`, `Api-Key`, `Cookie`, `trakt-api-key`) on cross-origin redirects.
4. **Hard body size cap:** Enforce `effMax = min(req.maxBodyBytes, config.hardMaxBodyBytes)` inside the streaming write callback (never buffer the full response before checking length). Abort immediately on overflow with `statusCode = 0`.
5. **TLS verification & timeouts:** Enable peer + host verification unconditionally when `verifyTls == true`; set both connect timeout and total request timeout from `req.timeoutMs` (clamped `[500, 120000]`).
6. **Zero secret leakage:** `HttpLogEvent` logs only `method`, `host`, `statusCode`, `elapsedMs`, `bodyBytes`, and static error reason — never full URL query strings, headers, or bodies.
7. **Thread safety:** Each `get()` / `post()` call uses its own easy handle (`CURL*`) or per-request `HINTERNET` handle (RAII-wrapped via `std::unique_ptr` with custom deleter — no raw `new`/`delete`). `CURL_GLOBAL_DEFAULT` initialized once via `std::call_once`.
8. **Zero-heap fast checks:** `isBlockedIpAddr()` and `hasCrlfOrNul()` are `noexcept` and allocation-free.
9. **Separate client for LAN servers:** Wire `KodiRpcClient` and `MediaServerRefresh` with `allowPrivateTargets = true` explicitly; keep all public scraper providers on `allowPrivateTargets = false`.

---

## 6. CMake & Dependency Integration

Add opt-in options in root [CMakeLists.txt](../CMakeLists.txt) and [Dependencies.cmake](../cmake/Dependencies.cmake):

| Option | Default | Effect |
| :--- | :--- | :--- |
| `TFM_ENABLE_CURL` | `AUTO` | Autodetects `CURL` via `find_package(CURL QUIET)` (`ON` fails if missing, `OFF` disables explicitly) and compiles `CurlHttpClient.{h,cpp}` with `-DTFM_HAS_CURL=1`. |
| `TFM_ENABLE_WINHTTP` | `ON` on `WIN32`, `OFF` elsewhere | Links `winhttp` and `ws2_32`, compiles `WinHttpClient.{h,cpp}` with `-DTFM_HAS_WINHTTP=1`. |

- Keep `-DTFM_ENABLE_CURL=OFF` builds strictly dependency-free (POSIX/Linux offline CI and tests continue passing identically).
- Apply `apply_compiler_flags(ScraperCore)` and `enforce_zero_qt(ScraperCore)` unchanged.
- Wrap `<curl/curl.h>` as `SYSTEM` include so third-party headers never break `-Werror`.

---

## 7. Tier 3 Wiring (`cli`, `tui`, `gui-qt`, `scraper-imgui`)

| Client | Wiring |
| :--- | :--- |
| **`apps/cli/main.cpp`** | Construct `std::unique_ptr<IHttpClient>` via `makeHttpClient(pubCfg)` (falling back to `NullHttpClient` if unavailable) and call `app.setHttpClient(http.get())`. |
| **`apps/tui/main.cpp`** | Same `makeHttpClient(pubCfg)` wiring; route `onLog` to TUI redacted status/log ring if enabled. |
| **`apps/gui-qt/main.cpp`** | Same `makeHttpClient(pubCfg)` wiring; forward `HttpLogEvent` into `TrafficInspectorWidget`. |
| **`apps/scraper-imgui/main.cpp`** | Pass `makeHttpClient(pubCfg)` into `ScraperUiWorker` (or `NullHttpClient` when `--offline`). |
| **LAN servers (`KodiRpcClient`, `MediaServerRefresh`)** | Dedicated `makeHttpClient(lanCfg)` with `allowPrivateTargets = true`. |

---

## 8. Verifiable Implementation Steps

Each step follows `Step -> verify: [check]`:

1. **`HttpClientConfig.h`, `NullHttpClient.h`, and `HttpClientUtils.{h,cpp}`:**
   - Implement URL host/port parser, CRLF/NUL header guard, `noexcept` zero-heap IPv4/IPv6/v4-mapped SSRF classifier, redirect resolver, and `Retry-After` parser wrapper.
   - Verify: unit tests in `tests/ScraperCoreTests/TestHttpClientUtils.cpp` covering every IP range, v4-mapped IPv6, CRLF headers, relative/cross-origin redirects, and `ZeroHeapGuard`.
2. **CMake options (`TFM_ENABLE_CURL`, `TFM_ENABLE_WINHTTP`):**
   - Update root `CMakeLists.txt`, `cmake/Dependencies.cmake`, and `libs/ScraperCore/CMakeLists.txt`.
   - Verify: both `TFM_ENABLE_CURL=OFF` and `TFM_ENABLE_CURL=ON` configure and build with zero warnings under `-Werror`.
3. **`CurlHttpClient.{h,cpp}` (Linux + optional Windows):**
   - Implement RAII `CURL*` handle management, `std::call_once` global init, `getaddrinfo` + `CURLOPT_RESOLVE` IP pinning, manual redirect loop, streaming `maxBodyBytes` abort, `Retry-After` header callback, and redacted `onLog`.
   - Verify: loopback HTTP test server tests (`allowPrivateTargets = true`) verifying GET, POST body, custom headers, `429 Retry-After`, `maxBodyBytes` abort, redirect cap, cross-origin `Authorization` strip, timeout, and SSRF rejection (`allowPrivateTargets = false` blocking `127.0.0.1`).
4. **`WinHttpClient.{h,cpp}` (Windows native):**
   - Implement RAII `HINTERNET` wrappers, Schannel TLS verify, manual redirects, `Retry-After`, bounded read loop, and redacted `onLog`.
   - Verify: Windows CI/build compiles cleanly under `/W4 /WX` and passes the same loopback suite.
5. **Tier 3 wiring (`apps/cli`, `apps/tui`, `apps/gui-qt`):**
   - Replace `CliNullHttpClient` with shared `NullHttpClient`; inject `makeHttpClient()` in each `main.cpp`.
   - Verify: existing CLI/TUI/Qt tests remain green; `tfm-cli scraper doctor` reports real reachability when online and `NoHttpClient`/`Unreachable` when offline.
6. **Full regression & compliance gate:**
   - Verify: full `ctest --test-dir build --output-on-failure`, `./scripts/ci_sanitize_runner.sh asan ubsan tsan`, `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.

---

## 9. Edge-Case & Security Test Matrix

| Area | Case | Expected Result |
| :--- | :--- | :--- |
| **SSRF / DNS** | `http://127.0.0.1:8080`, `[::1]`, `[::ffff:169.254.169.254]` with `allowPrivate=false` | Rejected (`false`, `statusCode=0`) before `connect()` |
| **SSRF / DNS** | Public hostname resolving to `10.0.0.5` with `allowPrivate=false` | Blocked after `getaddrinfo()` |
| **SSRF / Redirect** | Public URL returning `302 Location: http://127.0.0.1/secret` | Blocked on hop 1 |
| **Redirect Auth** | Cross-origin `302` with `Authorization` / `X-Api-Key` header | Sensitive headers stripped on follow-up request |
| **Redirect Scheme** | `https://a.example` -> `302 http://a.example` | Rejected (scheme downgrade) |
| **Redirect Loop** | Chain exceeding `maxRedirects` | Rejected (`false`, `statusCode=0`) |
| **Headers** | Header value containing `\r\nX-Injected: 1` | Rejected/stripped |
| **Body Cap** | Response stream larger than `maxBodyBytes` | Aborted mid-stream (`false`, `statusCode=0`) |
| **Retry-After** | `429` with `Retry-After: 12` | `outResp.statusCode == 429`, `outResp.retryAfterSec == 12` |
| **Logging** | URL containing `?api_key=SECRET` | `HttpLogEvent::host` contains host only; no secret emitted |
| **Concurrency** | 8 threads issuing simultaneous `get()` / `post()` | Zero races under TSan |

---

## 10. Out of Scope / Deferred

- **HTTP/2 connection pooling across calls:** Per-request handles are simple and thread-safe; add a bounded pool later only if profiling shows handshake overhead.
- **SOCKS5 / authenticated proxy UI:** Deferred; `libcurl` and `WinHTTP` inherit standard OS/env proxy settings.
- **Certificate pinning per provider:** Standard system CA trust store validation is used.
