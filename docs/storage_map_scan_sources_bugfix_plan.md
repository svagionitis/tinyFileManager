# Bug Analysis & Implementation Plan: Storage Map Empty After `Scan All Sources`

> Related plans: [treemap_visualization_plan.md](treemap_visualization_plan.md) | [future_features.md](future_features.md)

## 1. Detailed Root Cause Analysis

When a user adds one or more Data Sources in `tfm-gui` and clicks **Scan All Sources**, the **Files** table populates normally, but switching to **Storage Map** still displays *"Scan a directory to visualize disk usage"*.

### Exact Code Defect
`FileManagerController` maintains two separate scan paths:

1. **Single-directory scan (`FileManagerController::scanDirectory()`):**
   - Calls `DiskUsageTree::buildSingle(rootStd, entries)`, resets `diskUsageRoot_ = 0U`, and emits `diskUsageUpdated()`.
   - This path is **not** wired to the `MainWindow` toolbar button.
2. **Multi-source scan (`FileManagerController::scanAllSources()`):**
   - Wired to the **Scan All Sources** toolbar button in `MainWindow`.
   - Stores each source's results in `perSourceFiles_[srcId]` and calls `rebuildMergedFiles()`.
   - **`rebuildMergedFiles()` never rebuilds `diskUsageTree_`, never resets `diskUsageRoot_`, and never emits `diskUsageUpdated()`.**

### Secondary Consequence (`removeDataSource()` & Zoom State)
`FileManagerController::removeDataSource(row)` also delegates to `rebuildMergedFiles()`. Without rebuilding `diskUsageTree_` and resetting `diskUsageRoot_ = 0U` inside `rebuildMergedFiles()`, removing a source while zoomed into a subdirectory would leave stale nodes or an out-of-bounds `diskUsageRoot_` index.

### ASCII Diagram: Broken vs. Fixed Data Flow

```
+-------------------------------------------------------------------------------+
|                    STORAGE MAP MULTI-SOURCE DATA FLOW                         |
|                                                                               |
|  [MainWindow: "Scan All Sources"]                                             |
|         │                                                                     |
|         ▼                                                                     |
|  FileManagerController::scanAllSources()                                      |
|         │  (per source worker completes)                                      |
|         ▼                                                                     |
|  perSourceFiles_[srcId] = entries                                             |
|         │                                                                     |
|         ▼                                                                     |
|  rebuildMergedFiles()                                                         |
|    ├── fileModel_.setEntries(merged)          [OK - Files tab updates]        |
|    ├── movie/tvShow/music models updated      [OK]                            |
|    ├── BEFORE FIX: diskUsageTree_ untouched   [BUG -> Storage Map empty!]     |
|    └── AFTER FIX:  DiskUsageTree::build(rootResults)                          |
|                    diskUsageRoot_ = 0U                                        |
|                    emit diskUsageUpdated()    [StorageMapWidget repaints]     |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Root Cause & Fix Sequence

```mermaid
flowchart TD
    BTN["Toolbar: Scan All Sources"] --> SCAN["FileManagerController::scanAllSources()"]
    SCAN --> MERGE["rebuildMergedFiles()"]
    MERGE --> MODELS["Update File / Movie / TV / Music Models"]
    MERGE --> BUILD["Build vector<ScanRootResult> from sourceRegistry_ + perSourceFiles_"]
    BUILD --> EMPTY{"Any Scanned Roots?"}
    EMPTY -->|Yes| TREE["diskUsageTree_ = DiskUsageTree::build(rootResults)"]
    EMPTY -->|No| CLEAR["diskUsageTree_ = DiskUsageTree{}"]
    TREE & CLEAR --> RESET["diskUsageRoot_ = 0U"]
    RESET --> SIG["emit diskUsageUpdated()"]
    SIG --> UI["StorageMapWidget::recomputeLayout() & update()"]
```

---

## 2. Step-by-Step TDD Implementation Plan

### Step 1: Write Failing Regression Test First (RED)
- **File:** `tests/FileManagerQtTests/TestFileManagerQt.cpp`
- **Test Case:** `ScanAllSourcesPopulatesAndRemoveClearsStorageMap`
  1. Create 2 directories (`/src_a` with 2 files, `/src_b` with 1 file) in `MockFileSystem`.
  2. Call `ctrl.addDataSource("/src_a", GenericFiles)` and `ctrl.addDataSource("/src_b", GenericFiles)`.
  3. Attach a signal counter to `FileManagerController::diskUsageUpdated` and call `ctrl.scanAllSources()`.
  4. Process Qt events until scans finish.
  5. Assert `diskUsageUpdated` fired, `!ctrl.diskUsageTree().empty()`, root `totalBytes` equals sum of all 3 files across both roots, and `StorageMapWidget` renders with non-empty nodes.
  6. Zoom into a child node (`ctrl.zoomDiskUsage(1U)`), then call `ctrl.removeDataSource(0)` and assert `diskUsageRoot()` safely resets to `0U` and `totalBytes` reflects only `/src_b`.
  7. Call `ctrl.removeDataSource(0)` to remove the last source and assert `ctrl.diskUsageTree().empty()`.
- **Verify (RED):** Build and run `TestFileManagerQt` and confirm this new test fails on the unpatched code (`diskUsageTree().empty()` is `true`).

### Step 2: Implement Minimal Fix in `FileManagerController::rebuildMergedFiles()` (GREEN)
- **File:** `libs/FileManagerQt/FileManagerController.cpp`
- **Change:** At the end of `rebuildMergedFiles()`:
  1. Build `std::vector<tfm::file::ScanRootResult> rootResults{}` by iterating `sourceRegistry_.sources()` and looking up each source's `perSourceFiles_` vector.
  2. If `rootResults.empty()`, assign `diskUsageTree_ = tfm::file::DiskUsageTree{}`; otherwise assign `diskUsageTree_ = tfm::file::DiskUsageTree::build(rootResults)`.
  3. Reset `diskUsageRoot_ = 0U`.
  4. `emit diskUsageUpdated();`.
- **Verify (GREEN):** Rebuild `TestFileManagerQt` and confirm `ScanAllSourcesPopulatesAndRemoveClearsStorageMap` passes.

### Step 3: Full Regression & Compliance Gate
- **Checks:**
  - Full `RelWithDebInfo` build (0 warnings under `/W4`).
  - Full CTest suite (100% pass, including `TestFileManagerQt` and all existing `TestTreemapLayout` / `TestFileCore` tests).
  - Run `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.

---

## 3. Edge-Case & Blast-Radius Matrix

| Edge Case | Expected Behavior | Test Coverage |
| :--- | :--- | :--- |
| Single Data Source scanned via `Scan All Sources` | `DiskUsageTree::build()` builds single-root tree; `StorageMapWidget` displays it | `TestFileManagerQt` |
| Multiple Data Sources scanned concurrently | Each completion rebuilds unified multi-root `DiskUsageTree` with deterministic order | `TestFileManagerQt` |
| Removing a Data Source while zoomed into a child node | `diskUsageRoot_` resets to `0U`; no out-of-bounds node lookup | `TestFileManagerQt` |
| Removing all Data Sources | `diskUsageTree_` cleared (`empty() == true`); `StorageMapWidget` shows placeholder cleanly | `TestFileManagerQt` |
| Legacy `scanDirectory()` caller | Unchanged behavior (`buildSingle()` + `diskUsageUpdated()`) | Existing `TestFileManagerQt` |
