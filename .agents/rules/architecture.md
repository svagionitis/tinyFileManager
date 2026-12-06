---
trigger: always_on
---

# Architecture & Layer Boundaries

## 1. Multi-Subsystem Tiered Architecture

The repository enforces a strict, modular tiered architecture across all current (`FileCore`, `MediaCore`, `ScraperCore`, `SyncCore`) and **any future libraries** added to the codebase:

```
+-------------------------------------------------------------------------------+
|                       REPOSITORY LAYER BOUNDARIES                             |
|                                                                               |
|   [Tier 3: Presentation / Applications] (apps/cli, apps/tui, apps/gui-qt)     |
|         │                                                                     |
|         ▼                                                                     |
|   [Tier 2: Qt6 Adapters] (libs/*Qt: FileManagerQt...)                         |
|         │                                                                     |
|         ▼                                                                     |
|   [Tier 1: Core / Domain Libraries] (libs/*: FileCore, MediaCore,             |
|         │  ScraperCore, SyncCore)                                             |
|         │  • Pure C++17, minimum external dependencies                        |
|         │  • ZERO Qt dependencies (#include <Q...> is strictly BANNED)        |
|         │  • Zero-heap fast paths (CERT ERR55-CPP)                            |
|         ▼                                                                     |
|   [OS / Storage / Network Layer] (std::filesystem, POSIX/Win32 sockets, TLS)  |
+-------------------------------------------------------------------------------+
```

```mermaid
flowchart TD
    subgraph Tier3["Tier 3: Applications"]
        CLI["apps/cli (tfm-cli)"]
        TUI["apps/tui (tfm-tui)"]
        GUI["apps/gui-qt (tfm-gui Qt6)"]
    end

    subgraph Tier2["Tier 2: Qt6 Adapters"]
        QT1["libs/FileManagerQt"]
        QT_FUTURE["Future *Qt Adapters"]
    end

    subgraph Tier1["Tier 1: Core Libraries (Strictly Zero Qt)"]
        C1["libs/FileCore (Scan, Hash, Rename, Tasks)"]
        C2["libs/MediaCore (Models, NFO, Probe, Catalog)"]
        C3["libs/ScraperCore (SPI, TMDb/TVDb, Meta-Scraper)"]
        C4["libs/SyncCore (MQTT v3.1.1 Sync & Conflicts)"]
        C_FUTURE["Any Future libs/&lt;NewModule&gt;"]
    end

    subgraph Platform["OS / Storage / Network Abstraction"]
        HW1["Filesystem (POSIX / Win32 std::filesystem)"]
        HW2["Network (POSIX Sockets / Winsock2 + TLS)"]
    end

    CLI --> Tier1
    TUI --> Tier1
    GUI --> Tier2
    Tier2 --> Tier1
    Tier1 --> Platform
```

---

## 2. Universal Governance for Current & Future Libraries

1. **Automatic Classification Rule:**
   - Any library created under `libs/` that does **not** end in `Qt` is automatically classified as a **Core Library** (e.g. `libs/FileCore`, `libs/MediaCore`, `libs/ScraperCore`, `libs/SyncCore`).
   - **Zero Qt Policy:** Core libraries must **never** include Qt headers (`#include <Q...>`). They must be pure C++17, decoupled from any GUI framework, and consumable by any client (CLI, Qt6, daemon, external tools).
   - Any Qt integration must be isolated in a companion module ending with `Qt` (e.g. `libs/FileManagerQt`).
2. **Co-located File Organization:**
   - Headers (`.h`) and implementations (`.cpp`) must reside in the same directory. Never create split `include/` and `src/` subdirectories.
3. **Modular CMake & Security Hardening:**
   - Every library has its own `CMakeLists.txt` and must apply `apply_compiler_flags` from `cmake/CompilerFlags.cmake` (`-Wall -Wextra -pedantic -Werror`, `/W4`, `-Wconversion`, `-fstack-protector-strong`, and sanitizers).
4. **Header Guards:**
   - Always use `#pragma once` as the first non-comment line. Never use legacy `#ifndef / #define` guards.
5. **Cross-Platform Portability:**
   - All filesystem, network, TLS, and process drivers must compile and run cleanly on both **Linux** (POSIX) and **Windows** (Win32 / Winsock2). Platform-specific branches must be cleanly encapsulated behind abstract interfaces (e.g. `IFileSystem`, `ITransport`, `IHttpClient`).
6. **Wire-Protocol & Schema Spec Sync:**
   - Any change that alters bytes on the wire or persisted schemas (MQTT sync topics/payloads, NFO XML schema, SQLite migrations) must update the corresponding specification under `docs/protocols/` in the same change. Refactors that preserve layout do not require a spec update.

---

## 3. Concurrency, Streaming & Real-Time Invariants

1. **Background Task Execution:**
   - Scanning, hashing, scraping, renaming, and MQTT synchronization run on bounded worker pools with cooperative cancellation and progress callbacks.
2. **Outbound Rate Limiting & Pacing:**
   - Scraper HTTP requests and MQTT sync publishes are dispatched through bounded pacing/rate-limiter queues respecting provider API quotas and broker limits.
3. **Zero Dynamic Allocation on Fast Paths (CERT ERR55-CPP):**
   - High-frequency paths (MQTT packet framing/decoding, file extension/classifier matching, path token scanning) marked `noexcept` must not perform dynamic heap allocations (`std::string`, `std::vector`, `new`, `std::make_unique`). Operate strictly on `std::string_view`, stack arrays, or pre-allocated buffers.

---

## 4. Abstraction & Layer Boundaries

1. **Program to Abstractions:**
   - Encapsulate lower-level mechanics (sockets, TLS, HTTP, filesystem syscalls, SQLite handles) inside seam interfaces (`IFileSystem`, `ITransport`, `IHttpClient`, `IMediaProbe`, `ICatalogStore`).
   - Expose clean domain entities and value objects to upper layers.
2. **Strict Layer Boundary Hierarchy:**
   - Each layer may only communicate with its immediate neighbor directly below it. UI components must interact through adapter objects, never accessing raw transport descriptors or private internals.
3. **Member Visibility:**
   - Keep all fields and helper functions private unless external exposure is explicitly required by interface contracts. Treat visibility changes as breaking design modifications.

---

## 5. Error Handling & Language Restrictions

1. **No Exceptions in Critical Paths:**
   - Core library operations, packet/XML parsers, and sync loops must not throw exceptions. Report errors via `bool`, `std::optional`, or error status codes.
2. **`noexcept` Specification:**
   - Mark all non-throwing operations as `noexcept` (especially destructors, move operations, and invariant-checked accessors).
3. **No C-Style Casts:**
   - Always use explicit C++ casts (`static_cast`, `const_cast`). C-style casts `(Type)val` are strictly banned.
4. **Atomic Expressions:**
   - Avoid compound expressions with side effects (e.g. `arr[i++] = ++j;`). Keep expressions simple and atomic.
