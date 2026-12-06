---
name: new-protocol-lib
description: >-
  Use this skill to scaffold a new zero-Qt C++17 Core protocol library under libs/ with CMakeLists.txt, co-located headers/sources, strong value objects, ITransport seam, GTest target, and docs/protocols/ spec stub.
---

# Scaffold a New Core Protocol Library

Use this skill whenever adding a new hardware, serial, or network protocol library under `libs/` so it conforms to [architecture.md](../../rules/architecture.md), [domain-modeling.md](../../rules/domain-modeling.md), [compliance.md](../../rules/compliance.md), and [iwyu-cstdint.md](../../rules/iwyu-cstdint.md) from day one.

---

## 1. Required Inputs (Ask Before Writing Files)

Confirm these four parameters with the user before scaffolding:
1. **Library name** (PascalCase, not ending in `Qt`, e.g., `SyncCore`, `ScraperCore`).
2. **Namespace** (e.g., `tfm::sync` or `tfm::scraper`).
3. **Transport & framing model** (`ITransport` serial/TCP/UDP, binary fixed-length, delimited text, or TLV/BER).
4. **Protocol specification reference** (wire format doc or spec version to seed `docs/protocols/<name>.md`).

---

## 2. Target Directory Layout

Headers (`.h`) and implementations (`.cpp`) are strictly **co-located**—never create split `include/` and `src/` subdirectories.

```text
libs/<Name>/
  CMakeLists.txt             # STATIC library + apply_compiler_flags + zero Qt
  <Name>ValueObjects.h       # Strongly-typed domain values (no Primitive Obsession)
  <Name>Types.h              # Frame/command enums, error codes, constants
  <Name>Parser.h             # Pure C++17 noexcept zero-heap parser
  <Name>Parser.cpp
  <Name>Builder.h            # Frame serializer
  <Name>Builder.cpp
  <Name>Device.h             # High-level controller using ITransport seam
  <Name>Device.cpp
tests/<Name>/
  CMakeLists.txt             # GTest target linked against <Name> and TestSupport
  Test<Name>Parser.cpp       # Positive, malformed, truncation, and zero-heap tests
docs/protocols/
  <name>.md                  # Wire-protocol specification stub
```

---

## 3. Mandatory Contracts

1. **Zero Qt Isolation:** `#include <Q...>` is strictly banned anywhere under `libs/<Name>/`. Any Qt adapter must live in a separate `libs/<Name>Qt/` library.
2. **CMake Hardening:** Apply `apply_compiler_flags(<Name>)` from `cmake/CompilerFlags.cmake` and declare `target_include_directories(<Name> PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})`. Register `add_subdirectory(libs/<Name>)` in root `CMakeLists.txt`.
3. **Header Hygiene:** Begin every `.h` with `#pragma once`, directly `#include <cstdint>` / `<cstddef>` for fixed-width integers (`std::uint8_t`, `std::size_t`), and initialize all fields with `{}`.
4. **Fast-Path & Untrusted-Input Safety:**
   - Parser/receive functions marked `noexcept` must perform zero heap allocations (CERT ERR55-CPP).
   - Never use `std::regex` on untrusted wire payloads; enforce internal depth bounds on any recursive decode.
   - Order packet/value struct fields largest-alignment-first.
5. **Hardware-Free Test Seam:** Inject `ITransport` into `<Name>Device` so `tests/<Name>/` runs deterministically without hardware.

---

## 4. Post-Scaffold Verification

Run all four checks before reporting completion:

```bash
python3 scripts/verify_iwyu_cstdint.py libs/<Name> --strict
python3 scripts/verify_function_lengths.py libs/<Name>
python3 scripts/verify_relative_doc_paths.py --files docs/protocols/<name>.md --strict
ctest --test-dir build -R "<Name>" --output-on-failure
```
