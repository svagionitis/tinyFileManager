# Custom Post-Processing Scripts Implementation Plan

> Detailed engineering plan for **Section 2.6 (Custom Post-Processing Scripts)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md).

## 1. Objective

Add a cross-platform, security-hardened **Custom Post-Processing Script Runner** (`PostProcessRunner`) across all three architectural tiers and all three clients (`tfm-gui`, `tfm-cli`, `tfm-tui`):

1. **Direct Command & Inline Shell/PowerShell Modes:** Run external binaries with explicit `argv` arrays (`DirectCommand`, default, zero shell invocation) or opt-in inline scripts (`InlinePosixShell` via `/bin/sh -c <script> -- <args...>`, `InlinePowerShell` via `pwsh`/`powershell -NoProfile -NonInteractive -Command <script> <args...>`).
2. **Command-Injection-Safe Template Arguments:** Render bounded `${token}` placeholders (`${title}`, `${year}`, `${path}`, `${dir}`, `${stem}`, `${ext}`, `${imdb}`, `${tmdb}`, `${tvdb}`, `${kind}`, etc.) into individual literal `argv` elements — never string-interpolating untrusted filenames or scraped titles into shell code!
3. **Manual & Lifecycle Hooks:** Support `Manual`, `AfterScrape`, `AfterRename`, and `AfterNfoWrite` triggers scoped to `All`, `Movies`, `TvShows`, or `Music`.
4. **Hard Execution Bounds & Persistence:** Enforce wall-clock timeout (`[1s, 600s]`), bounded stdout/stderr capture (`<= 1 MiB`), cooperative `CancelToken`, and atomic JSON persistence (`<dataDir>/post_process.json`, `<= 128 KiB`).
5. **Cross-Client Parity:** Wire into `FileManagerController`, Qt6 `PostProcessDialog` + `MainWindow` toolbar & row context menus, `tfm-cli postprocess list|run`, and `tfm-tui`.

---

## 2. Architecture & Data Flow

### ASCII Diagram

```
+-------------------------------------------------------------------------------+
|                      CUSTOM POST-PROCESSING SCRIPTS                           |
|                                                                               |
|  [<dataDir>/post_process.json] (PostProcessStore: <= 32 actions, <= 128 KiB)  |
|          │                                                                    |
|          ▼                                                                    |
|  [Tier 1: libs/MediaCore/PostProcessRunner.{h,cpp}] (Pure C++17, Zero Qt)     |
|    • PostProcessContext (from Movie / TvShow / Song + disc-aware root dir)    |
|    • renderArg(tmpl, ctx) -> linear ${token} scan (0 regex, <= 4 KiB, 0 NUL)  |
|    • buildArgv(action, ctx) -> DirectCommand | InlinePosixShell | PowerShell  |
|    • execute(runner, action, ctx, cancel) -> exitCode + bounded output        |
|          │                                                                    |
|          ├──────────────────────────┬───────────────────────────┐             |
|          ▼                          ▼                           ▼             |
|  [IProcessRunner]           [SystemProcessRunner]       [Tier 2/3 Clients]    |
|   • MockProcessRunner        • runProcessPipe()          • FileManagerCtrl    |
|     (100% offline tests)     • Zero-shell argv spawn     • PostProcessDialog  |
|                              • Timeout + CancelToken     • tfm-cli / tfm-tui  |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    STORE["post_process.json (PostProcessStore)"] --> RUNNER["PostProcessRunner (Tier 1 MediaCore)"]
    ENTITY["Movie / TvShow / Song"] --> CTX["PostProcessContext (metadata + paths)"]
    CTX --> RENDER["renderArg() linear ${token} expansion"]
    RENDER --> MODE{"PostProcessMode"}
    MODE -->|DirectCommand| ARGV1["[command, arg0, arg1, ...]"]
    MODE -->|InlinePosixShell| ARGV2["[/bin/sh, -c, script, --, arg0, ...]"]
    MODE -->|InlinePowerShell| ARGV3["[pwsh, -NoProfile, -NonInteractive, -Command, script, arg0, ...]"]
    ARGV1 & ARGV2 & ARGV3 --> EXEC["IProcessRunner -> runProcessPipe() (timeout + CancelToken + 1 MiB cap)"]
    EXEC --> RESULT["PostProcessResult (status, output, durationMs)"]
```

---

## 3. Detailed Component Design

### 3.1 Tier 1 — `PostProcessRunner` (`libs/MediaCore/PostProcessRunner.{h,cpp}`)

