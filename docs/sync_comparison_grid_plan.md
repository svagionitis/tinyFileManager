# Detailed Implementation Plan: Pre-Sync Comparison Grid & Per-Row Overrides (`tfm-gui`)

> Parent roadmap: [future_features.md](future_features.md) | Lock & Free-Space plan: [sync_lock_and_freespace_plan.md](sync_lock_and_freespace_plan.md)

## 1. Objective & Architectural Constraints

Provide a FreeFileSync-style **side-by-side Pre-Sync Comparison Grid** in `tfm-gui` that lets users preview every planned `SyncAction` before any file is modified, toggle individual files on/off (`Skip`), or override action directions (`Push` / `Pull` / `Skip` / `Default`) and then apply the exact overridden plan with full `.tfm.lock` and pre-flight free-space protection.

### Non-Negotiable Invariants
- **Strict 3-Tier Separation:**
  - **Tier 1 (`libs/SyncCore`, zero Qt):** `SyncActionOverride`, override validation (`canOverride()` — `noexcept` zero-heap), `applyPlanOverrides()`, `SyncEngine::planOnce()` (read-only), and `SyncEngine::executePlan()` (locked + space-checked).
  - **Tier 2 (`libs/FileManagerQt`):** `SyncPlanModel` (`QAbstractTableModel`) and `FileManagerController::compareFolders()` / `applySyncPlan()`.
  - **Tier 3 (`apps/gui-qt`):** `SyncComparisonWidget` talking exclusively to `FileManagerController` and `SyncPlanModel`.
- **Zero Mutations During Compare:** `SyncEngine::planOnce()` never writes files, never archives versions, never mutates `.tfm-sync/sync.tfm_db`, and never leaves `.tfm.lock` behind.
- **Safe Override Validation (CERT ERR55-CPP):** `canOverride(action, override)` is `noexcept` with zero heap allocations and rejects physically impossible overrides (e.g., `Push` when `localEntry` is absent, or `Pull` when `remoteEntry` is absent).
- **Pre-Flight Space Reflects Overrides:** `executePlan()` runs `FreeSpaceChecker::verify()` against the *overridden* `SyncPlan`, so unchecking/skipping large files immediately reduces required destination bytes.
- **Backward Compatibility:** `SyncEngine::syncOnce()` preserves its exact existing signature and behavior by delegating through the shared planning/execution helpers.

---

## 2. System Architecture

### ASCII Diagram: 3-Tier Pre-Sync Preview & Override Pipeline

```
+-------------------------------------------------------------------------------+
|              PRE-SYNC COMPARISON GRID & PER-ROW OVERRIDES                     |
|                                                                               |
|  [Tier 3: apps/gui-qt — SyncComparisonWidget (MainWindow Sync Page)]          |
|    • Toolbar: Local / Remote paths, Variant, [Compare], [Filters], [Apply]    |
|    • Override Bar: [-> Push] [<- Pull] [Skip] [Reset] + Live Byte Summary     |
|    • Side-by-Side QTableView: [✓ | Local | Size | Action | Remote | Size]     |
|         │                                                                     |
|         ▼                                                                     |
|  [Tier 2: libs/FileManagerQt — FileManagerController & SyncPlanModel]         |
|    • compareFolders() -> SyncEngine::planOnce() -> SyncPlanModel::setPlan()   |
|    • setRowOverride() / setData(CheckStateRole) -> recompute live byte totals |
|    • applySyncPlan()  -> SyncEngine::executePlan(model.effectivePlan())       |
|         │                                                                     |
|         ▼                                                                     |
|  [Tier 1: libs/SyncCore — Pure C++17 Zero-Qt]                                 |
|    • SyncEngine::planOnce(outPlan, outFiltered)    [read-only scan & plan]    |
|    • SyncPlanOverrides::canOverride() / apply()    [0-heap validated rewrite] |
|    • SyncEngine::executePlan(plan, outSummary)     [lock -> space -> copy]    |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Compare -> Override -> Apply Lifecycle

```mermaid
flowchart TD
    CMP["User clicks Compare"] --> PLAN["SyncEngine::planOnce() (Read-Only)"]
    PLAN --> MODEL["SyncPlanModel::setPlan(plan)"]
    MODEL --> GRID["Side-by-Side Comparison Grid"]
    GRID --> EDIT{"User Toggles Check / Override?"}
    EDIT -->|Push / Pull / Skip / Reset| VAL["SyncPlanOverrides::canOverride()"]
    VAL -->|Valid| UPD["Update Row Override & Live FreeSpaceChecker Totals"]
    VAL -->|Invalid e.g. Push missing local| IGN["Reject Override (Keep Prior State)"]
    UPD --> GRID
    IGN --> GRID
    GRID --> APPLY["User clicks Apply Sync"]
    APPLY --> EFF["effectivePlan = SyncPlanModel::effectivePlan()"]
    EFF --> EXEC["SyncEngine::executePlan() (Lock -> FreeSpace -> Copy -> Unlock)"]
    EXEC --> DONE["Emit syncCompleted() & Refresh Conflicts"]
