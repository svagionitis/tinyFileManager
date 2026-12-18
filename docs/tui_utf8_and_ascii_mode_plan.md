# Implementation Plan: Dual UTF-8 & ASCII Rendering Mode for `tfm-tui`

## Goal

Modernize `tfm-tui` with full **UTF-8** rendering (rounded box-drawing borders, smooth 1/8-cell fractional progress bars, status badges, and international UTF-8 filenames/titles) while keeping **7-bit ASCII mode** as a first-class, selectable, and testable mode for legacy terminals, serial consoles, `TERM=dumb`, and deterministic CI assertions.

---

## Architecture Overview

Currently [VirtualScreen.h](../apps/tui/VirtualScreen.h) stores 1 byte (`char ch`) per cell and [VirtualScreen.cpp](../apps/tui/VirtualScreen.cpp) replaces all bytes outside `[32, 126]` with spaces, preventing [UtfSymbols.h](../apps/tui/UtfSymbols.h) and international filenames from rendering.

We upgrade `ScreenCell` to a **zero-heap fixed 4-byte UTF-8 scalar cell** with display-width tracking (`1` narrow, `2` wide CJK/fullwidth, `0` continuation cell) and introduce an explicit `TuiGlyphMode` enum (`Ascii`, `Utf8`) driving both `VirtualScreen` and `TuiRenderer`.

### ASCII Architecture

```
+-------------------------------------------------------------------------------+
|                 tfm-tui DUAL UTF-8 / ASCII RENDERING PIPELINE                 |
|                                                                               |
|  [Mode Selection]                                                             |
|     • CLI flags: --utf8 | --ascii | (default: auto-detect locale / Win32 CP)  |
|     • Runtime hotkey: 'v' toggles Utf8 <-> Ascii live                         |
|         │                                                                     |
|         ▼                                                                     |
|  [TuiGlyphSet (UtfSymbols.h)]                                                 |
|     ├─ Ascii : + - | > # - [x] [ ]                                            |
|     └─ Utf8  : ╭ ╮ ╰ ╯ ─ │ ▸ █▉▊▋▌▍▎▏ ● ✔ ✖                                   |
|         │                                                                     |
|         ▼                                                                     |
|  [VirtualScreen (Zero-Heap Fixed-Width Cell Grid)]                            |
|     • ScreenCell { char utf8[4]; uint8_t utf8Len; uint8_t width; CellStyle }  |
|     • RFC 3629 UTF-8 decoder (rejects overlong, surrogates, > U+10FFFF)       |
|     • Control-char sanitizer (blocks C0/C1 escape injection from filenames)   |
|     • Wide-glyph continuation cells (accurate column alignment & diff flush)  |
|         │                                                                     |
|         ▼                                                                     |
|  [NativeTerminal]                                                             |
|     • POSIX: locale check (LANG / LC_ALL / LC_CTYPE + TERM != dumb)           |
|     • Win32: SetConsoleOutputCP(CP_UTF8) / restore on leaveRawMode()          |
+-------------------------------------------------------------------------------+
```

### Mermaid Architecture

```mermaid
flowchart TD
    ENV["CLI (--utf8 / --ascii) or Locale Auto-Detect"] --> MODE["TuiGlyphMode (Ascii | Utf8)"]
    KEY["Runtime Key 'v'"] --> MODE
    MODE --> SYM["TuiGlyphSet (UtfSymbols.h)"]
    MODE --> REND["TuiRenderer (TuiRenderer.cpp)"]
    SYM --> REND
    REND -->|"drawBox / drawText"| VS["VirtualScreen (4-byte UTF-8 ScreenCell)"]
    VS -->|"toAnsiDiff()"| TERM["NativeTerminal (POSIX termios / Win32 CP_UTF8)"]
```

---

## Design Details

### 1. Zero-Heap `ScreenCell` & RFC 3629 Decoder (`VirtualScreen.{h,cpp}`)
- Replace `char ch{' '}` in `ScreenCell` with:
  ```cpp
  struct ScreenCell final {
      std::array<char, 4U> utf8{' ', '\0', '\0', '\0'};
      std::uint8_t utf8Len{1U};
      std::uint8_t width{1U}; // 1 = normal, 2 = wide glyph, 0 = trailing continuation cell
      CellStyle style{};
  };
  ```
