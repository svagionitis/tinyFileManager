# Detailed Implementation Plan: Sync Include/Exclude, Size & Time-Span Filters

> Parent roadmap: [future_features.md](future_features.md) | Sync transports spec: [sync_transports_v1.md](protocols/sync_transports_v1.md)

## 1. Objective & Architectural Constraints

Add FreeFileSync-inspired **global and per-folder-pair include/exclude globs**, **min/max file size bounds**, and **modification-age (time-span) filters** to `SyncPlanner` and `SyncEngine` (`libs/SyncCore`), exposed across `tfm-cli` and `tfm-gui`.

### Non-Negotiable Invariants
- **Tier 1 Zero-Qt & Zero-Regex Core (`libs/SyncCore`):** Glob matching, size bounds, and time-span evaluation use pure C++17 with zero Qt dependencies and **zero `std::regex`** (ReDoS-proof iterative bounded matcher).
- **Zero-Heap Evaluation Fast Path (CERT ERR55-CPP):** `SyncFilter::matchGlob()`, `SyncFilter::acceptsSet()`, and `SyncFilter::accepts()` are `noexcept` and allocate zero heap memory per entry (`ZeroHeapGuard` verified).
- **No False Deletes on Excluded Files (FreeFileSync Invariant):** Excluded entries must be filtered uniformly from **all three** manifests (`baseline`, `local`, `remote`) before 3-way diffing and `collapseMoves()`. Filtering only `local` would falsely interpret an excluded file as deleted and schedule `DeleteRemote`.
- **Deterministic Offline Clock:** Time-span filters evaluate strictly against an injected `nowEpochMs` timestamp (`SyncConfig::nowEpochMs`), never calling wall-clock APIs inside `SyncPlanner`.
- **Backward Compatibility:**
  - Existing 5-argument `SyncPlanner::plan()` remains unchanged.
  - Default `SyncFilterSet` (empty include/exclude, `minSize=0`, `maxSize=0`, `TimeSpanUnit::None`) passes 100% of files identically to current behavior.
  - New fields on `SyncConfig` and `SyncSummary` are appended at the end of each struct.

---

## 2. System Architecture

### ASCII Diagram: 3-Way Filtered Sync Planning

```
+-------------------------------------------------------------------------------+
|               SYNC INCLUDE/EXCLUDE, SIZE & TIME-SPAN FILTERS                  |
|                                                                               |
|  [Filter Configuration]                                                       |
|   • Global SyncFilterSet (include[], exclude[], min/max bytes, timeSpan)      |
|   • Per-Pair FolderPairFilter (InheritAndMerge OR OverrideGlobal)             |
|       │                                                                       |
|       ▼                                                                       |
|  [Tier 1: SyncFilter (libs/SyncCore, pure C++17, noexcept 0-heap)]            |
|   1. Include globs: empty -> match all; else match >= 1 glob (*, **, ?, dir/) |
|   2. Exclude globs: match any -> REJECT (exclude always wins over include)    |
|   3. Size bounds: [minSizeBytes, maxSizeBytes] (0 = unbounded)                |
|   4. Time-span: mtime >= nowEpochMs - spanMs (Hours/Days/Weeks/Months/Years)  |
|       │                                                                       |
|       ▼  Filter baseline, local, AND remote symmetrically                     |
|  [SyncPlanner::planFiltered()]                                                |
|   • Excluded paths never generate Push/Pull/Delete/Conflict/Move              |
|   • Reports `filteredOut` count in SyncSummary                                |
|       │                                                                       |
|       ├───────────────────────────────┐                                       |
|       ▼                               ▼                                       |
|  [tfm-cli sync once]             [FileManagerQt + tfm-gui]                    |
|   --include <glob> (repeatable)   • SyncConfig filter forwarding              |
|   --exclude <glob> (repeatable)   • SyncFilterDialog (glob editor, size,      |
|   --min-size / --max-size           time-span, live path tester)              |
|   --max-age-days / --max-age-hrs                                              |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Filter Evaluation Order

```mermaid
flowchart TD
    IN["SyncEntry (path, size, mtime)"] --> INC{"Include globs empty OR matches any?"}
    INC -->|No| REJ["Excluded (Filtered Out)"]
    INC -->|Yes| EXC{"Matches any Exclude glob?"}
    EXC -->|Yes| REJ
    EXC -->|No| SZ{"Size within [minSize, maxSize]?"}
    SZ -->|No| REJ
    SZ -->|Yes| AGE{"mtime within Time-Span window?"}
    AGE -->|No| REJ
    AGE -->|Yes| ACC["Accepted into 3-Way SyncPlanner"]
```

---

## 3. Data Model & API Design (Tier 1 — `libs/SyncCore`)

### 3.1 `libs/SyncCore/SyncFilter.{h,cpp}`

```cpp
enum class GlobCaseMode : std::uint8_t {
    Insensitive = 0U, ///< ASCII case-insensitive (portable Windows/Linux default).
    Sensitive         ///< Exact ASCII case match.
};

