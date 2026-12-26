# Implementation Plan: Extract Inline Dialogs from `MainWindow.cpp` & Split `FileManagerController.cpp`

> Related docs: [codebase_architecture_review.md](codebase_architecture_review.md)

## 1. Problem Statement

Two Qt translation units have grown large enough to slow incremental builds and obscure module boundaries:

- [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) (**1,731 lines**) embeds 4 inline `QDialog` implementations (`openKodiDialog`, `openServerDialog`, `openMissingEpisodesDialog`, `openEpisodeOrderDialog`, lines 1383–1731 = **349 lines**) even though the other 14 dialogs in `GuiQtCore` live in standalone co-located `<Name>Dialog.{h,cpp}` files.
- [FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp) (**3,274 lines**) holds every controller domain in a single `.cpp` file. Any one-line edit forces MSVC to recompile all 3,274 lines.

---

## 2. Target Architecture

### ASCII Diagram: Modular Qt File Layout

```
+-------------------------------------------------------------------------------+
|  apps/gui-qt/  (GuiQtCore)                                                    |
|    MainWindow.{h,cpp}            (~1,380 lines; zero inline QDialog classes)  |
|    KodiRpcDialog.{h,cpp}         (extracted from L1383-1444)                  |
|    MediaServerDialog.{h,cpp}     (extracted from L1445-1499)                  |
|    MissingEpisodesDialog.{h,cpp} (extracted from L1500-1580)                  |
|    EpisodeOrderDialog.{h,cpp}    (extracted from L1581-1731)                  |
+-------------------------------------------------------------------------------+
|  libs/FileManagerQt/  (FileManagerQt)  — ZERO public API / header changes     |
|    FileManagerController.h       (unchanged contract)                         |
|    FileManagerController.cpp     (core lifecycle, data sources, scan, tasks)  |
|    FileManagerControllerMedia.cpp   (reprobe, aspect, still, dup, usage, subs)|
|    FileManagerControllerBatch.cpp   (rename, bulk edit, batch NFO/rename, exp)|
|    FileManagerControllerSync.cpp    (folder sync, conflicts, auto-watch)      |
|    FileManagerControllerScrape.cpp  (scrape, entity edit, trakt, actors)      |
|    FileManagerControllerSets.cpp    (movie sets, episode groups, missing eps) |
|    FileManagerControllerPrefs.cpp   (UI prefs, presets, post-process, tools)  |
|    FileManagerControllerApi.cpp     (kodi, server refresh, HTTP API server)   |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Dependency & Compilation Split

```mermaid
flowchart TD
    MW["MainWindow.cpp (~1,380 LOC)"]
    D1["KodiRpcDialog.{h,cpp}"]
    D2["MediaServerDialog.{h,cpp}"]
    D3["MissingEpisodesDialog.{h,cpp}"]
    D4["EpisodeOrderDialog.{h,cpp}"]
    MW --> D1 & D2 & D3 & D4

    HDR["FileManagerController.h (Unchanged Public API)"]
    TU0["FileManagerController.cpp (Core/Scan/Tasks)"]
    TU1["FileManagerControllerMedia.cpp"]
    TU2["FileManagerControllerBatch.cpp"]
    TU3["FileManagerControllerSync.cpp"]
    TU4["FileManagerControllerScrape.cpp"]
    TU5["FileManagerControllerSets.cpp"]
    TU6["FileManagerControllerPrefs.cpp"]
    TU7["FileManagerControllerApi.cpp"]
    HDR --> TU0 & TU1 & TU2 & TU3 & TU4 & TU5 & TU6 & TU7
```

---

## 3. Detailed Component Design

### Part A — Extract 4 Inline Dialogs from `apps/gui-qt/MainWindow.cpp`

1. **`KodiRpcDialog.{h,cpp}`** (from `MainWindow.cpp` L1383–1444):
   - Constructor: `explicit KodiRpcDialog(tfm::qt::FileManagerController& controller, QWidget* parent = nullptr);`
   - Owns URL/user/password edits, status label, and Ping/Scan/Clean buttons.
   - `MainWindow::openKodiDialog()` becomes `KodiRpcDialog dlg{controller_, this}; dlg.exec();`.
2. **`MediaServerDialog.{h,cpp}`** (from `MainWindow.cpp` L1445–1499):
   - Constructor: `explicit MediaServerDialog(tfm::qt::FileManagerController& controller, QWidget* parent = nullptr);`
   - Owns Jellyfin/Emby/Plex combo, base URL, API key, Plex section ID, and Trigger Refresh button.
3. **`MissingEpisodesDialog.{h,cpp}`** (from `MainWindow.cpp` L1500–1580):
   - Constructor: `explicit MissingEpisodesDialog(tfm::qt::FileManagerController& controller, int showRow, QWidget* parent = nullptr);`
   - Owns `Include Specials` / `Include Unaired` checkboxes, summary label, and read-only list view.
4. **`EpisodeOrderDialog.{h,cpp}`** (from `MainWindow.cpp` L1581–1731):
   - Constructor: `explicit EpisodeOrderDialog(tfm::qt::FileManagerController& controller, int showRow, QWidget* parent = nullptr);`
   - Owns local/remote group seeding, `Fetch Remote Groups` button, diff preview, and `Apply Order` button.
5. **Deduplicate `showRow` lookup in `MainWindow`:**
   - Extract private helper `[[nodiscard]] int currentShowRow() const noexcept;` used by both `openMissingEpisodesDialog()` and `openEpisodeOrderDialog()`.
6. **CMake update:** Add all 4 `.h`/`.cpp` pairs to `GuiQtCore` in [apps/gui-qt/CMakeLists.txt](../apps/gui-qt/CMakeLists.txt).

### Part B — Split `libs/FileManagerQt/FileManagerController.cpp` into 8 Cohesive TUs

All split files `#include "FileManagerController.h"` and define existing `FileManagerController::*` methods without changing `FileManagerController.h` or any caller:

| Translation Unit | Original Line Ranges | Responsibilities |
| :--- | :--- | :--- |
| `FileManagerController.cpp` | L1–414, L726–848 | Core lifecycle, `syncModelsFromWorkspace`, `applyDrainResult`, data sources, config updates, selection, `scanAllSources`/`scanDirectory`, task control |
| `FileManagerControllerMedia.cpp` | L415–725, L1449–1779 | `reprobeMovies`/`reprobeSongs`, `detectMovieAspect`, `grabMovieStill`, exact/media dup scans, disk usage zoom, subtitle hash/save/live ASR, trailer save |
| `FileManagerControllerBatch.cpp` | L1043–1448, L1827–2008 | `applyBulk*Edit`, `enqueueBatch*`, `previewExport`/`exportCatalog`, `previewRename`/`applyRename`, rename presets, NFO preview/write |
| `FileManagerControllerSync.cpp` | L881–1042, L1780–1826 | `runFolderSync`, `resolveConflict`, `compareFolders`, `applySyncPlan`, `setAutoWatchEnabled`/`DebounceMs` |
| `FileManagerControllerScrape.cpp` | L2072–2495, L2629–2821 | `availableScrapers`, `searchScrapeMatches`, `fetchScrape*`, `applyScraped*`, `updateMovie`/`updateTvShow`/`updateEpisode`, Trakt auth/sync, actor caching |
| `FileManagerControllerSets.cpp` | L3030–3221 | `detectMissingEpisodes`, `compareEpisodeOrder`, `applyEpisodeOrder`, `fetchEpisodeGroups`, `renameMovieSet`/`deleteMovieSet`, `fetchMovieSet`, `detectMissingSetMovies`, `setMovieLocked` |
| `FileManagerControllerPrefs.cpp` | L2009–2071, L2496–2628, L2822–2951 | `checkExternalTools`, rename journal recovery, orphan temp cleanup, UI prefs, table layouts, filter presets, facet options, post-process hooks |
| `FileManagerControllerApi.cpp` | L2952–3029, L3222–3274 | `kodi*`, `refreshMediaServer`, `startApiServer`/`stopApiServer`/`isApiServerRunning`/`apiServerPort` |

- **Shared internal helpers:** Any anonymous-namespace helper used by >1 TU moves to a private internal header `libs/FileManagerQt/FileManagerControllerHelpers.h` (co-located, `#pragma once`, not exported by `FileManagerController.h`).
- **CMake update:** Add the 7 new `.cpp` files to `FileManagerQt` in [libs/FileManagerQt/CMakeLists.txt](../libs/FileManagerQt/CMakeLists.txt).

---

## 4. Safety & Compliance Invariants

- **Strict behavior preservation:** Zero public API changes to `FileManagerController.h`, zero signal/slot signature changes, zero UI layout/text changes.
- **Co-located files & `#pragma once`:** All new `.h`/`.cpp` pairs live alongside existing files in `apps/gui-qt/` and `libs/FileManagerQt/`.
- **Zero Qt in Tier 1:** All changes are strictly inside Tier 2 (`libs/FileManagerQt`) and Tier 3 (`apps/gui-qt`).
- **IWYU & `<cstdint>`:** Each new TU directly includes every header it uses (no reliance on transitive includes from the old monolith).
- **RAII & Qt parent ownership:** All extracted dialogs follow the existing `std::make_unique` -> `release()` ownership handoff pattern.
- **No test erosion:** Existing `TestFileManagerQt` must pass unchanged; add targeted widget construction/smoke tests for the 4 extracted dialogs.

---

## 5. Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Extract 4 dialogs (`KodiRpcDialog`, `MediaServerDialog`, `MissingEpisodesDialog`, `EpisodeOrderDialog`) + `currentShowRow()` helper | `MainWindow.cpp` drops from `1,731` to ~`1,380` lines; `tfm-gui` builds with `0` warnings |
| **2** | Split `FileManagerController.cpp` into 8 cohesive TUs + update `libs/FileManagerQt/CMakeLists.txt` | Largest TU `< 650` lines; `FileManagerQt` links with zero duplicate/unresolved symbols |
| **3** | Add unit tests verifying extracted dialogs construct cleanly and keep behavior | `ctest --test-dir build -C RelWithDebInfo --output-on-failure -R TestFileManagerQt` passes `100%` |
| **4** | Run static checks (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_relative_paths.py --strict`) | `0` errors, `0` warnings |
| **5** | Mark item done in [codebase_architecture_review.md](codebase_architecture_review.md) | `verify_relative_paths.py --strict` passes |