```

---

## 3. Data Model & API Design

### 3.1 `libs/SyncCore/SyncTypes.h` & `SyncPlanOverrides.{h,cpp}`

Append `SyncActionOverride` to `SyncTypes.h`:
```cpp
enum class SyncActionOverride : std::uint8_t {
    Default = 0U, ///< Keep the action computed by SyncPlanner.
    Push,         ///< Force PushFile (requires localEntry).
    Pull,         ///< Force PullFile (requires remoteEntry).
    Skip          ///< Suppress execution (rewritten to SyncActionKind::NoOp).
};
```

New zero-Qt helper `SyncPlanOverrides`:
```cpp
class SyncPlanOverrides final {
public:
    /// @brief Zero-heap check whether override is valid for action.
    [[nodiscard]] static bool canOverride(const SyncAction& action,
                                          SyncActionOverride ovr) noexcept;

    /// @brief Apply a validated override to a single SyncAction in place.
    [[nodiscard]] static bool applySingle(SyncAction& action,
                                          SyncActionOverride ovr) noexcept;

    /// @brief Build a new SyncPlan by applying parallel per-row overrides.
    [[nodiscard]] static SyncPlan applyAll(
        const SyncPlan& basePlan,
        const std::vector<SyncActionOverride>& overrides);
};
```
- `canOverride()` rules (MC/DC tested):
  - `Default` / `Skip`: always `true`.
  - `Push`: `action.localEntry.has_value()`.
  - `Pull`: `action.remoteEntry.has_value()`.
- `applySingle()` rules:
  - `Default`: returns `true` (no change).
  - `Skip`: sets `kind = SyncActionKind::NoOp`, `conflictKind = ConflictKind::None`, `moveFromPath.reset()`.
  - `Push`: if `localEntry.has_value()`, sets `kind = SyncActionKind::PushFile`, clears `conflictKind` & `moveFromPath`.
  - `Pull`: if `remoteEntry.has_value()`, sets `kind = SyncActionKind::PullFile`, clears `conflictKind` & `moveFromPath`.

### 3.2 `libs/SyncCore/SyncEngine.{h,cpp}`

Add two public methods alongside existing `syncOnce()`:
```cpp
[[nodiscard]] SyncError planOnce(SyncPlan& outPlan, std::size_t& outFilteredOut);
[[nodiscard]] SyncError executePlan(const SyncPlan& plan, SyncSummary& outSummary);
```
- `planOnce()` connects the channel if needed, loads baseline, scans local + remote, and populates `outPlan` via `SyncPlanner::planFiltered()`.
- `executePlan()` acquires `.tfm.lock` (local & remote via RAII), verifies free space via `FreeSpaceChecker::verify()` on the supplied `plan`, executes actions, rescans local, saves baseline, and publishes manifest.
- `syncOnce()` acquires locks once, plans, verifies free space, and executes in one atomic cycle (unchanged semantics for CLI and background syncs).

### 3.3 `libs/FileManagerQt/SyncPlanModel.{h,cpp}` & `FileManagerController.{h,cpp}`

`SyncPlanModel` (`QAbstractTableModel`) columns:
| Col | Header | Content | Role Support |
| :--- | :--- | :--- | :--- |
| `0` | `Include` | Checkbox (`Checked` when effective action != `NoOp`) | `Qt::CheckStateRole`, `Qt::ItemIsUserCheckable` |
| `1` | `Local Path` | `localEntry->path` or `(missing)` | `Qt::DisplayRole` |
| `2` | `Local Size` | Formatted size (`formatFileSize`) or `-` | `Qt::DisplayRole` |
| `3` | `Action` | `-> Push`, `<- Pull`, `-> Move`, `<- Move`, `x Del Local`, `x Del Remote`, `! Conflict`, `- Skip` | `Qt::DisplayRole`, `kOverrideRole` |
| `4` | `Remote Path` | `remoteEntry->path` or `(missing)` | `Qt::DisplayRole` |
| `5` | `Remote Size` | Formatted size (`formatFileSize`) or `-` | `Qt::DisplayRole` |
| `6` | `Status` | `Planned`, `Overridden`, `Skipped`, `Conflict` | `Qt::DisplayRole` |

`SyncPlanSummary` struct returned by `SyncPlanModel::summary()`:
- `pushCount`, `pullCount`, `deleteCount`, `skipCount`, `conflictCount`, `localRequiredBytes`, `remoteRequiredBytes`.

`FileManagerController` additions (appended at end of private members):
- `SyncPlanModel syncPlanModel_{this};` + `syncPlanModel()` accessor.
- `Q_INVOKABLE bool compareFolders(localDir, remoteDir, variant, conflictPolicy);`
- `Q_INVOKABLE bool applySyncPlan();`
- Signal: `void syncPlanUpdated(int rowCount, qint64 localBytes, qint64 remoteBytes);`

### 3.4 `apps/gui-qt/SyncComparisonWidget.{h,cpp}` & `MainWindow.{h,cpp}`

- New `SyncComparisonWidget` (`QWidget`) embedded as page index `4` (`Sync`) in `MainWindow`:
  - Top controls: `localDirEdit_`, `remoteDirEdit_`, `variantCombo_` (`Two-Way`, `Mirror`, `Update`), `Compare` button, `Filters...` button, `Apply Sync` button.
  - Override toolbar: `-> Push`, `<- Pull`, `Skip`, `Reset All`, plus live summary `QLabel` (`Push: N (X) | Pull: M (Y) | Skip: K`).
  - Vertical `QSplitter`: top `QTableView` bound to `controller_.syncPlanModel()`, bottom `QTableView` bound to `controller_.conflictModel()` (preserves existing conflict panel).

---

## 4. Step-by-Step Implementation Plan

### Step 1: Tier 1 `SyncCore` — `SyncPlanOverrides`, `SyncEngine::planOnce()`, `SyncEngine::executePlan()`
- **Files:**
  - `libs/SyncCore/SyncTypes.h` (add `SyncActionOverride`)
  - `libs/SyncCore/SyncPlanOverrides.{h,cpp}` (registered in `libs/SyncCore/CMakeLists.txt`)
  - `libs/SyncCore/SyncEngine.{h,cpp}`
  - `tests/SyncCoreTests/TestSyncPlanOverrides.cpp` (registered in `tests/SyncCoreTests/CMakeLists.txt`)
- **Verify:**
  - `ZeroHeapGuard` verifies 0 heap allocations in `SyncPlanOverrides::canOverride()` and `applySingle()`.
  - MC/DC tests cover all valid/invalid override combinations (`Push` on remote-only fails, `Pull` on local-only fails, `Skip` on conflict clears conflict, `Push` on conflict resolves to `PushFile`).
  - End-to-end `SyncEngine` test: `planOnce()` leaves filesystems untouched; overriding a conflict to `Push` and a large file to `Skip` followed by `executePlan()` pushes the resolved file, skips the large file (passing tight free-space quota), and leaves zero `.tfm.lock` artifacts.

### Step 2: Tier 2 `FileManagerQt` — `SyncPlanModel` & `FileManagerController`
- **Files:**
  - `libs/FileManagerQt/SyncPlanModel.{h,cpp}` (registered in `libs/FileManagerQt/CMakeLists.txt`)
  - `libs/FileManagerQt/FileManagerController.{h,cpp}`
- **Verify:**
  - `TestFileManagerQt` covers `compareFolders()`, checkbox toggling (`CheckStateRole`), `setRowOverride()` valid & rejected cases, live `summary()` byte recalculation, and `applySyncPlan()` verifying only non-skipped/overridden actions execute on `MockFileSystem`.

### Step 3: Tier 3 `apps/gui-qt` — `SyncComparisonWidget` & `MainWindow` Integration
- **Files:**
  - `apps/gui-qt/SyncComparisonWidget.{h,cpp}` (registered in `apps/gui-qt/CMakeLists.txt`)
  - `apps/gui-qt/MainWindow.{h,cpp}` (embed `SyncComparisonWidget` on Sync page index 4)
- **Verify:**
  - Extend `tests/FileManagerQtTests/TestFileManagerQt.cpp` to verify `MainWindow` switches to Sync page, triggers comparison, applies row overrides via `SyncComparisonWidget`, and updates summary text cleanly offscreen.

### Step 4: Full Verification & Compliance Gate
- **Checks:**
  - Clear `FileManagerQt.dir`, `GuiQtCore.dir`, and `TestFileManagerQt.dir` before rebuilding so MSBuild AutoMOC stays consistent.
  - Full `RelWithDebInfo` build (0 warnings under `/W4`).
  - Full CTest suite (100% pass, including `TestFileManagerQt`).
  - All 4 static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`).
  - Mark **Pre-Sync Comparison Grid & Per-Row Overrides (`tfm-gui`)** as *Done* in [future_features.md](future_features.md).