enum class TimeSpanUnit : std::uint8_t {
    None = 0U, ///< No modification-age filter.
    Hours,     ///< Last N hours relative to nowEpochMs.
    Days,      ///< Last N days (N * 86,400,000 ms).
    Weeks,     ///< Last N weeks (N * 7 days).
    Months,    ///< Last N months (N * 30 days).
    Years      ///< Last N years (N * 365 days).
};

enum class PairFilterMode : std::uint8_t {
    InheritAndMerge = 0U, ///< Combine pair rules with global rules (default).
    OverrideGlobal        ///< Replace global rules with pair rules for this pair.
};

struct SyncFilterSet final {
    std::vector<std::string> includePatterns{}; ///< Empty = include all ("*").
    std::vector<std::string> excludePatterns{}; ///< Exclude overrides include.
    std::uint64_t minSizeBytes{0U};             ///< 0 = no lower bound.
    std::uint64_t maxSizeBytes{0U};             ///< 0 = no upper bound.
    TimeSpanUnit timeSpanUnit{TimeSpanUnit::None};
    std::uint32_t timeSpanValue{0U};            ///< Positive count when unit != None.
    std::int64_t minMtimeMs{0};                 ///< Optional explicit epoch lower bound (0 = none).
    std::int64_t maxMtimeMs{0};                 ///< Optional explicit epoch upper bound (0 = none).
    GlobCaseMode caseMode{GlobCaseMode::Insensitive};

    [[nodiscard]] bool isDefault() const noexcept;
};

