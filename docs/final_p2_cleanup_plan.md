# Implementation Plan: `CliParser` `--api-key` Routing & Remaining `trimAscii` / `joinPath` Cleanup

> Related docs: [codebase_architecture_review.md](codebase_architecture_review.md), [cli_parser_table_drive_plan.md](cli_parser_table_drive_plan.md), [common_helpers_dedup_plan.md](common_helpers_dedup_plan.md)

## 1. Problem Statement

Two final P2 cleanup items remain in [codebase_architecture_review.md](codebase_architecture_review.md):

1. **Shadowed `--api-key` flag in [CliParser.cpp](../apps/cli/CliParser.cpp):** `kStringFlags[]` unconditionally maps `--api-key` to `req.apiKey`, leaving `req.subsApiKey` unreachable for `tfm-cli subs`.
2. **Remaining subset `trimAscii` / `joinPath` helpers:**
   - `libs/MediaCore/ExternalGStreamerProbe.cpp` (`trimAscii`: `' '`, `'\t'`, `'\r'`)
   - `libs/MediaCore/MediaScanSettings.cpp` (`trimAscii`: `' '`, `'\t'`, `'\r'`)
   - `libs/MediaCore/LibraryWorkspace.cpp` (`trimAscii`: `' '`, `'\t'`)
   - `apps/cli/CliApp.cpp` (`joinPath`)
   - `libs/FileCore/RenamerEngine.cpp` (`joinPath`)
   - `libs/FileManagerQt/FileManagerControllerHelpers.h` (`joinRootRel`)

---

## 2. Target Design

### ASCII Diagram: Final Cleanup Scope

```
+-------------------------------------------------------------------------------+
|  1) apps/cli/CliParser.cpp                                                    |
|     • Remove {"--api-key", &CliRequest::apiKey} from kStringFlags[]           |
|     • In parseSubsFlag():                                                     |
|         if (req.command == CliCommandKind::Subs) -> req.subsApiKey = *v       |
|         else                                     -> req.apiKey = *v           |
|                                                                               |
|  2) Remaining trimAscii copies -> tfm::file::trimAsciiView / trimAscii        |
|     • ExternalGStreamerProbe.cpp, MediaScanSettings.cpp, LibraryWorkspace.cpp |
|                                                                               |
|  3) Remaining joinPath copies -> tfm::file::joinRelPath                       |
|     • CliApp.cpp, RenamerEngine.cpp                                           |
|     • FileManagerControllerHelpers.h::joinRootRel() keeps empty-rel -> ""     |
|       guard and delegates to tfm::file::joinRelPath(root, rel)                |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: `--api-key` Dispatch

```mermaid
flowchart TD
    TOK["--api-key &lt;val&gt;"] --> CMD{"req.command == Subs?"}
    CMD -->|Yes| SUBS["req.subsApiKey = val"]
    CMD -->|No| API["req.apiKey = val"]
```

---

## 3. Detailed Component Changes

1. **`apps/cli/CliParser.cpp`:**
   - Remove `{"--api-key", &CliRequest::apiKey}` from `kStringFlags[]`.
   - Handle `--api-key` in `parseSubsFlag()` so `subs` sets `req.subsApiKey` and all other commands (including `serve`) set `req.apiKey`.
2. **`trimAscii` consolidation:**
   - Delete local `trimAscii` in `ExternalGStreamerProbe.cpp` and `MediaScanSettings.cpp`, calling `tfm::file::trimAsciiView()` directly.
   - Delete local `trimAscii` in `LibraryWorkspace.cpp`, calling `tfm::file::trimAscii()` directly.
3. **`joinPath` consolidation:**
   - Delete local `joinPath` in `CliApp.cpp` and `RenamerEngine.cpp`, calling `tfm::file::joinRelPath()` directly.
   - Simplify `joinRootRel()` in `libs/FileManagerQt/FileManagerControllerHelpers.h` to:
     ```cpp
     [[nodiscard]] inline std::string joinRootRel(const std::string& root, const std::string& rel) {
         if (root.empty() || rel.empty()) {
             return rel;
         }
         return tfm::file::joinRelPath(root, rel);
     }
     ```
4. **Tests:**
   - In `tests/CliTuiTests/TestCliParser.cpp`: assert `subs search /v/a.mkv --api-key sub-sec` sets `subsApiKey == "sub-sec"` (and leaves `apiKey` empty), while `serve --api-key srv-sec` sets `apiKey == "srv-sec"` (and leaves `subsApiKey` empty).

---

## 4. Safety & Compliance Invariants

- **Zero Qt in Tier 1 (`FileCore`, `MediaCore`, `CliCore`).**
- **Strict edge-case preservation:** `joinRootRel()` continues returning `""` on empty `rel`; `serve --api-key` continues setting `req.apiKey`.
- **Strict `<cstdint>`/`<cstddef>` IWYU** and function names `< 30` chars.

---

## 5. Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Route `--api-key` in `CliParser.cpp` + add `TestCliParser` assertions | `TestCliTui` passes `100%` |
| **2** | Replace 3 `trimAscii` + 2 `joinPath` copies + simplify `joinRootRel()` | `TestFileCore`, `TestMediaCore`, `TestCliTui`, `TestFileManagerQt` pass `100%` |
| **3** | Static checks (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_relative_paths.py --strict`) | `0` errors, `0` warnings |
| **4** | Mark both P2 items done in [codebase_architecture_review.md](codebase_architecture_review.md) | `verify_relative_paths.py --strict` passes |
