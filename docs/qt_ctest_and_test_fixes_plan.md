# Implementation Plan: Fix CTest `Qt6::bin` `PATH` (Bug #7) & Failing `TestFileManagerQt` Tests (Bug #6)

> Related docs: [codebase_architecture_review.md](codebase_architecture_review.md)

## 1. Root-Cause Analysis

All three failures were reproduced and traced to exact lines:

### 1.1 Bug #7 — `ctest` exits `0xc0000139` (`STATUS_ENTRYPOINT_NOT_FOUND`) on Windows
- **File:** [tests/FileManagerQtTests/CMakeLists.txt](../tests/FileManagerQtTests/CMakeLists.txt#L18-L22)
- **Cause:** Only `ENVIRONMENT "QT_QPA_PLATFORM=offscreen"` is set. When another Qt installation precedes `$<TARGET_FILE_DIR:Qt6::Core>` in `PATH`, the OS loader pulls mismatched Qt DLLs and aborts with `0xc0000139`.

### 1.2 Bug #6a — `FileManagerQtTest.ContextMenusColumnCustomizationAndFilterPresets`
- **File:** [FacetFilterBar.cpp](../apps/gui-qt/FacetFilterBar.cpp#L575-L577)
- **Cause:**
  ```cpp
  bool FacetFilterBar::isExtendedVisible() const noexcept {
      return (extendedRow_ != nullptr) && extendedRow_->isVisible();
  }
  ```
  In Qt, `QWidget::isVisible()` returns `false` whenever any ancestor widget is hidden (e.g., an unshown `MainWindow` in offscreen tests). Calling `setExtendedVisible(true)` properly sets `extendedRow_`'s own visibility flag, yet `isExtendedVisible()` still returns `false`.

### 1.3 Bug #6b — `TestFileManagerQt.ScanAllSourcesPopulatesAndRemoveClearsStorageMap`
- **Files:** [FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp#L193-L195) and [TestFileManagerQt.cpp](../tests/FileManagerQtTests/TestFileManagerQt.cpp#L694-L707)
- **Cause:** `workspace_.scanAllSources()` submits 2 concurrent source scans. When both complete before the single `Qt::QueuedConnection` drain fires, `applyDrainResult()` **coalesces** both completions into a single `emit scanCompleted(fileModel_.rowCount())` call. The test waits 3,000 ms for `scanSpy.count() >= 2` and fails with `scanSpy.count() == 1` even though both sources finished cleanly.

---

## 2. Target Fixes

### 2.1 Bug #7 — Prepend `Qt6::Core` runtime directory in CMake
In [tests/FileManagerQtTests/CMakeLists.txt](../tests/FileManagerQtTests/CMakeLists.txt):
```cmake
set_tests_properties(TestFileManagerQt PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    LABELS "FileManagerQt"
)
```
On Windows this guarantees CTest always loads the exact Qt6 DLLs compiled against (`C:/Qt/6.6.1/msvc2019_64/bin` in this workspace). Keep `ENVIRONMENT_MODIFICATION` guarded by `if(WIN32)` so Linux `RPATH` stays untouched.

### 2.2 Bug #6a — Use `isVisibleTo(this)` in `FacetFilterBar`
In [FacetFilterBar.cpp](../apps/gui-qt/FacetFilterBar.cpp#L575-L577):
```cpp
bool FacetFilterBar::isExtendedVisible() const noexcept {
    return (extendedRow_ != nullptr) && extendedRow_->isVisibleTo(this);
}
```
This is the exact Qt idiom for querying whether a child widget is shown within its own parent container, independent of whether top-level `MainWindow` has called `show()`.

### 2.3 Bug #6b — Match the Coalesced `applyDrainResult()` Contract
`FileManagerController::applyDrainResult()` intentionally coalesces concurrent workspace events into one GUI model refresh and one `scanCompleted()` emission per drain batch.

- **Recommended option (preserve coalescing, keep strict data assertions):**
  - Wait until `scanSpy.count() >= 1` **and** `ctrl.diskUsageTree().nodeAt(0U)->totalBytes == 750U`.
  - Keep strict `EXPECT_EQ(totalBytes, 750U)` and `EXPECT_EQ(fileCount, 3U)` assertions (plus `EXPECT_GE(scanSpy.count(), 1)` and `EXPECT_GE(usageSpy.count(), 1)`).
  - *Note:* Per repository regression-prevention policy, confirm before changing the `scanSpy.count()` expectation from `2` to `>= 1`.
- **Alternative (if per-source signals are required by callers):**
  - Track completed source count inside `WorkspaceDrainResult` and emit `scanCompleted()` once per completed source scan. (Slightly more work; avoid unless a caller actually needs per-source `scanCompleted()`.)

---

## 3. Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Update `tests/FileManagerQtTests/CMakeLists.txt` with `if(WIN32)` `ENVIRONMENT_MODIFICATION` | `ctest --test-dir build -C RelWithDebInfo -R TestFileManagerQt` launches with exit code `0` (no `0xc0000139`) |
| **2** | Update `FacetFilterBar::isExtendedVisible()` to `isVisibleTo(this)` | `ContextMenusColumnCustomizationAndFilterPresets` passes |
| **3** | Fix `ScanAllSourcesPopulatesAndRemoveClearsStorageMap` wait/contract | `ScanAllSourcesPopulatesAndRemoveClearsStorageMap` passes in `< 500 ms` (instead of timing out at `3,000 ms`) |
| **4** | Re-run full `TestFileManagerQt` via `ctest` and mark Bugs #6 & #7 *Fixed* in [codebase_architecture_review.md](codebase_architecture_review.md) | **35/35 passed** under `ctest` with `0` warnings |
