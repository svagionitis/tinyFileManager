# Implementation Plan: Empty Directory Cleanup & Renamer Presets

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [implementation_plan.md](implementation_plan.md) | [batch_rename_journal_wiring_plan.md](batch_rename_journal_wiring_plan.md)

## 1. Problem Statement

Section **2.5 (Renamer Engine & Template System — Empty Directory Cleanup & Presets)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) identifies two missing tinyMediaManager renamer ergonomics features:

1. **Empty Directory Cleanup:** [RenamerEngine::applyPlan()](../libs/FileCore/RenamerEngine.cpp#L345-L430) moves primary files and sidecars out of old folders but never removes the now-empty source directories left behind (e.g., `Dune.2021.1080p.WEB-DL/` after moving files into `Dune (2021)/`).
2. **Saved Named Renamer Presets:** There is no persistent store for named `(dirTemplate, fileTemplate, cleanupEmptyDirs)` presets, so users must re-type templates every time across GUI and CLI.

---

## 2. Target Architecture

### ASCII Diagram: Empty-Dir Cleanup & Preset Store Flow

```
+-------------------------------------------------------------------------------+
|               EMPTY DIRECTORY CLEANUP & NAMED RENAMER PRESETS                 |
|                                                                               |
|  [RenamerPresets (libs/FileCore/RenamerPresets.{h,cpp})]                      |
|    • Built-in defaults:                                                       |
|        - "Kodi Movie"     : dir="${title} (${year})"  file="${title} (${year})"|
|        - "Movie + Quality": dir="${title} (${year})"  file="${title} (${year}) [${resolution}]"
|        - "Flat Movie"     : dir=""                    file="${title} (${year})"|
|        - "TV Season"      : dir="${title}/Season ${season:02}"                |
|                             file="${title} - S${season:02}E${episode:02}"     |
|    • Persisted at <dataDir>/rename_presets.json via writeAtomic()             |
|    • Bounded (<= 64 presets, <= 128 KiB), zero std::regex, corrupt-safe       |
|                                                                               |
|  [RenamerEngine::pruneEmptyDirs() (libs/FileCore/RenamerEngine.{h,cpp})]      |
|    • Triggered post-apply when RenameApplyOptions::cleanupEmptyDirs == true   |
|    • Never removes rootDir itself (boundary guard)                            |
|    • Iteratively climbs parent chain (cap <= 64 levels):                      |
|        listDir(dir) empty? -> removeFile(dir) -> parent -> stop when non-empty|
|    • Records RenameResult::removedDirs count                                  |
|                                                                               |
|  [Clients]                                                                    |
|    • GUI: RenamePreviewDialog (preset combo + Save/Delete + Clean Empty box)  |
|    • CLI: tfm-cli rename --preset <name> --clean-empty-dirs                   |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Post-Rename Pruning & Preset Resolution

```mermaid
flowchart TD
    START["User opens RenamePreviewDialog or runs tfm-cli rename"] --> PRESET{"Preset selected?"}
    PRESET -->|Yes| LOAD["Load (dirTemplate, fileTemplate, cleanupEmptyDirs)<br/>from RenamerPresets"]
    PRESET -->|No| MANUAL["Use explicit template & options"]
    LOAD --> PLAN["RenamerEngine::buildPlan()"]
    MANUAL --> PLAN

    PLAN --> APPLY["RenamerEngine::applyPlan(plan, fs, journalPath, opts)"]
    APPLY --> OK{"error == Ok?"}
    OK -->|No| RB["Rollback moves (never prune on failed rename)"]
    OK -->|Yes| CLEAN{"opts.cleanupEmptyDirs?"}

    CLEAN -->|No| DONE["Return RenameResult { appliedCount, removedDirs=0 }"]
    CLEAN -->|Yes| PRUNE["pruneEmptyDirs(fs, rootDir, sourceParents)"]
    PRUNE --> LOOP{"dir != rootDir && listDir(dir).empty()?"}
    LOOP -->|Yes| RM["fs.removeFile(dir) -> ++removedDirs -> step to parent"]
    RM --> LOOP
    LOOP -->|No| DONE
```

---

## 3. Detailed Component Design

### 3.1 `RenamerEngine` Empty-Dir Pruning (`libs/FileCore/RenamerEngine.{h,cpp}`)

1. **Extend `RenameResult`:**
   - Add `std::size_t removedDirs{0U};` (default `0U`, backward-compatible).
2. **Add `struct RenameApplyOptions final`:**
   ```cpp
   struct RenameApplyOptions final {
       std::string_view journalPath{};
       bool cleanupEmptyDirs{false};
       std::string_view rootDir{}; ///< Boundary directory that must never be deleted.
   };
   ```
3. **Add `RenamerEngine::pruneEmptyDirs()`:**
   - Signature:
     ```cpp
     [[nodiscard]] static std::size_t pruneEmptyDirs(
         IFileSystem& fs,
         std::string_view rootDir,
         const std::vector<std::string>& startDirs);
     ```
   - Normalizes trailing slashes and converts backslashes to `/` for boundary comparison against `rootDir`.
   - Hard recursion-free cap `constexpr std::size_t kMaxPruneDepth{64U};`.
   - For each `dir` in `startDirs`, climbs iteratively while:
     - `!cur.empty()`
     - `cur` is strictly beneath `rootDir` (never equal to or outside `rootDir`, checked via segment-boundary prefix match)
     - `fs.exists(cur)` is true
     - `fs.listDir(cur, entries) == FileError::Ok` and `entries.empty()`
     - `fs.removeFile(cur) == FileError::Ok` -> `++removed;`
     - Wait: if `removeFile()` returns error or directory is non-empty, stop climbing that branch immediately.
   - Note: `std::filesystem::remove()` in `LocalFileSystem::removeFile()` removes empty directories on both Windows and POSIX. On POSIX, `removeFile()` already calls `syncDir(parent)`.
4. **Additive `applyPlan()` overload:**
   - Keep existing `applyPlan(plan, fs, journalPath = {})` unchanged (delegates cleanly or remains default).
   - Add `applyPlanWithOpts(const RenamePlan& plan, IFileSystem& fs, const RenameApplyOptions& opts)` which:
     - Runs the exact same journaled rename + rollback logic.
     - Only when `result.error == RenameError::Ok && opts.cleanupEmptyDirs && !opts.rootDir.empty()`, collects parent directories of `plan.items[*].fromPath` and sets `result.removedDirs = pruneEmptyDirs(fs, opts.rootDir, parents)`.

### 3.2 `RenamerPresets` (`libs/FileCore/RenamerPresets.{h,cpp}`)

1. **Data model:**
   ```cpp
   struct RenamerPreset final {
       std::string name{};
       std::string dirTemplate{};
       std::string fileTemplate{};
       bool cleanupEmptyDirs{false};
       bool isBuiltIn{false};
   };
   ```
2. **Store API (zero Qt, zero `std::regex`, bounded `<= 64` user presets, `<= 128 KiB`):**
   - `static constexpr std::string_view kDefaultFileName{"rename_presets.json"};`
   - `static constexpr std::size_t kMaxPresets{64U};`
   - `static constexpr std::size_t kMaxFileBytes{128U * 1024U};`
   - `[[nodiscard]] static std::vector<RenamerPreset> builtInPresets();` (4 read-only defaults: `Kodi Movie`, `Movie + Quality`, `Flat Movie`, `TV Season`)
   - `[[nodiscard]] static FileError load(const IFileSystem& fs, std::string_view path, std::vector<RenamerPreset>& outUserPresets);` (missing file -> `Ok` with empty list; corrupt/oversized -> `IoError` without crashing)
   - `[[nodiscard]] static FileError save(IFileSystem& fs, std::string_view path, const std::vector<RenamerPreset>& userPresets);` (persists via `writeAtomic()`, auto-creating parent dirs)
   - `[[nodiscard]] static bool upsertPreset(std::vector<RenamerPreset>& userPresets, const RenamerPreset& preset);` (validates non-empty trimmed name `<= 64` chars, non-empty `fileTemplate`, rejects cap overflow)
   - `[[nodiscard]] static bool removePreset(std::vector<RenamerPreset>& userPresets, std::string_view name);`
   - `[[nodiscard]] static const RenamerPreset* findPreset(const std::vector<RenamerPreset>& allPresets, std::string_view name) noexcept;` (ASCII case-insensitive match)
3. **Wire format:** compact line/JSON format matching repository hand-written parser conventions (no external JSON dependency in `FileCore`), escaping control characters and validating lengths.

### 3.3 Client Integration (`FileManagerController`, `RenamePreviewDialog`, `CliParser`/`CliApp`)

1. **`FileManagerController` (`libs/FileManagerQt/FileManagerController.{h,cpp}`):**
   - Add `cleanupEmptyDirs` optional parameter to `applyRename()` (default `false`) forwarding to `RenamerEngine::applyPlanWithOpts()`.
   - Add `renamePresets()`, `saveRenamePreset(preset)`, and `deleteRenamePreset(name)` backed by `<dataDir>/rename_presets.json`.
2. **`RenamePreviewDialog` (`apps/gui-qt/RenamePreviewDialog.{h,cpp}`):**
   - Add preset `QComboBox`, `"Save Preset..."` button, `"Delete"` button (disabled for built-in presets), and `"Remove empty source folders"` `QCheckBox`.
   - Selecting a preset populates `templateEdit_` and `cleanupEmptyCheck_` and refreshes preview.
3. **`tfm-cli rename` (`apps/cli/CliTypes.h`, `CliParser.cpp`, `CliApp.cpp`):**
   - Add `--preset <name>` and `--clean-empty-dirs` flags.
   - Load presets from `<dataDir>/rename_presets.json` (plus built-ins); unknown preset name returns `CliExitCode::UsageError`.

---

## 4. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `RenameApplyOptions`, `pruneEmptyDirs()`, `applyPlanWithOpts()`, and `removedDirs` in `libs/FileCore/RenamerEngine.{h,cpp}` | `TestFileCore` compiles with 0 warnings and passes pruning edge-case tests |
| **2** | Create `libs/FileCore/RenamerPresets.{h,cpp}` and register in `libs/FileCore/CMakeLists.txt` | `TestFileCore` compiles with 0 warnings and passes preset CRUD + corrupt-file tests |
| **3** | Wire into `FileManagerController`, `RenamePreviewDialog`, `CliParser`, and `CliApp` | `TestCliTui`, `TestFileManagerQt`, and `tfm-gui` compile with 0 warnings |
| **4** | Run full CTest regression suite, all 4 static compliance scripts, and update [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | Full CTest + compliance scripts pass |

---

## 5. Edge-Case & Characterization Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `tests/FileCoreTests/TestRenamerEngine.cpp` | 1. **Nested Empty-Dir Pruning:** moving files from `/lib/Old/Sub/movie.mkv` -> `/lib/New/movie.mkv` prunes `Sub/` and `Old/` (`removedDirs == 2`) while never deleting `/lib`.<br>2. **Non-Empty Sibling Preservation:** if `/lib/Old/keep.txt` exists, `Old/` is preserved (`removedDirs == 0`).<br>3. **Rollback Never Prunes:** failed mid-batch rename triggers rollback and leaves all source directories untouched.<br>4. **Boundary Escape Guard:** passing a `startDir` outside `rootDir` (e.g., `/other/dir` when `rootDir = /lib`) removes 0 directories.<br>5. **`RenamerPresets` Round-Trip & Resilience:** built-in defaults present; `upsertPreset` / `removePreset` / `save` / `load` round-trip; cap (`> 64`), empty name, oversized (`> 128 KiB`), and corrupt payload rejected cleanly. |
| `tests/CliTuiTests/TestCliParser.cpp` & `TestCliApp.cpp` | `--preset "Flat Movie" --clean-empty-dirs` parsed and applied cleanly; unknown `--preset` rejected cleanly. |
| `tests/FileManagerQtTests/TestFileManagerQt.cpp` | `FileManagerController` preset save/load/delete round-trip and `applyRename(..., cleanupEmptyDirs=true)` removes vacated source folder. |
