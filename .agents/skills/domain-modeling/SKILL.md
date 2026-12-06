---
name: domain-modeling
description: >-
  Use this skill to model domain concepts into strongly-typed C++17 entities, enforce ubiquitous language, and eliminate Primitive Obsession across all current and future codebase libraries.
---

# Domain Modeling & Ubiquitous Language

This skill establishes a disciplined, type-driven domain modeling workflow that applies universally across the **entire codebase**—including all existing libraries (`libs/FileCore`, `libs/MediaCore`, `libs/ScraperCore`, `libs/SyncCore`, etc.) as well as **any future or newly added libraries** in this repository.

It actively translates protocol specifications, algorithm semantics, and business logic into strongly-typed C++17 entities, maintains a unified ubiquitous language, and eliminates **Primitive Obsession** while adhering strictly to MISRA C++:2023 and SEI CERT C++ safety standards.

---

## 1. Core Principles

1. **Eliminate Primitive Obsession:**
   - Raw primitives (`std::uint8_t`, `int`, `float`, `double`, `std::string`) must never be passed freely across domain or API boundaries.
   - Wrap raw values into strongly-typed value objects with domain semantics and invariant checks.
2. **Make Illegal States Unrepresentable:**
   - Enforce domain invariants upon construction. If a value is invalid, reject it immediately or make out-of-range states unconstructible.
3. **Zero Dynamic Allocation (CERT ERR55-CPP):**
   - Invariants and value objects on real-time loops, packet parsers, and network discovery paths must be `noexcept` and execute with zero heap allocations. Use `std::string_view`, stack arrays, or pre-allocated buffers.
4. **Explicit Typing & Conversions (MISRA C++:2023 Rule 7.0.6 & SEI CERT INT31-C):**
   - Fixed-width integers must explicitly include `<cstdint>` and use `std::` qualification.
   - Conversions between units, coordinate frames, or integer ranges must be explicit, clamped, and range-verified via `static_cast`.

---

## 2. Onboarding New Libraries & Future Domains

Whenever a new library or module is added to `libs/`, this domain modeling protocol must be applied from day one:

```
+-------------------------------------------------------------------------------+
|                    NEW LIBRARY DOMAIN ONBOARDING PROTOCOL                     |
|                                                                               |
|   New Library (`libs/<Name>`)                                                 |
|         │                                                                     |
|         ▼                                                                     |
|   1. Classify Architectural Tier                                              |
|         ├── Core Library (Default): Zero Qt, pure C++17, zero-heap paths      |
|         └── UI Adapter (`*Qt`): Qt signals/slots wrapping Core value types    |
|         │                                                                     |
|         ▼                                                                     |
|   2. Extract Domain Concepts & Ubiquitous Language                           |
|         • Identify domain nouns, measurements, units, and ranges              |
|         • Forbid raw primitives (e.g. wrap angles, IDs, baud rates, tokens)   |
|         │                                                                     |
|         ▼                                                                     |
|   3. Enforce Invariants in C++17 Types                                        |
|         • Construction validation with explicit constexpr constructors        |
|         • No implicit conversion operators                                    |
|         • `[[nodiscard]] noexcept` state queries                              |
+-------------------------------------------------------------------------------+
```

```mermaid
flowchart TD
    A["New Library Added: libs/&lt;NewModule&gt;"] --> B{"Determine Architecture Tier"}
    B -->|Ends with 'Qt'| C1["UI Adapter: Wraps Core types with Qt signals/slots"]
    B -->|Non-Qt (Default)| C2["Core Library: Strict 0-Qt, MISRA/CERT, 0-heap fast paths"]
    
    C2 --> D["Identify Ubiquitous Language & Domain Terms"]
    D --> E["Ban Primitive Obsession: Wrap raw int/float/string"]
    E --> F["Enforce Construction Invariants & Zero-Cost Value Types"]
    F --> G["Add Unit Tests Validating Boundary & Out-of-Range Rejection"]
```

---

