# Phase 5 Implementation Plan — `apps/cli` (`tfm-cli`) & `apps/tui` (`tfm-tui`)

> Parent roadmap: [implementation_plan.md](implementation_plan.md) | Previous phase: [phase4_implementation_plan.md](phase4_implementation_plan.md)

## 1. Objective & Exit Criteria

Phase 5 delivers the two **strictly zero-Qt**, cross-platform (**Windows + Linux**) Tier 3 terminal applications linking only Tier 1 Core libraries (`FileCore`, `MediaCore`, `ScraperCore`, `SyncCore`):
1. **`apps/cli` (`tfm-cli`)** — Headless, scriptable CLI supporting library initialization, scanning/hashing/probing, Kodi NFO validation/inspection, dry-run & applied renaming, media/music scraping, and multi-transport synchronization (`folder`, `mqtt`, `tcp`, `http`) with both table and `--json` output.
2. **`apps/tui` (`tfm-tui`)** — Interactive split-pane Terminal UI built on a zero-dependency VT100/ANSI `ITerminal` + `VirtualScreen` architecture (POSIX `termios` on Linux, Win32 Console VT100 on Windows) covering `Files`, `Movies`, `TV Shows`, `Music`, `Sync`, and `Tasks` views plus interactive modals.

**Phase 5 is complete only when all exit gates pass:**
1. Clean build with `-DWARNINGS_AS_ERRORS=ON -DENABLE_HARDENING=ON -DTFM_ENABLE_QT=OFF -DTFM_BUILD_CLI=ON -DTFM_BUILD_TUI=ON` on Windows MSVC 2022 and Linux GCC/Clang (`enforce_zero_qt` applied to both apps).
2. Full CTest suite (Phases 0–4 + `TestCli` + `TestTui`) passes 100% offline with 0 failures.
3. `TestCli` verifies argument parsing MC/DC boundaries, deterministic exit codes (`0`, `1`, `2`, `3`), `--json` output validity, `init`/`scan`/`nfo`/`rename`/`sync` end-to-end execution over `MockFileSystem` + `LocalFolderSyncChannel`, and secret/API-key redaction.
4. `TestTui` verifies `VirtualScreen` cell rendering, keyboard navigation (`Up`/`Down`/`Tab`/`/`/`r`/`s`/`y`/`q`), filter mode, Renamer dry-run modal, Scrape candidate picker modal, and Sync conflict resolver modal with zero live TTY required.
5. Static audits pass with exit code `0`:
   - `verify_iwyu_cstdint.py --strict libs apps tests`
   - `verify_function_lengths.py libs apps tests`
   - `verify_type_conversions.py libs apps tests`
   - `verify_relative_paths.py --strict`

---

## 2. Architecture & Testability Design

Both applications split their logic into a **testable static core library** (`CliCore` / `TuiCore`) and a tiny thin `main.cpp` entry point so unit tests exercise 100% of command routing, formatting, and TUI state/rendering deterministically without spawning subprocesses or requiring a real terminal.

### ASCII Diagram: Tier 3 Terminal Applications

```
+-------------------------------------------------------------------------------+
|                    TIER 3: ZERO-QT TERMINAL APPLICATIONS                      |
|                                                                               |
|   [apps/cli (tfm-cli)]                     [apps/tui (tfm-tui)]               |
|     main.cpp (thin entry)                    main.cpp (thin entry)            |
|        │                                        │                             |
|        ▼                                        ▼                             |
|     CliCore (static lib)                     TuiCore (static lib)             |
|     • CliParser   (argv -> CliCommand)       • ITerminal  (POSIX / Win32)     |
|     • CliConfig   (tfm.json / env)           • VirtualScreen (2D cell grid)   |
|     • CliOutput   (Table + --json)           • TuiState   (6 tabs + 3 modals) |
|     • CliApp      (injectable seams)         • TuiRenderer (split-pane ANSI)  |
|        │                                        │                             |
|        └────────────────────┬───────────────────┘                             |
|                             ▼                                                 |
|      Tier 1 Core: FileCore + MediaCore + ScraperCore + SyncCore (Zero Qt)     |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: CLI & TUI Component Graph

```mermaid
flowchart TD
    subgraph CLI["apps/cli (tfm-cli)"]
        CMain["main.cpp"]
        CParse["CliParser &amp; CliConfig"]
        CApp["CliApp (init/scan/nfo/rename/scrape/sync)"]
        COut["CliOutput (Table / JSON)"]
    end

    subgraph TUI["apps/tui (tfm-tui)"]
        TMain["main.cpp"]
        TTerm["ITerminal &amp; NativeTerminal<br/>(POSIX termios / Win32 VT100)"]
        TScreen["VirtualScreen (2D Cell Buffer)"]
        TState["TuiState &amp; TuiApp<br/>(Tabs, Filter, Modals)"]
        TRend["TuiRenderer (Split-Pane ANSI)"]
    end

    subgraph Tier1["Tier 1 Core Libraries (Zero Qt)"]
        FC["libs/FileCore"]
        MC["libs/MediaCore"]
        SC["libs/ScraperCore"]
        SY["libs/SyncCore"]
    end

    CMain --> CApp
    CApp --> CParse & COut & FC & MC & SC & SY
    TMain --> TState & TTerm
    TState --> TRend & FC & MC & SC & SY
    TRend --> TScreen
    TScreen --> TTerm
