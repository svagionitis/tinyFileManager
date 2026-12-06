---
name: code-review
description: >-
  Use this skill to perform a dual-axis code review on diffs, evaluating safety standards compliance (MISRA/CERT/IWYU) and functional specification integrity across all current and future codebase modules.
---

# Dual-Axis Code Review

This skill performs a rigorous, multi-perspective code review across the **entire codebase**—enforcing standards on all existing libraries (`libs/FileCore`, `libs/MediaCore`, `libs/ScraperCore`, `libs/SyncCore`, etc.) as well as **any newly added or future libraries** in this repository.

It separates evaluation into two independent axes: **Standards & Safety** (MISRA/CERT compliance, architectural decoupling, code smells) and **Specification & Correctness** (subsystem requirements, wire protocol adherence, mathematical correctness).

---

## 1. Review Architecture

```
+-------------------------------------------------------------------------------+
|                       DUAL-AXIS CODE REVIEW ARCHITECTURE                      |
|                                                                               |
|   Diff / Working Tree (Any Current or Future Library in libs/*)              |
|         │                                                                     |
|         ├───► [Axis 1: Standards & Safety] ─────────────────────────┐         |
|         │       • MISRA C++:2023 & SEI CERT C++                     │         |
|         │       • IWYU & std:: fixed-width integer compliance       │         |
|         │       • Core Isolation (Zero Qt in ANY Core library)      ▼         |
|         │       • Zen of Simplicity (PEP 20: Flat, Explicit, 0-Drop)[Prioritized] |
|         │       • Fowler Code Smells (Primitive Obsession, etc.)    [ Findings  ] |
|         └───► [Axis 2: Spec & Subsystem Integrity] ────────────►[ Report    ] |
|                 • Subsystem specification & wire format integrity   ▲         |
|                 • Mathematical & numerical stability (Vision/Math)  │         |
|                 • Real-time & network path safety (0-heap noexcept) │         |
|                 • Cross-platform portability (Linux & Win32)        ┘         |
+-------------------------------------------------------------------------------+
```

```mermaid
flowchart TD
    subgraph Input["Input Diff"]
        D["Git Commit / Branch / Working Tree Diff<br/>(Existing or newly added libraries in libs/*)"]
    end

    subgraph Axis1["Axis 1: Standards & Safety"]
        A1["MISRA C++:2023 Rule 7.0.6<br/>(No implicit signed/unsigned conversions)"]
        A2["SEI CERT ERR55-CPP<br/>(Zero heap in noexcept network & real-time paths)"]
        A3["IWYU & &lt;cstdint&gt; Policy<br/>(Direct includes, std:: prefixes)"]
        A4["Core Isolation Rule<br/>(Zero Qt in any non-Qt library)"]
        A5["Zen of Simplicity (PEP 20)<br/>(Flat over nested, explicit over implicit, no silent errors)"]
        A6["Fowler Code Smells<br/>(Primitive Obsession, Feature Envy, Shotgun Surgery)"]
    end

    subgraph Axis2["Axis 2: Spec & Subsystem Correctness"]
        B1["Protocol & Wire Format<br/>(MQTT framing, NFO XML, JSON schemas)"]
        B2["Scraper & Network Spec<br/>(Rate limits, retries, bounded parsing)"]
        B3["File & Renamer Safety<br/>(Path traversal, atomic moves, sidecars)"]
        B4["Cross-Platform Portability<br/>(POSIX & Win32 filesystem/sockets)"]
    end

    subgraph Output["Review Synthesis"]
        R["Prioritized Review Findings:<br/>1. Blockers (Safety/Spec violations, Core Qt leakage)<br/>2. Warnings (Code smells, numeric stability)<br/>3. Suggestions (Performance, style)"]
    end

    D --> Axis1
    D --> Axis2
    Axis1 --> Output
    Axis2 --> Output
```

---

## 2. Universal Governance for New & Future Libraries

Any newly added library in `libs/` is immediately governed by these strict architectural rules:

1. **Default Classification (Core vs. Qt):**
   - By default, any new directory added under `libs/` is a **Core Library** unless its name explicitly ends with `Qt` (e.g. `libs/FooCore`, `libs/Foo`, `libs/Sensors`).
   - **Zero Qt Rule:** A Core library must have **zero Qt dependencies** (`#include <Q...>` is strictly prohibited). Qt usage must remain isolated within companion UI libraries (e.g. `libs/FooQt`).
2. **Standard Memory & Safety Baseline:**
   - Raw `new` or `delete` is strictly banned; RAII and smart pointers are mandatory.
   - Headers must use `#pragma once` and co-locate with `.cpp` in the same directory.
   - All integer types must use `<cstdint>` and explicit `std::` qualification (`std::uint8_t`, `std::int32_t`).
3. **High-Frequency & Real-Time Path Policy:**
   - Any function on network receive, protocol parsing, or frame-by-frame processing loops marked `noexcept` must be **100% free of dynamic heap allocations** (`std::string`, `std::vector`, `new`, `std::make_unique`). Dynamic allocation failure throws `std::bad_alloc`, which terminates the application (SEI CERT ERR55-CPP).

---

## 3. Review Axes Details

### Axis 1: Standards & Safety Compliance
Review the diff against the safety rules defined in [compliance.md](../../rules/compliance.md), [iwyu-cstdint.md](../../rules/iwyu-cstdint.md), [zen-principles.md](../../rules/zen-principles.md), and [verification-checklist.md](../../rules/verification-checklist.md):

