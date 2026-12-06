---
name: doxygen-docs
description: >-
  Use this skill when documenting C++ code, classes, structs, methods, or free functions with Doxygen templates across all codebase libraries.
---

# Doxygen Documentation Requirements

Every class, struct, interface, method, enum, and free function across the entire codebase must be fully documented using standardized Doxygen structural tags before generation. Use the `///` triple-slash comment style.

---

## 1. Documentation Structure & Flow

```
+-------------------------------------------------------------------------------+
|                       DOXYGEN DOCUMENTATION WORKFLOW                          |
|                                                                               |
|   Header / Interface Declaration                                              |
|         │                                                                     |
|         ├── Class / Struct Block: Responsibility, thread-safety, invariants  |
|         ├── Method / Function Block: Brief, details, params, returns, notes   |
|         └── Value Types / Enums: Meaning of enumerators, boundary guarantees  |
|         │                                                                     |
|         ▼                                                                     |
|   Deterministic API Documentation (Doxygen Compiler Clean)                    |
+-------------------------------------------------------------------------------+
```

```mermaid
flowchart TD
    A["Public C++17 Symbol"] --> B{"Symbol Type"}
    
    B -->|Class or Struct| C1["Class Block:<br/>@class, @brief, @details, Invariants, Thread-safety"]
    B -->|Method or Function| C2["Function Block:<br/>@brief, @details, @param, @return, @note, @retval"]
    B -->|Strong Value Type| C3["Value Type Block:<br/>Invariants, Range limits, noexcept guarantees"]
    B -->|Enum Class| C4["Enum Block:<br/>@enum, @brief, enumerator descriptions"]
    
    C1 --> D["Complete Doxygen Specification"]
    C2 --> D
    C3 --> D
    C4 --> D
```

---

## 2. Standard Templates

### A. Member Method & Free Function Template

```cpp
/// @brief Brief one-line summary of what the function does.
/// @details Detailed explanation of algorithm logic, pre-conditions, and post-conditions.
/// @param[in] paramName Description of input parameter.
/// @param[out] outputResult Description of output parameter (when passed by reference/pointer).
/// @return Description of return value.
/// @retval true When operation succeeds and telemetry frame is valid.
/// @retval false When checksum verification fails or payload is truncated.
/// @note Thread Safety: Safe for concurrent readers; single-writer locked.
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
/// @see ITransport::sendFrame
[[nodiscard]] bool processTelemetry(const TelemetryFrame& frame) noexcept;
```

### B. Class & Interface Template

```cpp
/// @class FileScanner
/// @brief Recursive directory scanner for media and generic files.
/// @details Traverses data source roots via IFileSystem, classifies primary media
///          and sidecar files, and emits normalized entries without throwing.
/// @note Invariants: Emitted RelativePath values never contain '..' traversal segments.
/// @note Thread Safety: Not thread-safe. Synchronization must be handled by caller.
class FileScanner {
public:
    virtual ~FileScanner() = default;
};
```

### C. Strongly-Typed Value Object Template

```cpp
/// @class ReleaseYear
/// @brief Strongly-typed, range-validated release year value object.
/// @details Prevents primitive obsession by encapsulating valid cinema/TV release years.
///          Enforces the domain invariant [1888, 2150].
class ReleaseYear final {
public:
    /// @brief Construct a validated ReleaseYear instance.
    /// @param[in] year Raw year integer to validate.
    explicit constexpr ReleaseYear(std::uint16_t year) noexcept;
    
    /// @brief Check whether year falls within the valid range.
    /// @return true if year is within [1888, 2150]; false otherwise.
    [[nodiscard]] constexpr bool isValid() const noexcept;
};
```

### D. Enum Class Template

```cpp
/// @enum SyncState
/// @brief Lifecycle states of the MQTT synchronization state machine.
enum class SyncState : std::uint8_t {
    Disconnected, ///< No active broker session.
    Connecting,   ///< TCP/TLS handshake and MQTT CONNECT in progress.
    Synced,       ///< Local catalog matches remote peer manifests.
    Conflict      ///< Divergent file or metadata revision awaiting resolution.
};
```

---

## 3. Style & Compliance Rules

1. **Tag Ordering:** Maintain standard tag sequence: `@brief` $\rightarrow$ `@details` $\rightarrow$ `@param` $\rightarrow$ `@return` $\rightarrow$ `@retval` $\rightarrow$ `@note` $\rightarrow$ `@see`.
2. **Relative File Paths:** If referencing documents or files in comments, always use relative paths (e.g. `docs/domain/`, `.agents/rules/`).
3. **Diagrams in Documentation:** If class documentation includes architecture diagrams, supply both ASCII and Mermaid diagrams.
