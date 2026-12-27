# `TestFileManagerQt.cpp` Split Implementation Plan

Plan to split the 2,582-line [TestFileManagerQt.cpp](../tests/FileManagerQtTests/TestFileManagerQt.cpp) (37 GoogleTest cases + `main()`) into cohesive translation units with **zero test edits, zero assertion changes, and zero CTest target changes**.

---

## 1. Split Architecture

### ASCII Diagram

```text
+-----------------------------------------------------------------------+
|             TestFileManagerQt.cpp (2,582 lines, 37 tests)             |
|                                  │                                    |
|     ┌────────────────────────────┼────────────────────────────┐       |
|     ▼                            ▼                            ▼       |
| [TestModels.cpp]        [TestController.cpp]        [TestMainWindow.cpp]
|  11 model/widget/        16 controller/API/          10 MainWindow/   |
|  cache/i18n tests        workspace/sync tests        dialog/UI tests  |
|     │                            │                            │       |
|     └────────────────────────────┼────────────────────────────┘       |
|                                  ▼                                    |
|              [TestQtHelpers.h] (shared inline helpers)                |
|                                  │                                    |
|                                  ▼                                    |
|               [TestFileManagerQt.cpp] (main() only)                   |
+-----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    OLD["TestFileManagerQt.cpp (2,582 lines, 37 tests)"]
    OLD --> MAIN["TestFileManagerQt.cpp (main() entry point)"]
    OLD --> H["TestQtHelpers.h (shared helpers + QtMockMetaScraper)"]
    OLD --> M["TestModels.cpp (11 tests)"]
    OLD --> C["TestController.cpp (16 tests)"]
    OLD --> W["TestMainWindow.cpp (10 tests)"]
    H --> M & C & W
    MAIN & M & C & W --> BIN["TestFileManagerQt (unchanged CTest name)"]
```

---

## 2. Exact Test Assignment Matrix

All 37 `TEST(...)` blocks keep their **exact suite/test names** and bodies:

### `tests/FileManagerQtTests/TestQtHelpers.h`
- Shared local helpers currently in lines `60–77` (inline).
- `QtMockMetaScraper` (currently at line `1215`, if shared across `TestController.cpp` / `TestMainWindow.cpp`).

### `tests/FileManagerQtTests/TestFileManagerQt.cpp` (`~20` lines)
- Keeps `int main(int argc, char* argv[])` (lines `2577–2582`) so the `QApplication` + GoogleTest bootstrap stays unchanged.

### `tests/FileManagerQtTests/TestModels.cpp` (`11` tests)
| Line | Test |
| ---: | :--- |
| 78 | `TestFileManagerQt.ModelsAndArtworkCacheEnforceContractsAndLruEviction` |
| 315 | `TestFileManagerQt.FileTableModelFormatsSizeAndModifiedWithNumericSort` |
| 350 | `TestFileManagerQt.DuplicateTreeModelAndControllerScanSelectAndSafeDelete` |
| 388 | `TestFileManagerQt.StorageMapWidgetRendersAllLayoutsAndZooms` |
| 1776 | `FileManagerQtTest.IconFactoryLoadsAllEmbeddedSvgsAndWindowIcon` |
| 2057 | `FileManagerQtTest.VisualInspectorWidgetDisplaysArtworkLinksCastAndLaunchers` |
| 2152 | `FileManagerQtTest.I18nManagerValidatesLocaleTagsFallsBackAndRetranslates` |
| 2196 | `FileManagerQtTest.TvShowTreeModelExpandsHierarchyAndValidatesIndices` |
| 2365 | `FileManagerQtTest.MovieSetTreeModelAndControllerRenameDelete` |
| 2442 | `FileManagerQtTest.MovieSetLockToggleAndMissingDetection` |
| 2036 | `FileManagerQtTest.RenamePresetsRoundTripAndBuiltInProtection` |