## 3. Multi-Domain Ubiquitous Language Catalog

Every domain entity, class, function, and document across current and future repository modules must adhere to canonical terminology:

### A. File & Organization (`libs/FileCore`)
| Domain Term | Canonical Type | Allowed Invariants | Purpose |
| :--- | :--- | :--- | :--- |
| `RelativePath` | `class RelativePath` | Normalized, no `..`, no null bytes | Safe root-relative path for scanning and sync. |
| `ContentHash` | `class ContentHash` | 32-byte SHA-256 digest | Content-addressable deduplication & sync delta. |
| `FileSize` | `class FileSize` | Non-negative `std::uint64_t` bytes | Unambiguous byte count. |
| `MediaFileKind` | `enum class MediaFileKind` | `Video`, `Audio`, `Subtitle`, `Artwork`, `Nfo`, `Trailer`, `Other` | Classifies primary files and sidecars. |

### B. Media & Catalog (`libs/MediaCore`)
| Domain Term | Canonical Type | Allowed Invariants | Purpose |
| :--- | :--- | :--- | :--- |
| `MediaId` | `class MediaId` | Non-zero `std::uint64_t` | Stable local catalog identifier. |
| `ReleaseYear` | `class ReleaseYear` | Bounded `[1888, 2150]` | Validated cinema/TV release year. |
| `RatingScore` | `class RatingScore` | Float in `[0.0f, 10.0f]` | Normalized user/provider rating. |
| `ExternalId` | `struct ExternalId` | Provider enum + non-empty ID string | Cross-links TMDb, IMDb, TVDb identifiers. |

### C. Scrapers (`libs/ScraperCore`)
| Domain Term | Canonical Type | Allowed Invariants | Purpose |
| :--- | :--- | :--- | :--- |
| `ScraperId` | `class ScraperId` | Lowercase ASCII slug | Identifies scraper provider (`tmdb`, `tvdb`, `omdb`). |
| `LanguageCode` | `class LanguageCode` | ISO 639-1 (`en`, `de`, `el`) | Locale for metadata/artwork queries. |
| `MatchScore` | `class MatchScore` | Float in `[0.0f, 1.0f]` | Search result confidence ranking. |

### D. MQTT Sync (`libs/SyncCore`)
| Domain Term | Canonical Type | Allowed Invariants | Purpose |
| :--- | :--- | :--- | :--- |
| `NodeId` | `class NodeId` | Non-empty ASCII slug, no `+`/`#`/`/` | Identifies a participating sync peer. |
| `MqttTopic` | `class MqttTopic` | Valid UTF-8 MQTT topic, bounded length | Publish/subscribe topic validation. |
| `SyncRevision` | `class SyncRevision` | Monotonic Lamport/logical clock | Deterministic conflict detection. |

---

## 4. Modeling Workflow for Any Subsystem

When authoring or modifying code in any library (existing or future):

1. **Extract Domain Concepts:**
   - Review standards (MQTT v3.1.1, Kodi NFO XML, ISO 639-1, MISRA) or domain models.
   - Distinguish Value Objects from Stateful Entities.
2. **Define Invariants and Preconditions:**
   - Are bounding dimensions positive? Are coordinates in bounds? Are directional commands conflict-free?
3. **Formulate Strongly-Typed Value Objects:**
   - Use explicit constructors (`explicit constexpr ... noexcept`).
   - Eliminate implicit type conversions.
   - Mark accessors `[[nodiscard]] noexcept`.
4. **Audit MISRA & CERT Compliance:**
   - Integer types: explicitly qualify `std::uint8_t`, `std::uint32_t`, `std::size_t` with `<cstdint>` and `<cstddef>`.
   - Floating-point calculations: verify absence of undefined casts (e.g. negative float to unsigned integer).
   - Fast paths: 0-heap allocations in `noexcept` functions (CERT ERR55-CPP).
5. **Update Repository Glossary & Tests:**
   - Add unit tests validating invariant enforcement and boundary rejections.