1. **MISRA C++:2023 & SEI CERT C++ Rules:**
   - Any implicit signed/unsigned conversions? (Must use explicit `static_cast`).
   - Are Standard Library algorithms given exact matching `value_type` parameters?
   - **Zero-Heap in `noexcept` Paths (ERR55-CPP):** Functions on high-frequency paths (MQTT packet framing, `MqttCodec`, `FileClassifier`) marked `noexcept` must never perform dynamic heap allocations (`std::string`, `std::vector`, `new`).
   - Character operations must use locale-independent ASCII helpers (STR37-C).
2. **IWYU & Standard Type Qualification:**
   - Does every file directly include the headers it uses?
   - Are all fixed-width integer types preceded by `std::` (`std::uint8_t`, `std::int32_t`) with `#include <cstdint>`?
   - Is `std::size_t` preceded by `#include <cstddef>` or `<cstdint>`?
3. **Core Layer Decoupling (Strict Zero Qt in Core):**
   - Any `#include <Q...>` in a non-Qt library is an immediate blocker.
4. **Zen of Simplicity & Code Ergonomics (PEP 20 Applied):**
   - *Flat is better than nested:* Check for Arrow Anti-Pattern or deep indentation ($\ge 3$ levels); enforce guard clauses and early returns.
   - *Explicit is better than implicit:* Reject implicit conversions, hidden defaults, or boolean flag arguments (enforce strong enums and explicit constructors).
   - *Sparse is better than dense:* Reject compound side-effect expressions (`a[i++] = ++j`). Ensure logical blocks have breathing room.
   - *Errors never pass silently:* Ensure return statuses and `std::optional` results are checked (`[[nodiscard]]`), not dropped.
5. **Fowler Code Smells Baseline:**
   - *Primitive Obsession:* Are raw integers or floats passed instead of domain types (`ConfidenceScore`, `NormalizedCoord`, `PanSpeed`)?
   - *Feature Envy / Inappropriate Intimacy:* Does a processing class reach directly into private internals of models?
   - *Resource Management:* Are there raw `new` or `delete` calls instead of RAII containers/smart pointers?
6. **Untrusted Input, Complexity & Anti-Slop Checks:**
   - *Bounded Recursion:* Every recursive parser on untrusted input (NFO XML, scraper JSON, MQTT packets, renamer templates) must enforce an internal depth bound; `std::regex` is banned on untrusted payloads.
   - *Hot-Path Complexity:* Flag $O(n^2)$ scans/erasures in frame or packet loops and unredacted credentials/tokens in network logs or HTTP/SOAP responses.
   - *Anti-Slop Comments:* Flag comments that restate *what* the code does, reference the current chat/task, or introduce non-ASCII typography (`—`, `→`, `×`) in C++ files.

### Approach & Design Gate (New Components / Subsystems)
Run this gate whenever a diff introduces a new class, library, or subsystem—before nitpicking syntax:
- **Reuse over reinvention:** Search for existing helpers, transports, ring buffers, or value objects before adding new ones.
- **Clear ownership & lifetime:** Prefer RAII and deterministic ownership over manual liveness flags (`isAlive_`) or hand-tracked raw pointers.
- **Right-sized machinery:** Reject speculative abstractions, unused configurability, or single-use wrappers.
- **Root cause vs. symptom:** Fixes layered on top of fixes indicate a design flaw to correct rather than guard around.

### Axis 2: Subsystem Specification & Correctness
Review the diff against the specific subsystem's functional invariants:

1. **File Operations & Renamer (`libs/FileCore`):**
   - Are path traversal sequences (`..`), null bytes, and root escapes rejected?
   - Are associated sidecar files (`.nfo`, subtitles, artwork) moved atomically alongside primary media files?
   - Are dry-run previews guaranteed to perform zero filesystem mutations?
2. **Media & NFO Engine (`libs/MediaCore`):**
   - Are Kodi-compatible `.nfo` XML tags properly escaped and round-tripped without data loss?
   - Are SQLite catalog queries parameterized (no SQL injection)?
3. **Scrapers (`libs/ScraperCore`):**
   - Are API keys redacted from logs and error messages?
   - Are untrusted JSON/XML responses parsed with explicit depth and size limits?
4. **MQTT Sync (`libs/SyncCore`):**
   - Does `MqttCodec` decode variable-length headers with zero heap allocations and overflow checks?
   - Are sync conflict states deterministic and non-destructive?
5. **Cross-Platform Portability:**
   - Are platform-specific filesystem and socket implementations cleanly abstracted behind `IFileSystem` and `ITransport` (supporting Linux and Windows)?

---

## 4. Step-by-Step Review Procedure

1. **Pin the Baseline:**
   ```bash
   git diff main...HEAD
   # or for local uncommitted changes:
   git diff HEAD
   ```
2. **Inspect Axis 1 (Standards & Safety):**
   - Verify zero Qt includes in any core or newly added non-Qt modules.
   - Run compliance checker:
     ```bash
     python3 scripts/verify_iwyu_cstdint.py --files <changed_files>
     ```
3. **Inspect Axis 2 (Subsystem Specification):**
   - Validate mathematical, wire, or protocol invariants against module requirements.
4. **Generate Severity-Tiered Feedback:**
   - **Blocking** — must fix before merge: MISRA/CERT violations, dynamic allocations in `noexcept` paths, unbounded recursion or `std::regex` on untrusted input, Qt leakage into Core libraries, credential leaks, or protocol/wire corruption without spec sync.
   - **Suggestion** — design or quality improvement: Approach & Design Gate findings, Fowler code smells, $O(n^2)$ hot-path scans, missing `[[nodiscard]]`, missing Doxygen, or numerical stability improvements.
   - **Nit** — optional style/cosmetic feedback: `constexpr` opportunities, naming clarity, or anti-slop comment cleanup.