Zero Qt, strict `<cstdint>` / `<cstddef>` IWYU, zero `std::regex`, function names `< 30` chars:

1. **Enums & Value Objects:**
   - `enum class PostProcessMode : std::uint8_t { DirectCommand = 0U, InlinePosixShell, InlinePowerShell };`
   - `enum class PostProcessTrigger : std::uint8_t { Manual = 0U, AfterScrape, AfterRename, AfterNfoWrite };`
   - `enum class PostProcessScope : std::uint8_t { All = 0U, Movies, TvShows, Music };`
   - `struct PostProcessAction final`:
     - `std::string name{};` (`<= 64` chars)
     - `PostProcessMode mode{PostProcessMode::DirectCommand};`
     - `PostProcessTrigger trigger{PostProcessTrigger::Manual};`
     - `PostProcessScope scope{PostProcessScope::All};`
     - `bool enabled{true};`
     - `std::string command{};` (executable path/name for `DirectCommand`, or script body for inline modes; `<= 8 KiB`)
     - `std::vector<std::string> args{};` (template args, `<= 32` entries)
     - `std::uint32_t timeoutMs{30000U};` (clamped `[1000U, 600000U]`)
   - `struct PostProcessContext final`:
     - `PostProcessScope kind{PostProcessScope::Movies};`
     - `std::string title{};`, `originalTitle{};`, `year{};`, `path{};`, `relPath{};`, `dir{};`, `filename{};`, `stem{};`, `ext{};`, `imdb{};`, `tmdb{};`, `tvdb{};`, `edition{};`, `source{};`
     - Factory helpers: `fromMovie(rootDir, movie)`, `fromTvShow(rootDir, show)`, `fromSong(rootDir, song)`.
   - `struct PostProcessResult final`:
     - `DecodeError status{DecodeError::Ok};`
     - `std::vector<std::string> argv{};`
     - `std::string output{};` (UTF-8 captured stdout+stderr, capped at `1 MiB`)
     - `bool dryRun{false};`
     - `std::string errorMessage{};`

2. **Injectable Process Seam (`IProcessRunner`):**
   - `class IProcessRunner { public: virtual ~IProcessRunner() = default; [[nodiscard]] virtual DecodeError run(const std::vector<std::string>& argv, const ProcessPipeOpts& opts, const tfm::file::CancelToken& cancel, std::vector<std::uint8_t>& outBytes) = 0; };`
   - `class SystemProcessRunner final : public IProcessRunner` delegating to `runProcessPipe()`.

3. **Zero-Heap Slug Parsers & Bounded Template Renderer:**
   - `modeSlug` / `parseMode`, `triggerSlug` / `parseTrigger`, `scopeSlug` / `parseScope` (all `noexcept`, zero-heap).
   - `renderArg(std::string_view tmpl, const PostProcessContext& ctx, std::string& outArg)`: linear `${token}` scan (rejects unknown tokens, unterminated `${`, NUL bytes, or output `> 4096` bytes).
   - `buildArgv(const PostProcessAction& action, const PostProcessContext& ctx, std::vector<std::string>& outArgv, std::string& outError)`: validates non-empty command, rejects NUL bytes in any element, builds exact `argv` for `DirectCommand`, `InlinePosixShell`, or `InlinePowerShell` (resolving `pwsh` then `powershell` via `findExecutableInPath()` when needed).
   - `execute(IProcessRunner& runner, const PostProcessAction& action, const PostProcessContext& ctx, const tfm::file::CancelToken& cancel, bool dryRun = false)`: builds `argv`, respects `dryRun`, enforces `ProcessPipeOpts{clampedTimeout, 1 MiB, stopOnCap=true, mergeStderr=true}`, and returns `PostProcessResult`.

4. **Atomic Persistence (`PostProcessStore`):**
   - `<dataDir>/post_process.json` (`kMaxActions = 32U`, `kMaxConfigBytes = 128 KiB`), `toJson`/`fromJson`/`load`/`save` reusing `ConfigJsonReader`, `CatalogExporter::escapeJson()`, and `IFileSystem::writeAtomic()`.

### 3.2 Tier 2 — `FileManagerController` (`libs/FileManagerQt/FileManagerController.{h,cpp}`)