---

## 5. Risk & Edge-Case Matrix

| Edge Case | Mitigation | Test Coverage |
| :--- | :--- | :--- |
| User overrides remote-only file to `Push` (no local file) | `canOverride()` returns `false`; model & UI reject override | `TestSyncPlanOverrides` + `TestFileManagerQt` |
| User overrides local-only file to `Pull` (no remote file) | `canOverride()` returns `false`; model & UI reject override | `TestSyncPlanOverrides` + `TestFileManagerQt` |
| User unchecks a large file to fit into tight destination free space | `executePlan()` runs `FreeSpaceChecker::verify()` on the overridden plan | `TestSyncPlanOverrides` `SkipReducesSpaceRequirement` |
| User overrides a `Conflict` row to `Push` or `Pull` | `applySingle()` clears `conflictKind` and executes as `PushFile`/`PullFile` | `TestSyncPlanOverrides` conflict override test |
| `applySyncPlan()` called when no comparison has been run | Returns `false` and emits clear status message; no crash or lock created | `TestFileManagerQt` empty-plan guard |
| `overrides.size()` shorter or longer than `basePlan.actions.size()` | `applyAll()` bounds-checks index safely; extra overrides ignored, missing default to `Default` | `TestSyncPlanOverrides` mismatched vector lengths |
| File changes on disk between `compareFolders()` and `applySyncPlan()` | `executePlan()` acquires `.tfm.lock` and verifies SHA-256 on writes; missing files return `SyncError::IoError` cleanly | `TestSyncPlanOverrides` fault-injection test |