```

---

## 3. Deliverables & Exact File List

All headers (`.h`) and implementations (`.cpp`) are co-located directly inside `apps/cli/` and `apps/tui/`.

| Step | Production Files | Companion Tests |
| :--- | :--- | :--- |
| **5.1** | `apps/cli/CliTypes.h`, `apps/cli/CliParser.{h,cpp}`, `apps/cli/CliConfig.{h,cpp}` | `tests/CliTuiTests/TestCliParser.cpp` |
| **5.2** | `apps/cli/CliOutput.{h,cpp}`, `apps/cli/CliApp.{h,cpp}`, `apps/cli/main.cpp` | `tests/CliTuiTests/TestCliApp.cpp` |
| **5.3** | `apps/tui/ITerminal.h`, `apps/tui/NativeTerminal.{h,cpp}`, `apps/tui/VirtualScreen.{h,cpp}` | `tests/CliTuiTests/TestVirtualScreen.cpp` |
| **5.4** | `apps/tui/TuiTypes.h`, `apps/tui/TuiState.{h,cpp}`, `apps/tui/TuiRenderer.{h,cpp}`, `apps/tui/TuiApp.{h,cpp}`, `apps/tui/main.cpp` | `tests/CliTuiTests/TestTuiApp.cpp` |
| **5.5** | `apps/cli/CMakeLists.txt`, `apps/tui/CMakeLists.txt`, root `CMakeLists.txt` | `tests/CliTuiTests/CMakeLists.txt` + `tests/CMakeLists.txt` |

---

## 4. Detailed Step-by-Step Plan (Verifiable Goals)

### Step 5.1 — CLI Types, Argument Parser & Config Loader (`apps/cli`)
- **`CliTypes.h`**:
  - `CliExitCode` (`Ok = 0`, `RuntimeError = 1`, `UsageError = 2`, `SyncConflict = 3`).
  - `CliCommandKind` (`Help`, `Version`, `Init`, `Scan`, `Nfo`, `Rename`, `Scrape`, `Sync`).
  - `CliRequest` value struct carrying parsed subcommand, flags (`--json`, `--hash`, `--probe`, `--dry-run`, `--apply`, `--transport`, `--variant`, `--conflict`, `--template`, `--provider`, `--kind`, `--title`, `--year`), and positional arguments.
- **`CliParser.{h,cpp}`**:
  - Strict hand-written argv parser (zero `std::regex`), rejecting unknown flags, missing flag values, and invalid enum values with `CliExitCode::UsageError`.
- **`CliConfig.{h,cpp}`**:
  - Loads/saves project config (`tfm.json`) via `IFileSystem` using `ScraperCore::JsonLite` (bounded depth, never logs API keys or auth tokens).
- **Verify:** `TestCliParser` covers all subcommands, missing/unknown flags, enum parsing (`folder`/`mqtt`/`tcp`/`http`, `twoway`/`mirror`/`update`), and MC/DC error branches.

### Step 5.2 — CLI Output Formatter, `CliApp` & `tfm-cli` Entry Point
- **`CliOutput.{h,cpp}`**:
  - Deterministic human-readable table formatter and RFC 8259 JSON emitter (escaping control characters and quotes safely).
- **`CliApp.{h,cpp}`**:
  - Injectable `IFileSystem&`, `std::ostream& out`, `std::ostream& err` (and optional `IHttpClient*` for offline scrape testing).
  - Implements:
    - `init <dir> [--type files|movies|tvshows|music]` — creates `.tfm/config.json` atomically.
    - `scan <dir> [--hash] [--probe] [--json]` — invokes `FileScanner`, optional `ContentHasher`, and optional `BuiltinMediaProbe`.
    - `nfo <read|validate> <path> [--kind movie|tvshow|episode|artist|album] [--json]` — parses and validates Kodi `.nfo` via `NfoCodec`.
    - `rename <dir> --template "<tpl>" [--dry-run|--apply] [--json]` — builds `RenamePlan` via `RenamerEngine`, prints preview, applies only when `--apply` is explicit.
    - `scrape --title "<t>" [--year <y>] [--kind movie|tv|music] [--provider meta|...] [--json]` — dispatches through `ScraperRegistry`/`MetaScraper`.
    - `sync <once|status|conflicts> --local <dir> --transport <folder|mqtt|tcp|http> --target <target> [...] [--json]` — instantiates matching `ISyncChannel` and runs `SyncEngine::syncOnce()`, returning `CliExitCode::SyncConflict` (`3`) when manual conflicts remain.
- **`main.cpp`**: thin wrapper constructing `LocalFileSystem` and delegating to `CliApp::run(argc, argv)`.
- **Verify:** `TestCliApp` runs `init`, `scan`, `nfo validate`, `rename --dry-run`/`--apply`, and `sync once --transport folder` end-to-end against `MockFileSystem` checking both table and `--json` outputs and exit codes (`0`, `1`, `2`, `3`).

### Step 5.3 — Cross-Platform `ITerminal`, `NativeTerminal` & `VirtualScreen` (`apps/tui`)
- **`ITerminal.h`**:
  - Non-throwing terminal seam: `enterRawMode()`, `leaveRawMode()`, `size(cols, rows)`, `pollKey(timeoutMs, outEvent)`, `writeAnsi(std::string_view)`.
  - `KeyEvent` (`KeyKind`: `Char`, `Up`, `Down`, `Left`, `Right`, `Tab`, `Enter`, `Escape`, `Backspace`, `Resize`, `None`).
- **`NativeTerminal.{h,cpp}`**:
  - **Linux:** POSIX `termios` raw mode (`tcgetattr`/`tcsetattr` RAII restore), `ioctl(TIOCGWINSZ)`, `poll(STDIN_FILENO)`, ANSI escape sequence decoder.
  - **Windows:** Win32 Console API (`GetStdHandle`, `ENABLE_VIRTUAL_TERMINAL_PROCESSING`, `GetConsoleScreenBufferInfo`, `ReadConsoleInput` / `_kbhit`, RAII mode restore).
- **`VirtualScreen.{h,cpp}`**:
  - Bounded 2D cell grid (`cols x rows`, capped at `512 x 256`), `clear()`, `drawText()`, `drawBox()`, `toAnsiDiff()`, and `rowText(y)` for deterministic test assertions.
- **Verify:** `TestVirtualScreen` verifies bounds clipping, box drawing, ANSI sequence emission, and resize handling without any live TTY.

### Step 5.4 — Interactive `TuiState`, `TuiRenderer`, `TuiApp` & `tfm-tui` Entry Point
- **`TuiTypes.h` & `TuiState.{h,cpp}`**:
  - 6 tabs: `Files`, `Movies`, `TvShows`, `Music`, `Sync`, `Tasks`.
  - Selection cursor, live `/` substring filter (ASCII case-insensitive), and 3 interactive modals:
    - `RenamePreviewModal` (old -> new diff, Enter to apply, Esc to cancel).
    - `ScrapePickerModal` (ranked candidate list with `MatchScore` and year).
    - `ConflictResolverModal` (`KeepBoth`, `LocalWins`, `RemoteWins` per conflict).
- **`TuiRenderer.{h,cpp}`**:
  - Renders top tab bar, split-pane list (left) + metadata/NFO/tech inspector (right), active modal overlay, and bottom status/keybinding bar into `VirtualScreen`.
- **`TuiApp.{h,cpp}` & `main.cpp`**:
  - Event loop reading `KeyEvent` from `ITerminal`, updating `TuiState`, rendering to `VirtualScreen`, and flushing ANSI output to `ITerminal`.
- **Verify:** `TestTuiApp` feeds scripted `KeyEvent` sequences through a `MockTerminal`, asserting rendered `VirtualScreen` rows for tab switching, `/` filtering, Renamer modal preview, Scrape picker, Conflict resolver, and clean `q` exit.

### Step 5.5 — CMake Wiring & Full Verification Gate
- Add `apps/cli/CMakeLists.txt` (`CliCore` + `tfm-cli`, guarded by `TFM_BUILD_CLI`), `apps/tui/CMakeLists.txt` (`TuiCore` + `tfm-tui`, guarded by `TFM_BUILD_TUI`), and `tests/CliTuiTests/CMakeLists.txt` (`TestCliTui`).
- Wire `add_subdirectory(apps/cli)` and `add_subdirectory(apps/tui)` in root `CMakeLists.txt`, and `add_subdirectory(CliTuiTests)` in `tests/CMakeLists.txt`.
- **Verify:**
  - `cmake --build build --config RelWithDebInfo --parallel` -> 0 warnings, 0 errors (`tfm-cli.exe` and `tfm-tui.exe` built with zero Qt).
  - `ctest --test-dir build -C RelWithDebInfo --output-on-failure --parallel` -> 100% pass (Phases 0–5).
  - `verify_iwyu_cstdint.py --strict libs apps tests`, `verify_function_lengths.py libs apps tests`, `verify_type_conversions.py libs apps tests`, and `verify_relative_paths.py --strict` all exit `0`.

---

## 5. Key Risks & Guardrails

- **Terminal State Restoration:** `NativeTerminal` MUST restore original POSIX `termios` / Win32 console mode in its destructor (RAII) so abnormal exits never leave the user's shell in raw mode.
- **Zero Secrets on stdout/stderr:** `CliConfig` and `CliOutput` must never print scraper API keys, MQTT passwords, or HTTP `Authorization` headers in table or `--json` output.
- **Zero Qt Leakage:** Both `tfm-cli` and `tfm-tui` must apply `enforce_zero_qt(...)` in CMake.
