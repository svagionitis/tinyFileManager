---
trigger: always_on
---

# Verification Checklist (Run Before Outputting Code)

Before presenting any C++17 code snippet or committing changes, internally verify against this checklist:
1. Did I use any raw `new` or `delete`? (If yes, rewrite using RAII/Smart Pointers).
2. Are headers using `#pragma once`? (Never use `#ifndef / #define` include guards).
3. Are header (`.h`) and implementation (`.cpp`) files co-located in the same directory?
4. Do all Core libraries maintain **zero Qt dependencies** (`#include <Q...>` is strictly banned in all non-Qt libraries: `FileCore`, `MediaCore`, `ScraperCore`, `SyncCore`, and any newly added Core library)?
5. Are all function names concise (strictly less than 30 characters)?
6. Does transport/filesystem code support both **Linux** (POSIX) and **Windows** (Win32 / Winsock2)?
7. Are all variables explicitly initialized using `{}` where possible?
8. Did I apply `[[nodiscard]]` to functions returning status or safety-critical data?
9. Are all public APIs documented with full Doxygen templates (`/// @brief`, `@details`, `@param`, `@return`)?
10. Does this code violate any MISRA/AUTOSAR rules (e.g., dynamic casting, implicit conversions)?
11. Did I write a failing test first if fixing a bug?
12. Does code compile with zero warnings under `-Wall -Wextra -pedantic` (`-Werror`) and `/W4` on MSVC, with hardening flags applied?
13. All the paths of the filenames in the docs should be relative (see [`relative-paths-docs.md`](relative-paths-docs.md)).
14. If there are diagrams involved, add both ASCII and mermaid diagrams.
15. Did I explicitly `#include <cstdint>` in every file using fixed-width integers, and are all integer types strictly qualified with `std::` (e.g., `std::uint8_t`, `std::int32_t`)?
16. Does the code adhere to **IWYU (Include-What-You-Use)**: directly including every header for symbols, types, or templates used, never relying on transitive/indirect includes, and using forward declarations in headers where pointer/reference usage suffices?
17. Do callables passed to STL algorithms (and iterator-range constructors) use the range's exact value_type, with any conversion made explicit inside project code?
18. Are functions marked `noexcept` on fast paths (MQTT packet framing, file classification, path scanning) completely free of heap allocations (`std::string`, `std::vector`, `new`, `std::make_unique`) to prevent `std::terminate` under memory exhaustion (CERT ERR55-CPP)?
19. Does the code adhere to the **Zen of Systems Engineering** (PEP 20 applied, see [`zen-principles.md`](zen-principles.md)): explicit over implicit, flat control flow via guard clauses, errors checked (`[[nodiscard]]`), and sparse, readable statements without compound side effects?
20. Do recursive parsers on untrusted inputs enforce an explicit internal depth bound, and is `std::regex` avoided on untrusted network/serial payloads (see [`compliance.md`](compliance.md))?
21. If bytes on the wire changed (framing, opcodes, checksums, packet fields), is the matching specification under `docs/protocols/` updated in the same change?
22. Are C++ inline comments concise, ASCII-only (`-`, `->`, `x`, `...`), focused on *why* (not *what*), and free of references to the current chat/task?
23. Did I enforce **Regression Prevention** (see [`regression-prevention.md`](regression-prevention.md)): audited blast radius, added permanent regression or characterization tests without weakening/disabling existing tests, preserved backward-compatible defaults, and verified the **full** CTest suite and applicable sanitizers pass?
24. For Tier 1 Core parsers, validators, codecs, and state machines, did I include **DO-178C-inspired MC/DC** independence test vectors for compound boolean guards and **fault-injection** tests for fallible I/O/network steps (see [`.agents/skills/mcdc-verification/SKILL.md`](../skills/mcdc-verification/SKILL.md))?

