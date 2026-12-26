# Implementation Plan: Table-Drive `CliParser.cpp` to Eliminate MSVC `C1061`

> Related docs: [codebase_architecture_review.md](codebase_architecture_review.md)

## 1. Problem Statement

[CliParser.cpp](../apps/cli/CliParser.cpp) currently contains **`194` `} else if (` branches** in a single function (`CliParser::parse()`). MSVC's parser enforces a hard nesting limit (`error C1061: compiler limit: blocks nested too deeply`, ~128 nested blocks), which has already forced ad-hoc flag grouping twice during recent feature additions (`--kodi-*`/`--server-*` and `--root`/`--host`/`--port`/`--api-key`).

---

## 2. Target Architecture

### ASCII Diagram: Flat Dispatch Pipeline

```
+-------------------------------------------------------------------------------+
|  CliParser::parse(args)  (< 15 flat statements — never hits C1061)            |
|                                                                               |
|   1) Command lookup table: `kCommands[]` ({ "scan", CliCommandKind::Scan }...) |
|   2) Option loop:                                                             |
|        a) Pure bool flag table:   `kBoolFlags[]`   (flag -> CliRequest::*bool)|
|        b) Plain string table:     `kStringFlags[]` (flag -> CliRequest::*str) |
|        c) Domain flag helpers (each returns FlagMatch::{NoMatch,Matched,Err}) |
|             - parseScanFlag() / parseSyncFlag() / parseFilterFlag()           |
|             - parseNfoFlag()  / parseMediaFlag() / parseServeFlag()           |
|             - parseTraktFlag() / parseKodiFlag() / parseServerFlag()          |
|        d) Else: positional argument (or UsageError if unknown `--*` flag)     |
|   3) Per-command validation switch (unchanged behavior)                       |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Option Resolution

```mermaid
flowchart TD
    TOK["Next argv token"] --> BOOL{"In kBoolFlags[]?"}
    BOOL -->|Yes| SETB["req.*field = true"]
    BOOL -->|No| STR{"In kStringFlags[]?"}
    STR -->|Yes| SETS["req.*field = needVal()"]
    STR -->|No| DOM["Cohesive Domain Helpers<br/>(early return on Matched / Error)"]
    DOM -->|NoMatch| UNK{"Starts with '--'?"}
    UNK -->|Yes| ERR["UsageError (unknown flag)"]
    UNK -->|No| POS["Append to positionals"]
```

---

## 3. Detailed Component Design

### 3.1 `FlagMatch` Enum

```cpp
enum class FlagMatch : std::uint8_t {
    NoMatch = 0U,
    Matched,
    Error
};
```

### 3.2 Zero-Overhead Data Tables (Anonymous Namespace in `CliParser.cpp`)

```cpp
struct CmdSpec final {
    std::string_view name;
    CliCommandKind kind;
};

struct BoolFlagSpec final {
    std::string_view flag;
    bool CliRequest::* field;
};

struct StringFlagSpec final {
    std::string_view flag;
    std::string CliRequest::* field;
};
```

- **`kCommands[]`:** Replaces the ~25-branch `if (cmd == ...)` ladder with a 6-line lookup loop.
- **`kBoolFlags[]`:** Covers `--hash`, `--probe`, `--group-media`, `--dry-run`, `--apply`, `--include-hidden`, `--include-empty`, `--include-hardlinks`, `--verify`, `--json`, `--clean-empty-dirs`, etc.
- **`kStringFlags[]`:** Covers `--data-dir`, `--root`, `--host`, `--api-key`, `--kodi-url`, `--kodi-user`, `--kodi-pass`, `--kodi-dir`, `--server-url`, `--server-key`, `--server-section`, etc.
- **Note on side effects:** Flags with custom validation (`--port`, `--min-size`, `--dialect`, `--mode`, etc.) stay in focused domain helper functions so error messages remain byte-for-byte identical.

---

## 4. Safety & Compliance Invariants

- **Strict behavior preservation:** Every existing flag name, default value, validation bound, and error message stays identical.
- **Zero Qt in `apps/cli`.**
- **No `std::regex`, strict `<cstdint>`/`<cstddef>` IWYU, `{}` on all `if`, function names `< 30` chars.**
- **Incremental safety:** Can be migrated in one clean pass because `TestCliParser` already tests all commands and error paths thoroughly.

---

## 5. Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `kCommands[]`, `kBoolFlags[]`, and `kStringFlags[]` tables in `apps/cli/CliParser.cpp` | Eliminates ~60+ `else if` branches; `TestCliTui` compiles and passes |
| **2** | Extract domain helper functions (`FlagMatch`) for remaining custom-validated flags | Zero `else if` nesting depth > 10 in `CliParser::parse()` (permanently eliminates MSVC `C1061`) |
| **3** | Verify full `TestCliTui` + `tfm-cli` build + static checks | **51/51 passed**, `0` compiler warnings |
| **4** | Mark item 4 *Done* in [codebase_architecture_review.md](codebase_architecture_review.md) | `verify_relative_paths.py --strict` passes |