struct FolderPairFilter final {
    PairFilterMode mode{PairFilterMode::InheritAndMerge};
    SyncFilterSet filter{};
};
```

### 3.2 Bounded Glob Semantics (`SyncFilter::matchGlob` — `noexcept`, zero-heap)
- **Supported syntax:**
  - `*`: matches any sequence of characters within a segment (or whole path when pattern has no `/`).
  - `**`: matches zero or more path segments (e.g. `**/cache/*.tmp`, `logs/**/*.log`).
  - `?`: matches any single non-`/` character.
  - Trailing `/` (e.g. `.git/`, `tmp/`, `sub/cache/`): matches any file whose path starts with or contains that directory segment.
  - Leading `/` (e.g. `/root-only.txt`): anchors match to the root of the relative path (does not match `sub/root-only.txt`).
  - Bare pattern without `/` (e.g. `*.tmp`, `Thumbs.db`): matches either the full path or the basename segment.
- **ReDoS Prevention:** Iterative matcher with a hard step cap (`kMaxMatchSteps = 4096`) and pattern length cap (`kMaxPatternLen = 512`).
- **Global + Per-Pair Merge Semantics (`SyncFilter::accepts`):**
  - `OverrideGlobal`: evaluate `acceptsSet(entry, pair.filter, nowEpochMs)` only.
  - `InheritAndMerge`: entry must pass `acceptsSet(entry, global, nowEpochMs)` **AND** `acceptsSet(entry, pair.filter, nowEpochMs)` (so pair-level excludes add to global excludes, pair-level includes narrow global includes, and size/age bounds intersect cleanly without copying vectors!).

### 3.3 `SyncPlanner` & `SyncEngine` Extensions
- `SyncPlanner::planFiltered(baseline, local, remote, variant, mtimeToleranceMs, globalFilter, pairFilter, nowEpochMs, outFilteredOut = nullptr)`
- `SyncConfig`: append `SyncFilterSet globalFilter{};` and `FolderPairFilter pairFilter{};`.
- `SyncSummary`: append `std::size_t filteredOut{0U};`.
- `SyncEngine::syncOnce()`: invoke `SyncPlanner::planFiltered()` and record `outSummary.filteredOut`.

---

## 4. Step-by-Step Implementation Plan

### Step 1: Implement `SyncFilter` (`libs/SyncCore`) & Zero-Heap / MC/DC Unit Tests
- **Files:**
  - `libs/SyncCore/SyncFilter.h` & `libs/SyncCore/SyncFilter.cpp` (registered in `libs/SyncCore/CMakeLists.txt`)
  - `tests/SyncCoreTests/TestSyncFilter.cpp` (registered in `tests/SyncCoreTests/CMakeLists.txt`)
- **Verify:**
  - `ZeroHeapGuard` verifies 0 heap allocations in `matchGlob()`, `acceptsSet()`, and `accepts()`.
  - Glob edge cases: `*`, `**`, `?`, leading `/` root-anchor, trailing `/` directory exclude, case-insensitive vs case-sensitive, ReDoS adversarial pattern (`*a*a*a*...*b`), inverted size bounds (`min > max`), overflow-safe large time spans (`Years = 100000`), `InheritAndMerge` vs `OverrideGlobal`.

### Step 2: Integrate `SyncFilter` into `SyncTypes`, `SyncPlanner`, and `SyncEngine`
- **Files:**
  - `libs/SyncCore/SyncTypes.h` (append `globalFilter`, `pairFilter` to `SyncConfig`; append `filteredOut` to `SyncSummary`)
  - `libs/SyncCore/SyncPlanner.{h,cpp}` (`planFiltered()` filtering `baseline`, `local`, and `remote` symmetrically)
  - `libs/SyncCore/SyncEngine.cpp` (call `SyncPlanner::planFiltered()` and populate `outSummary.filteredOut`)
- **Verify:**
  - Extend `tests/SyncCoreTests/TestSyncPlannerAndConflicts.cpp` and `tests/SyncCoreTests/TestSyncEngine.cpp`:
    - Verify excluded previously-synced files do **not** emit `DeleteRemote` or `DeleteLocal`.
    - Verify excluded files do not participate in `collapseMoves()`.
    - Verify `SyncEngine::syncOnce()` skips `*.tmp`, oversized files, and stale files while syncing matching files and reporting `summary.filteredOut`.

### Step 3: CLI (`tfm-cli sync once`) & Qt6 GUI (`SyncFilterDialog`) Integration
- **CLI (`apps/cli`):**
  - `CliTypes.h`, `CliParser.cpp`, `CliApp.cpp`:
    - Add repeatable `--include <glob>`, `--exclude <glob>`, `--min-size <bytes>` (already exists for `dup` — reuse or map per command!), `--max-size <bytes>`, `--max-age-days <N>`, `--max-age-hours <N>` to `tfm-cli sync once`.
    - Pass `SyncFilterSet` into `SyncConfig::globalFilter` and emit `filteredOut` in JSON/text output.
- **Tier 2 (`libs/FileManagerQt`) & Tier 3 (`apps/gui-qt`):**
  - `FileManagerController.{h,cpp}`: store active `tfm::sync::SyncFilterSet syncFilter_` with getter/setter and forward into `SyncConfig::globalFilter` inside `runFolderSync()`.
  - `apps/gui-qt/SyncFilterDialog.{h,cpp}` (registered in `apps/gui-qt/CMakeLists.txt`): modal dialog with Include/Exclude glob text boxes, Min/Max size spinboxes, Time-Span unit + count controls, and live `"Test Path"` preview (`Included` / `Excluded`).
  - `apps/gui-qt/MainWindow.{h,cpp}`: add `Sync Filters...` toolbar action opening `SyncFilterDialog`.
- **Verify:**
  - Extend `tests/CliTuiTests/TestCliParser.cpp`, `TestCliApp.cpp`, and `tests/FileManagerQtTests/TestFileManagerQt.cpp`.

### Step 4: Full Verification & Compliance Gate
- **Checks:**
  - Full `RelWithDebInfo` build with `/W4` + `/WX` (zero warnings).
  - Full CTest suite (100% pass, including `TestFileManagerQt`).
  - All 4 static compliance scripts:
    - `verify_iwyu_cstdint.py --strict`
    - `verify_function_lengths.py libs apps tests`
    - `verify_type_conversions.py libs apps tests`
    - `verify_relative_paths.py --strict`
  - Mark **Sync Include/Exclude, Size & Time-Span Filters** as *Done* in [future_features.md](future_features.md).

---

## 5. Risk & Edge-Case Matrix

| Edge Case | Mitigation | Test Coverage |
| :--- | :--- | :--- |
| Excluded file already in baseline causes false `DeleteRemote` | Filter `baseline`, `local`, and `remote` identically before 3-way diff | `TestSyncPlannerAndConflicts` no-false-delete test |
| Adversarial ReDoS glob (`*a*a*a*...*z`) | Iterative matcher with `kMaxMatchSteps = 4096`, zero `std::regex` | `TestSyncFilter` ReDoS step-cap test |
| `minSizeBytes > maxSizeBytes` (both non-zero) | Returns `false` deterministically for all entries | `TestSyncFilter` inverted-size test |
| Huge `timeSpanValue` overflowing `int64_t` ms | Overflow-checked multiplication clamping to safe bound | `TestSyncFilter` overflow-clamp test |
| `nowEpochMs == 0` when time-span filter enabled | Treated cleanly (`cutoff = nowEpochMs - spanMs`; negative cutoff still valid) | `TestSyncFilter` boundary clock test |
| Per-pair `OverrideGlobal` vs `InheritAndMerge` | Explicit `PairFilterMode` enum; `OverrideGlobal` ignores global excludes | `TestSyncFilter` pair-mode matrix test |
| Flag collision between `dup --min-size` and `sync --min-size` | Dispatch `--min-size` by `res.request.command` in `CliParser` | `TestCliParser` sync filter flag test |