- Auto-load `<dataDir>/post_process.json` in constructor & `setDataDir()`.
- Allow injecting optional `IProcessRunner*` (`setProcessRunner()`), defaulting to `SystemProcessRunner`.
- Expose:
  - `postProcessActions()`, `upsertPostProcessAction()`, `removePostProcessAction()`, `previewPostProcessArgv()`, `runPostProcessAction(name, scope, row, dryRun, outResult)`.
  - Hook helper `runPostProcessHooks(trigger, scope, row)` invoked after `applyScrapedMovie()`/`applyScrapedShow()`/`applyScrapedSong()` (`AfterScrape`) and `writeMovieNfo()` (`AfterNfoWrite`) when matching enabled actions exist.

### 3.3 Tier 3 — `tfm-gui`, `tfm-cli`, and `tfm-tui`

- **`apps/gui-qt/PostProcessDialog.{h,cpp}`:**
  - Action selector list, editor fields (Name, Mode, Trigger, Scope, Command/Script, Args one-per-line, Timeout ms, Enabled), Save/Delete buttons, live resolved `argv` preview, `Dry Run` checkbox, `Run Now` button, and bounded output viewer.
  - Wired into `MainWindow` toolbar (`Post-Process...`) and Movies/TV Shows/Music row context menus (`Post-Process...`).
- **`apps/cli` (`CliTypes.h`, `CliParser.cpp`, `CliApp.cpp`):**
  - `tfm-cli postprocess list [--data-dir <dir>] [--json]`
  - `tfm-cli postprocess run <name> <dir> [--dry-run] [--data-dir <dir>] [--json]`
- **`apps/tui` (`TuiActions.{h,cpp}`):**
  - `TuiActions::runPostProcess()` running a named action against the selected workspace entity and displaying output in `modalLines`.

---

## 4. Verification & Edge-Case Test Plan

### 4.1 Step-by-Step Execution & Verification Gates

1. **Step 1 — Tier 1 `PostProcessRunner` & `PostProcessStore` (`libs/MediaCore`):**
   - Implement `PostProcessRunner.{h,cpp}` and register in `libs/MediaCore/CMakeLists.txt`.
   - *Verify:* Zero-Qt `TestMediaCore` builds with zero warnings and new `TestPostProcessRunner.cpp` passes.
2. **Step 2 — Tier 2 `FileManagerController` & Tier 3 `PostProcessDialog`, `MainWindow`, `tfm-cli`, `tfm-tui`:**
   - Wire persistence, hooks, dialog, CLI `postprocess list|run`, and TUI `runPostProcess()`.
   - *Verify:* `TestCliTui`, `TestFileManagerQt`, `tfm-cli`, `tfm-tui`, `tfm-gui` build cleanly with zero warnings.
3. **Step 3 — Full Regression & Compliance Gate:**
   - Run full CTest suite + all 4 static compliance checks (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`).
   - Mark Section 2.6 in [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) and Section 18 in [future_features.md](future_features.md) as *Implemented* / *Done*.

### 4.2 Edge-Case & MC/DC Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestPostProcessRunner.cpp` (`MediaCoreTests`) | 1. **Zero-Heap Slug Parsers (`ZeroHeapGuard`):** `modeSlug`/`parseMode`, `triggerSlug`/`parseTrigger`, `scopeSlug`/`parseScope` valid & invalid inputs.<br>2. **Template Rendering & Security:** expands all tokens from `Movie`/`TvShow`/`Song` (including disc-aware `VIDEO_TS` root dir); rejects unknown `${foo}`, unterminated `${title`, NUL bytes, and `> 4096` byte args; verifies metacharacters like `$(rm -rf /)` stay literal single `argv` elements.<br>3. **Mode Argv Construction (`DirectCommand` / `InlinePosixShell` / `InlinePowerShell`):** exact `argv` layout for all 3 modes; empty command rejected.<br>4. **Execution, Dry-Run, Timeout, Scope Filter & Cancel MC/DC:** `dryRun=true` never invokes `IProcessRunner`; `enabled=false` or scope mismatch skipped; `CancelToken` aborts cleanly; `Timeout` / `IoError` propagated.<br>5. **Persistence:** `PostProcessStore::save`/`load` round-trip, missing file -> Ok, corrupt & oversized JSON rejected, `kMaxActions` cap enforced. |
| `TestFileManagerQt.cpp` & `TestCliApp.cpp` | 1. `FileManagerController` saves/loads `post_process.json`, runs `PostProcessDialog` dry-run & mock execution, and triggers `AfterNfoWrite` hook.<br>2. `tfm-cli postprocess list --json` and `postprocess run <name> <dir> --dry-run --json` + `UsageError` validation. |