### `tests/FileManagerQtTests/TestController.cpp` (`16` tests)
| Line | Test |
| ---: | :--- |
| 171 | `TestFileManagerQt.ControllerMarshalsAsyncScanRenamePreviewAndSyncSignals` |
| 679 | `TestFileManagerQt.ScanAllSourcesPopulatesAndRemoveClearsStorageMap` |
| 738 | `TestFileManagerQt.PersistsDataSourcesScanSnapshotsBulkEditsAndStorageMapAcrossRestarts` |
| 857 | `FileManagerQtTests.GenericFilesAutoPopulatesAllMediaTabsAndSqlite` |
| 959 | `FileManagerQtTests.AutoProbesMusicOnScanAndUpdatesTaskBar` |
| 1026 | `FileManagerQtTests.GrabMovieStillAndDetectAspectEmitCompletionSignals` |
| 1117 | `FileManagerQtTests.WorkspaceDelegationHandlesCorruptConfigDestroyInFlightAndModuleConfigs` |
| 1567 | `FileManagerQtTest.ConfigurableNfoFilenamesAndDiscPlacement` |
| 1683 | `FileManagerQtTest.LocalActorsHeadshotCachingControllerAndContextMenu` |
| 1813 | `FileManagerQtTest.ApplyRenamePassesWorkspaceJournalAndBlocksWhenPending` |
| 2111 | `FileManagerQtTest.RemoveSelectedDuplicatesRespectsDeleteMode` |
| 2262 | `FileManagerQtTest.FetchEpisodeGroupsEdgeCases` |
| 2286 | `FileManagerQtTest.BatchShowNfoWriteAndEpisodeRenameEdgeCases` |
| 2421 | `FileManagerQtTest.FetchMovieSetEdgeCases` |
| 2476 | `FileManagerQtTest.ApiServerLifecycleAndAuth` |
| 432 | `TestFileManagerQt.SubtitleModelDialogAndAtomicSidecarSave` |

### `tests/FileManagerQtTests/TestMainWindow.cpp` (`10` tests)
| Line | Test |
| ---: | :--- |
| 204 | `TestFileManagerQt.MainWindowSwitchesPagesAndFiltersOffscreen` |
| 1270 | `FileManagerQtTests.InteractiveScrapeMatchControllerAndDialog` |
| 1339 | `FileManagerQtTests.GuiParityDialogsAutoWatchRenameNfoAndDiagnostics` |
| 1401 | `FileManagerQtTest.ContextMenusColumnCustomizationAndFilterPresets` |
| 1614 | `FileManagerQtTest.TraktAuthAndBidirectionalSyncControllerAndDialog` |
| 1723 | `FileManagerQtTest.PostProcessStoreDialogAndAfterNfoHook` |
| 1839 | `FileManagerQtTest.StartupRecoveryBannerDiagnosticsAndTempSweep` |
| 1893 | `FileManagerQtTest.EntityEditDialogRoundTripValidationAndPersistence` |
| 2501 | `FileManagerQtTest.ExtractedDialogsConstructAndHandleEdgeCases` |
| 2539 | `FileManagerQtTest.ScanSettingsDialogApiServerControlsAndFailClosed` |

---

## 3. Build System Update

In [CMakeLists.txt](../tests/FileManagerQtTests/CMakeLists.txt):
```cmake
add_executable(TestFileManagerQt
    TestQtHelpers.h
    TestFileManagerQt.cpp
    TestModels.cpp
    TestController.cpp
    TestMainWindow.cpp
)
```
No CTest name, label, environment variable, or `Qt6::Core` PATH modification changes.

---

## 4. Verification Steps

1. Extract `TestQtHelpers.h`, `TestModels.cpp`, `TestController.cpp`, `TestMainWindow.cpp`, and shrink `TestFileManagerQt.cpp` to `main()` -> verify: `git diff` confirms all 37 `TEST(...)` bodies are preserved verbatim.
2. Run static checks -> verify:
   - `python .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files tests/FileManagerQtTests/TestQtHelpers.h tests/FileManagerQtTests/TestFileManagerQt.cpp tests/FileManagerQtTests/TestModels.cpp tests/FileManagerQtTests/TestController.cpp tests/FileManagerQtTests/TestMainWindow.cpp --strict`
   - `python scripts/verify_function_lengths.py tests/FileManagerQtTests`
   - `python .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict`
3. Build & run `TestFileManagerQt` -> verify: `cmake --build build --config RelWithDebInfo --target TestFileManagerQt && ctest --test-dir build -C RelWithDebInfo -R TestFileManagerQt --output-on-failure` (all **37/37** tests execute and pass with 0 warnings).