- Add a strict, zero-heap UTF-8 scalar decoder `decodeUtf8Scalar(std::string_view, std::size_t& consumed, std::uint32_t& cp)`:
  - Validates 1-, 2-, 3-, and 4-byte UTF-8 sequences per RFC 3629.
  - Rejects truncated sequences, invalid continuation bytes, overlong encodings, UTF-16 surrogates (`U+D800..U+DFFF`), and code points `> U+10FFFF`.
  - Sanitizes C0 (`< 0x20`), DEL (`0x7F`), and C1 (`U+0080..U+009F`) control characters to `' '` to prevent terminal escape injection from untrusted filenames.
- Add a compact, table-driven `scalarDisplayWidth(std::uint32_t cp) noexcept` returning `2U` for East Asian Wide / Fullwidth ranges (`U+1100..U+115F`, `U+2E80..U+A4CF`, `U+AC00..U+D7A3`, `U+F900..U+FAFF`, `U+FE10..U+FE6F`, `U+FF00..U+FF60`, `U+20000..U+3FFFD`) and `1U` otherwise.
- When writing a width-2 glyph at column `x`:
  - If `x + 1U >= cols_`, stop cleanly (do not split a wide glyph across the right border).
  - Write the glyph into `(x, y)` with `width = 2U` and mark `(x + 1U, y)` as a continuation cell (`utf8Len = 0U`, `width = 0U`).
  - If overwriting half of a previous wide glyph, clear its partner cell to `' '` so `toAnsiDiff()` never leaves orphaned halves.
- `VirtualScreen` stores `TuiGlyphMode glyphMode_{TuiGlyphMode::Ascii}` (defaults to `Ascii` so all existing tests stay 100% byte-identical):
  - In `Ascii` mode: non-ASCII scalars are rendered as `'?'` and `drawBox()` uses `+`, `-`, `|`.
  - In `Utf8` mode: valid UTF-8 scalars render natively and `drawBox()` uses `╭`, `╮`, `╰`, `╯`, `─`, `│`.

### 2. Dual Glyph Table (`UtfSymbols.h`)

