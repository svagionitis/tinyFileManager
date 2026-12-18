# Phase 5 Implementation Plan: `tfm-cli` (`apps/cli`) Reuse of `LibraryWorkspace`

Parent plan: [library_workspace_plan.md](library_workspace_plan.md)  
Previous phase: [library_workspace_phase4_plan.md](library_workspace_phase4_plan.md)

## Objective

Expose shared multi-source management and catalog scanning in `tfm-cli` (`apps/cli`) by delegating a new `sources` subcommand directly to Tier 1 [LibraryWorkspace.h](../libs/MediaCore/LibraryWorkspace.h). Sources added, toggled, removed, or scanned from `tfm-cli` share the exact same persisted configuration and SQLite/snapshot catalog as `tfm-gui` and `tfm-tui`, with zero new CMake dependencies and zero regressions to existing CLI commands.

---

## 1. CLI Command Surface (Additive, Zero Breaking Changes)

All existing `tfm-cli` commands (`init`, `scan`, `nfo`, `rename`, `scrape`, `sync`, `dup`, `usage`, `subs`, `doctor`, `probe`, `artwork`, `trailer`, `filter`, `batch`, `export`, `aspect`, `still`) remain completely unchanged.

New `sources` subcommand (`CliCommandKind::Sources`):

| Command | Behavior | Exit Code |
| :--- | :--- | :---: |
| `tfm-cli sources list [--data-dir <dir>] [--json]` | Loads persisted catalog and prints all configured sources (`index`, `enabled`, `kind`, `rootPath`, `lastItemCount`). | `0` (`Ok`) |
| `tfm-cli sources add <path> [--kind files\|movies\|tv\|music] [--data-dir <dir>] [--json]` | Validates and adds source via `LibraryWorkspace::addSource()` (defaults to `files`). | `0` on add; `1` (`RuntimeError`) if empty/NUL/duplicate; `2` (`UsageError`) on bad flags/missing path |
| `tfm-cli sources remove <index> [--data-dir <dir>] [--json]` | Removes 0-based source index and purges cached snapshots/SQLite rows. | `0` on remove; `1` if out of range; `2` if non-numeric/missing |
| `tfm-cli sources toggle <index> [--data-dir <dir>] [--json]` | Flips enabled state of 0-based source index and persists config. | `0` on toggle; `1` if out of range; `2` if non-numeric/missing |
| `tfm-cli sources scan [--data-dir <dir>] [--json]` | Scans all enabled sources via `scanAllSources()` -> `waitIdle()` -> `drainCompleted()` and reports totals (`files`, `movies`, `shows`, `songs`, `totalBytes`). | `0` on success; `1` if 0 enabled sources or scan failure |

> **Persistence default:** When `--data-dir` is omitted, `CliApp::runSources()` uses `tfm::file::PlatformPaths::configDir()`, matching `tfm-gui` and `tfm-tui`. When `--data-dir <dir>` is supplied, `workspace.setDataDir(dir)` targets that directory (ideal for portable scripts and deterministic `MockFileSystem` unit tests).

---

## 2. Architecture & Control Flow

### ASCII Flow

```
+-------------------------------------------------------------------------------+
|                      tfm-cli sources -> LibraryWorkspace                      |
|                                                                               |
|  [argv] ──► CliParser::parse() ──► CliRequest (command = Sources, action,     |
|                                                sourcePath, libraryKind,       |
|                                                sourceIndex, dataDir, json)    |
|                                           │                                   |
|                                           ▼                                   |
|                                   CliApp::runSources()                        |
|                                           │                                   |
|                 ┌─────────────────────────┴──────────────────────────┐        |
|                 ▼                                                    ▼        |
|    tfm::media::LibraryWorkspace(fs_, cfgDir)                 CliOutput        |
|     • loadCatalog() / setDataDir()                           • table or JSON  |
|     • addSource() / removeSource() / toggleSource()          • stdout / stderr|
|     • scanAllSources() -> waitIdle() -> drainCompleted()                      |
+-------------------------------------------------------------------------------+
```

### Mermaid Flow

```mermaid
flowchart LR
    ARGV["CLI argv"] --> PARSE["CliParser (CliParser.cpp)"]
    PARSE -->|"CliRequest"| APP["CliApp::runSources()"]
    APP --> LW["libs/MediaCore :: LibraryWorkspace"]
    LW -->|"sources / files / movies / shows / songs / tree"| OUT["CliOutput (Table or JSON)"]
```

---

