---
trigger: glob
globs: "libs/**/*.{h,hpp,cpp}"
---

# Domain Modeling & Value Objects Standard

This rule mandates type-driven domain modeling across the **entire codebase**—enforcing standards on all current libraries (`libs/FileCore`, `libs/MediaCore`, `libs/ScraperCore`, `libs/SyncCore`, etc.) and **any future libraries** added to the repository.

---

## 1. Core Principles

1. **Prohibition of Primitive Obsession:**
   - Raw primitives (`std::uint8_t`, `int`, `float`, `double`, `std::string`) must **never** be passed directly across business logic, algorithm, or API boundaries where semantic meaning or domain bounds exist.
   - Wrap primitives into zero-cost, strongly-typed C++17 value objects (e.g., `MediaId`, `ReleaseYear`, `ContentHash`, `MqttTopic`, `ScraperId`, `FileSize`).
2. **Make Illegal States Unrepresentable:**
   - Enforce domain invariants upon construction. If a value falls outside allowable bounds, it must be rejected immediately at construction time or fail compile-time validation.
   - Invalid paths (e.g., path traversal `..` in sync manifests) or out-of-range ratings/years must be rejected by the domain layer.
3. **Zero Dynamic Allocation (CERT ERR55-CPP):**
   - Value types and invariant validators on fast paths (MQTT packet decoding, file classification, token scanning) must be `noexcept` and execute with **zero dynamic heap allocations**. Operate on `std::string_view`, stack arrays, or pre-allocated buffers.
4. **Explicit Typing & Conversions (MISRA C++:2023 Rule 7.0.6 & SEI CERT INT31-C):**
   - Fixed-width integers must explicitly include `<cstdint>` and use the `std::` namespace.
   - Size, timestamp, or duration conversions must be explicit, clamped, and range-verified via `static_cast`.

---

## 2. Architecture: Primitive Obsession vs. Strongly-Typed Domain Modeling

### ASCII Diagram: Primitive Obsession vs. Strong Value Objects

```
+-------------------------------------------------------------------------------+
|                       PRIMITIVE OBSESSION (STRICTLY BANNED)                   |
|                                                                               |
|   // Ambiguous parameters, easily transposed, zero compile-time safety:       |
|   void indexMovie(int id, int year, float rating, std::string path);          |
|   void publishSync(std::string topic, uint8_t qos, bool retain);              |
+-------------------------------------------------------------------------------+
|                     STRONG DOMAIN MODELING (REQUIRED)                         |
|                                                                               |
|   // Type-safe, invariant-enforced, zero runtime overhead:                    |
|   void indexMovie(MediaId id, ReleaseYear year, Rating score, FilePath path); |
|   void publishSync(MqttTopic topic, MqttQos qos, RetainPolicy retain);        |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Strong Value Object Architecture

```mermaid
classDiagram
    direction TB

    namespace MediaDomain {
        class MediaId {
            -std::uint64_t id_
            +explicit MediaId(std::uint64_t val)
            +std::uint64_t value() const noexcept
        }
        class ReleaseYear {
            -std::uint16_t year_
            +explicit ReleaseYear(std::uint16_t val)
            +bool isValid() const noexcept
        }
    }

    namespace ScraperDomain {
        class ScraperId {
            -std::string_view id_
            +explicit ScraperId(std::string_view id) noexcept
            +std::string_view view() const noexcept
        }
    }

    namespace SyncDomain {
        class MqttTopic {
            -std::string_view topic_
            +explicit MqttTopic(std::string_view topic) noexcept
            +bool isValid() const noexcept
        }
        class ContentHash {
            -std::array~std::uint8_t, 32~ digest_
            +bool isZero() const noexcept
        }
    }
```

---

## 3. Implementation Rules for Value Types

1. **Explicit Constructors:**
   - Every single-argument constructor must be marked `explicit` (e.g. `explicit constexpr ReleaseYear(std::uint16_t year) noexcept`).
2. **Constexpr & Noexcept:**
   - Methods querying value type states must be marked `[[nodiscard]] constexpr ... noexcept` whenever possible.
3. **No Implicit Casts:**
   - Conversion to raw primitive types must be explicit via named accessors (`.value()`, `.raw()`, `.view()`), never through implicit conversion operators `operator T()`.
4. **Application to Any Future Library:**
   - Any new module added under `libs/<NewModule>` must identify its core nouns, identifiers, hashes, topics, and tokens, defining type-safe value objects before authoring business logic.