| UI Element | `TuiGlyphMode::Ascii` | `TuiGlyphMode::Utf8` |
| :--- | :---: | :---: |
| **Box corners** | `+`, `+`, `+`, `+` | `╭`, `╮`, `╰`, `╯` |
| **Box edges** | `-`, `|` | `─`, `│` |
| **Selection cursor** | `> ` | `▸ ` |
| **Progress bar (determinate)** | `[######----]` | `[██████▌   ]` (1/8-cell fractional via `renderProgressBar`) |
| **Progress bar (indeterminate)** | `[<===>     ]` | `[━━━╸      ]` |
| **Active task spinner (50 ms tick)** | `|`, `/`, `-`, `\` | Braille 10-frame spinner `⠋ ⠙ ⠹ ⠸ ⠼ ⠴ ⠦ ⠧ ⠇ ⠏` (`U+2800..U+28FF`, width 1) |
| **Storage usage bar** | `[####------]` | `[████▌     ]` |
| **Compact sparkline / activity** | ` .:-=#` | Braille 2x4 sub-cell glyphs (`U+2800..U+28FF`, `renderBrailleSparkline`) |
| **Source enabled / disabled** | `[x]` / `[ ]` | `[●]` / `[○]` |
| **Status / task badges** | `[DONE]` / `[FAIL]` | `[✔]` / `[✖]` |

> **Why Braille (`U+2800..U+28FF`):** Every Braille pattern is a 3-byte UTF-8 scalar with display width `1`, so it fits directly into the zero-heap 4-byte `ScreenCell` without wide-cell continuation handling. In `tfm-tui`, the 10-frame Braille spinner gives smooth live feedback during indeterminate scans/probes (falling back to `|/-\` in `Ascii` mode), and a Braille sparkline helper in [UtfSymbols.h](../apps/tui/UtfSymbols.h) supports compact storage/throughput charts.

### 3. Auto-Detection, CLI Flags & Runtime Toggle
- **Auto-detection (`NativeTerminal::detectUtf8Support()`):**
  - **POSIX:** Check `TERM` (if `"dumb"`, return `false`), then check `LC_ALL`, `LC_CTYPE`, `LANG` (in POSIX precedence order) for case-insensitive `"utf-8"` or `"utf8"`.
  - **Windows:** Enable UTF-8 console output via `SetConsoleOutputCP(CP_UTF8)` / `SetConsoleCP(CP_UTF8)` in `enterRawMode()` (saving/restoring previous codepages in `leaveRawMode()`); return `true` when codepage switch succeeds.
- **CLI flags (`apps/tui/main.cpp`):**
  - `--utf8`: force `TuiGlyphMode::Utf8`
  - `--ascii`: force `TuiGlyphMode::Ascii`
  - Unrecognized flags rejected cleanly with usage hint; remaining positional arguments still treated as source directories.
- **Runtime toggle (`TuiState.cpp`):**
  - Pressing `v` (outside text-input modals) toggles `state.glyphMode` between `TuiGlyphMode::Utf8` and `TuiGlyphMode::Ascii` and updates `statusText` (`"UI mode: UTF-8"` / `"UI mode: ASCII"`).

---

## Step-by-Step Implementation Plan

### Step 1 — Baseline Verification & Blast-Radius Audit
- Confirm green baseline (`260/260` CTest) across `TestVirtualScreen`, `TestTuiApp`, `TestMediaCore`, and `TestFileManagerQt`.
- Verify all callers of `VirtualScreen`, `ScreenCell`, `UtfSymbols.h`, and `TuiRenderer` (confined to `apps/tui/` and `tests/CliTuiTests/`).
- **Verify:** Zero failures before editing.

### Step 2 — Upgrade `VirtualScreen` to Zero-Heap UTF-8 Cells
- Files: [apps/tui/TuiTypes.h](../apps/tui/TuiTypes.h) (add `TuiGlyphMode`), [apps/tui/VirtualScreen.h](../apps/tui/VirtualScreen.h), [apps/tui/VirtualScreen.cpp](../apps/tui/VirtualScreen.cpp).
- Implement `ScreenCell` 4-byte inline UTF-8 storage, RFC 3629 `decodeUtf8Scalar`, `scalarDisplayWidth`, `setGlyphMode(TuiGlyphMode)` / `glyphMode()`, wide-cell overwrite cleanup, and UTF-8/ASCII `drawBox`, `rowText`, `toAnsi`, `toAnsiDiff`.
- Keep `TuiGlyphMode::Ascii` as the default so all existing `TestVirtualScreen` and `TestTuiApp` tests pass without modification.
- **Verify:** `TestVirtualScreen` passes with zero warnings under `-Werror`.

### Step 3 — Add `TuiGlyphSet`, Braille Spinner & Dual-Mode Rendering in `TuiRenderer` & `TuiApp`
- Files: [apps/tui/UtfSymbols.h](../apps/tui/UtfSymbols.h), [apps/tui/TuiTypes.h](../apps/tui/TuiTypes.h), [apps/tui/TuiRenderer.cpp](../apps/tui/TuiRenderer.cpp), [apps/tui/TuiState.cpp](../apps/tui/TuiState.cpp), [apps/tui/TuiApp.cpp](../apps/tui/TuiApp.cpp).
- Add `TuiGlyphSet` helper returning ASCII or UTF-8 symbols based on `TuiGlyphMode`, plus `spinnerFrame(TuiGlyphMode, std::size_t tick)` (10-frame Braille `⠋..⠏` in `Utf8`, 4-frame `|/-\` in `Ascii`) and `renderBrailleSparkline(...)` in [UtfSymbols.h](../apps/tui/UtfSymbols.h).
- Increment `state.spinnerTick` in `TuiApp::syncWorkspace()` whenever `activeTaskCount > 0U` so the spinner animates smoothly on every 50 ms tick.
- Update `TuiRenderer::render()` to call `screen.setGlyphMode(state.glyphMode)` and render boxes, cursor (`>` vs. `▸`), live progress bar + spinner, and disk-usage bars using `TuiGlyphSet`.
- Add `'v'` hotkey in `TuiController::handleKey()` to toggle `state.glyphMode` live and update footer hint (`v:UTF8/ASCII`).
- **Verify:** Existing `TestTuiApp` tests pass unchanged; new UTF-8, Braille spinner, and ASCII toggle tests pass.

### Step 4 — Locale Auto-Detection, Win32 UTF-8 Console & CLI Flags
- Files: [apps/tui/NativeTerminal.h](../apps/tui/NativeTerminal.h), [apps/tui/NativeTerminal.cpp](../apps/tui/NativeTerminal.cpp), [apps/tui/main.cpp](../apps/tui/main.cpp).
- Add `NativeTerminal::detectUtf8Support(std::string_view term, std::string_view lcAll, std::string_view lcCtype, std::string_view lang)` (pure static testable helper) + platform wrapper.
- Save/restore Win32 console codepages (`GetConsoleOutputCP`/`SetConsoleOutputCP(CP_UTF8)`).
- Parse `--utf8` and `--ascii` in `apps/tui/main.cpp` before collecting source directory arguments.
- **Verify:** Manual smoke test with `tfm-tui --utf8` and `tfm-tui --ascii`, plus unit tests for locale detection.

### Step 5 — Comprehensive Edge-Case Tests & Full Verification Gate
- Expand [TestVirtualScreen.cpp](../tests/CliTuiTests/TestVirtualScreen.cpp) and [TestTuiApp.cpp](../tests/CliTuiTests/TestTuiApp.cpp) (zero changes to existing tests):
  1. Valid 2-, 3-, and 4-byte UTF-8 text (`"Amélie"`, `"Σκοτεινός"`, `"千と千尋"`, emoji) renders cleanly in `Utf8` mode and falls back safely to 7-bit ASCII in `Ascii` mode.
  2. Malformed UTF-8 (overlong `0xC0 0xAF`, truncated multi-byte, UTF-16 surrogate `0xED 0xA0 0x80`, out-of-range `0xF4 0x90 0x80 0x80`) and C0/C1 control characters (`\x1B`, `\x07`, `\xC2\x9B`) are sanitized safely without crashing or emitting raw escape sequences.
  3. Wide CJK glyphs clip cleanly at the right edge (`cols - 1`) and overwriting half of a wide glyph cleans up the partner cell in `toAnsiDiff()`.
  4. `TuiRenderer` renders rounded `╭─╮` boxes, fractional progress bars, and Braille spinner frames (`⠋..⠏`) in `Utf8` mode, `+--+`, `[######----]`, and `|/-\` in `Ascii` mode, and toggles cleanly via `'v'`.
  5. Locale auto-detection matrix: `LANG=en_US.UTF-8` -> `Utf8`, `LANG=C` -> `Ascii`, `TERM=dumb` + `LANG=en_US.UTF-8` -> `Ascii`, `LC_ALL=POSIX` overriding `LANG=en_US.UTF-8` -> `Ascii`.
- Run full verification gate:
  - Dual build matrix (Zero-Qt + Qt6, `-Werror`, hardening) + full CTest (`100%` pass)
  - ASan + LSan + UBSan on `TestCliTui`
  - Static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`).

---

## Safety & Compliance Invariants

- Zero heap allocations inside `ScreenCell` and `decodeUtf8Scalar` (`noexcept`, CERT `ERR55-CPP`).
- Strictly zero Qt in `apps/tui` (`enforce_zero_qt`).
- Untrusted filenames/metadata with malformed UTF-8 or embedded ANSI/C1 escape codes are sanitized before reaching terminal output.
- All function names `< 30` chars; explicit `<cstdint>`/`<cstddef>` with `std::` qualification; explicit `static_cast`; `{}` on all `if` statements.