## 3. Step-by-Step Implementation Plan

### Step 5.1 — Extend `CliTypes.h`
- File: [CliTypes.h](../apps/cli/CliTypes.h)
- Add `CliCommandKind::Sources`.
- Add `enum class SourcesAction : std::uint8_t { List = 0U, Add, Remove, Toggle, Scan };`.
- Add fields to `CliRequest` with `{}` defaults:
  - `SourcesAction sourcesAction{SourcesAction::List};`
  - `std::string dataDir{};`
  - `std::size_t sourceIndex{0U};`
- **Verify:** Existing `CliCore` and `TestCliTui` compile with zero warnings.

### Step 5.2 — Extend `CliParser.cpp` & Help Text
- File: [CliParser.cpp](../apps/cli/CliParser.cpp)
- Parse `sources <list|add|remove|toggle|scan>` and flags:
  - `--kind <files|movies|tv|music>` (reuses existing `LibraryKind` mapping)
  - `--data-dir <dir>`
  - `--json`
- Validate:
  - Unknown sub-action -> `CliExitCode::UsageError`
  - Missing `<path>` for `add` -> `UsageError`
  - Missing or non-numeric / negative `<index>` for `remove`/`toggle` -> `UsageError`
  - Unknown flag or missing flag value -> `UsageError`
- Update `tfm-cli --help` usage output to document `sources`.
- **Verify:** New parser unit tests in [TestCliParser.cpp](../tests/CliTuiTests/TestCliParser.cpp) pass.

### Step 5.3 — Implement `CliApp::runSources()` & `CliOutput` Formatters
- Files: [CliApp.h](../apps/cli/CliApp.h), [CliApp.cpp](../apps/cli/CliApp.cpp), [CliOutput.h](../apps/cli/CliOutput.h), [CliOutput.cpp](../apps/cli/CliOutput.cpp).
- Add `[[nodiscard]] CliExitCode runSources(const CliRequest& req);` to `CliApp`.
- Map `LibraryKind` -> `tfm::media::DataSourceKind`.
- Construct `tfm::media::LibraryWorkspace ws{fs_, req.dataDir.empty() ? tfm::file::PlatformPaths::configDir() : std::string{}}`.
  - If `!req.dataDir.empty()`, call `ws.setDataDir(req.dataDir)`; else call `ws.loadCatalog()`.
- Execute `List`, `Add`, `Remove`, `Toggle`, or `Scan` (`scanAllSources()` -> `waitIdle()` -> `drainCompleted()`), emitting clean tabular output or RFC 8259 JSON via `CliOutput`.
- **Verify:** `tfm-cli` builds with zero warnings and `enforce_zero_qt(tfm-cli)`.

### Step 5.4 — Edge-Case Unit Tests & Regression Gate
- Add parser tests to [TestCliParser.cpp](../tests/CliTuiTests/TestCliParser.cpp):
  - Parses `sources list`, `sources add /movies --kind movies --data-dir /cfg --json`, `sources remove 0`, `sources toggle 1`, `sources scan`.
  - Rejects missing sub-action, unknown sub-action, missing path, negative/non-numeric index, unknown `--kind`, missing `--data-dir` value.
- Add end-to-end deterministic tests over `MockFileSystem` to [TestCliApp.cpp](../tests/CliTuiTests/TestCliApp.cpp):
  - `sources add` -> `sources list --json` -> `sources toggle 0` -> `sources scan` (fails with `RuntimeError` when all disabled) -> `sources toggle 0` -> `sources scan --json` (verifies `files`, `movies`, `shows`, `songs`, `totalBytes`).
  - Duplicate add, empty path add, and out-of-range remove/toggle return `CliExitCode::RuntimeError`.
  - Persistence round-trip: second `CliApp` invocation with the same `--data-dir` sees sources and scanned counts persisted by the first.
- Run full verification gate:
  - Full CTest suite (`ctest --test-dir build --output-on-failure`)
  - ASan + LSan + UBSan on `TestCliTui`
  - `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`.

---

## 4. Exit Criteria (Completed)

- [x] `tfm-cli sources <list|add|remove|toggle|scan>` works in both table and `--json` modes over shared `LibraryWorkspace` persistence.
- [x] All existing `TestCliParser` and `TestCliApp` tests pass untouched (zero regressions).
- [x] New parser and end-to-end edge-case tests pass under CTest (`257/257`).
- [x] Zero warnings (`-Werror`), zero Qt dependencies (`enforce_zero_qt`), and 100% static compliance pass.
