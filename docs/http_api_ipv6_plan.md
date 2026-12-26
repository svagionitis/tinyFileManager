# Implementation Plan: IPv6 / Dual-Stack `getaddrinfo()` in `HttpApiServer`

> Related docs: [codebase_architecture_review.md](codebase_architecture_review.md)

## 1. Problem Statement

[HttpApiServer.cpp](../libs/MediaCore/HttpApiServer.cpp) currently hardcodes IPv4-only socket setup:

- `socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)`
- `inet_pton(AF_INET, host.c_str(), &addr.sin_addr)`
- `sockaddr_in` for `bind()` and `getsockname()`

As a result, `HttpApiServer::start()` fails on `::1`, `::`, bracketed `[::1]`, and hostnames such as `localhost`.

---

## 2. Target Architecture

### ASCII Diagram: Dual-Stack Bind Resolution

```
+-------------------------------------------------------------------------------+
|  HttpApiServer::start()                                                       |
|                                                                               |
|   1) Normalize host: empty -> "127.0.0.1"; strip optional '[' ... ']'         |
|   2) getaddrinfo(host, portStr, { AF_UNSPEC, SOCK_STREAM, IPPROTO_TCP,        |
|                                   AI_PASSIVE }, &res)                         |
|   3) Wrap `res` in RAII `std::unique_ptr<addrinfo, AddrInfoDeleter>`          |
|   4) Iterate resolved candidates:                                             |
|        a) socket(ai_family, ai_socktype, ai_protocol)                         |
|        b) SO_REUSEADDR = 1                                                    |
|        c) If ai_family == AF_INET6: IPV6_V6ONLY = (cfg.dualStack ? 0 : 1)     |
|        d) bind() + listen(s, 16) -> stop at first success                     |
|   5) getsockname() into `sockaddr_storage` to read bound port (AF_INET/INET6) |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Resolution & Bind Flow

```mermaid
flowchart TD
    IN["cfg.host (default 127.0.0.1) + cfg.port"] --> STRIP["Strip optional '[...]' brackets"]
    STRIP --> GAI["getaddrinfo(AF_UNSPEC, SOCK_STREAM, AI_PASSIVE)"]
    GAI -->|Error / null| FAIL["Return false"]
    GAI -->|Ok| LOOP["Try each addrinfo candidate"]
    LOOP --> SOCK["socket() + SO_REUSEADDR"]
    SOCK --> V6{"AF_INET6?"}
    V6 -->|Yes| OPT["setsockopt(IPV6_V6ONLY, 0 if dualStack else 1)"]
    V6 -->|No| BIND["bind() + listen(16)"]
    OPT --> BIND
    BIND -->|Ok| PORT["getsockname(sockaddr_storage) -> boundPort_"]
    BIND -->|Fail| CLOSE["closeNative() &amp; next candidate"]
    CLOSE -->|Exhausted| FAIL
```

---

## 3. Detailed Component Design

### 3.1 `HttpServerConfig` (Additive, Backward-Compatible)

In [HttpApiServer.h](../libs/MediaCore/HttpApiServer.h):

- Keep `std::string host{"127.0.0.1"};` unchanged so default behavior remains loopback-only IPv4.
- Add `bool dualStack{true};` — when binding an `AF_INET6` wildcard (`::`), clears `IPV6_V6ONLY` so both IPv6 and IPv4-mapped clients are accepted where supported by the OS.

### 3.2 POSIX & Winsock2 Headers & RAII

In [HttpApiServer.cpp](../libs/MediaCore/HttpApiServer.cpp):

- Add `#include <netdb.h>` under the `#else` (POSIX) branch (`ws2tcpip.h` already provides `getaddrinfo` / `freeaddrinfo` on Windows).
- Add a tiny RAII deleter:
  ```cpp
  struct AddrInfoDeleter final {
      void operator()(addrinfo* p) const noexcept {
          if (p != nullptr) {
              freeaddrinfo(p);
          }
      }
  };
  ```
- Helper `stripBrackets(std::string_view host)` strips matching outer `[` and `]` (e.g., `[::1]` -> `::1`).
- Helper `extractPort(const sockaddr_storage& ss)` reads `sin_port` for `AF_INET` and `sin6_port` for `AF_INET6` via `ntohs()`.

### 3.3 `IPV6_V6ONLY` Handling

- On `AF_INET6` sockets, apply `setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, &v6Only, sizeof(v6Only))` where `v6Only = cfg_.dualStack ? 0 : 1`.
- Treat failure of `setsockopt(IPV6_V6ONLY)` as non-fatal (some restricted kernels lock the sysctl), allowing `bind()` to proceed cleanly.

### 3.4 Testing Plan (`tests/MediaCoreTests/TestHttpApiRouter.cpp` or `TestHttpApiServer.cpp`)

- Bind `127.0.0.1:0` (existing IPv4 loopback regression).
- Bind `::1:0` (skipped gracefully if IPv6 loopback is unavailable on host OS).
- Bind `[::1]:0` (bracket-stripping path).
- Bind `localhost:0` (hostname resolution path).
- Invalid host `"not a valid host !!!"` returns `false` without leaking sockets or `addrinfo`.
- `dualStack = false` on `::1:0` succeeds cleanly.

---

## 4. Safety & Compliance Invariants

- **Zero Qt in `MediaCore`.**
- **Cross-platform POSIX + Winsock2** behind the existing `NativeSock` helpers.
- **RAII:** `addrinfo` freed deterministically via `std::unique_ptr<addrinfo, AddrInfoDeleter>`; sockets closed on every error path.
- **MISRA / CERT:** Explicit `static_cast` on `socklen_t` / `int` sizes; zero `std::regex`; strict `<cstdint>`/`<cstddef>` IWYU.
- **Backward compatibility:** Default `host = "127.0.0.1"` and `port = 7878U` unchanged.

---

## 5. Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Update `HttpServerConfig` (`dualStack`) and `HttpApiServer::start()` with `getaddrinfo()` + RAII | Builds cleanly on MSVC/POSIX with `0` warnings |
| **2** | Add IPv4, IPv6, bracketed `[::1]`, hostname `localhost`, and invalid-host tests | `TestMediaCore` passes `100%` |
| **3** | Run static checks (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_relative_paths.py --strict`) | `0` errors, `0` warnings |
| **4** | Mark item done in [codebase_architecture_review.md](codebase_architecture_review.md) | `verify_relative_paths.py --strict` passes |
