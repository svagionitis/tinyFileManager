# Implementation Plan: Batch NFO / Rename for TV Shows & Episodes

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [renamer_token_alignment_plan.md](renamer_token_alignment_plan.md) | [batch_rename_journal_wiring_plan.md](batch_rename_journal_wiring_plan.md)

## 1. Problem Statement

Section **2.2 (TV Show & Episode Management — Batch NFO/Rename for TV Shows & Episodes)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L89) notes that:
- [BatchMediaRunner.h](../libs/MediaCore/BatchMediaRunner.h) implements only `writeMovieNfos()` and `renameMovies()`.
- [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp#L721-L725) sets `allowBatch = true` only for Movies (`page == 1`), disabling batch NFO rewrite and batch rename for TV Shows (`page == 2`).

---

## 2. Target Architecture

### ASCII Diagram: TV Show & Episode Batch Execution

```
+-------------------------------------------------------------------------------+
|  Tier 1 (Zero Qt) — libs/MediaCore/BatchMediaRunner.{h,cpp}                   |
|                                                                               |
|   writeShowNfos(fs, rootDir, shows, cancel, onProgress, nfoOpts)              |
|     - For each TvShow:                                                        |
|         * Writes <showDir>/tvshow.nfo atomically via NfoCodec::writeTvShowNfo |
|         * For each Season -> Episode with primary video file:                 |
|             Writes <epStem>.nfo atomically via NfoCodec::writeEpisodeNfo      |
|     - Cooperative cancellation checked before every show and episode          |
|                                                                               |
|   renameEpisodes(fs, rootDir, shows, fileTmpl, apply, cancel, onProgress,     |
|                  journalPath)                                                 |
|     - Populates RenameMetadata (showTitle, title, year, season, episode,      |
|       episodeTitle, resolution, codec, hdr, bitDepth, audio/sub streams)      |
|     - Builds RenamerEngine plan with sidecars (NFO/subs) & dry-run support    |
|     - Applies atomically with optional durable RenameJournal                  |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  Tier 2/3 — FileManagerController & MainWindow                                |
|    - batchWriteShowNfos(rows) / batchRenameEpisodes(rows, tmpl, dryRun)       |
|    - MainWindow::openBulkEditDialog() sets allowBatch = true for page == 2    |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Batch TV Flow

```mermaid
flowchart TD
    SEL["Selected TvShow Rows (page == 2)"] --> BULK["BulkEditDialog (allowBatch = true)"]
    BULK -->|Batch NFO| WN["BatchMediaRunner::writeShowNfos()"]
    WN --> TVNFO["Write tvshow.nfo (Atomic)"]
    TVNFO --> EPNFO["Write &lt;episodeStem&gt;.nfo (Atomic)"]
    BULK -->|Batch Rename| RE["BatchMediaRunner::renameEpisodes()"]
    RE --> META["Populate RenameMetadata (showTitle/season02/episode02/episodeTitle)"]
    META --> PLAN["RenamerEngine::buildPlan() + Sidecars"]
    PLAN -->|applyChanges == true| APP["RenamerEngine::applyPlan(journalPath)"]
```

---

## 3. Detailed Component Design

### 3.1 `BatchMediaRunner::writeShowNfos()` (`libs/MediaCore/BatchMediaRunner.{h,cpp}`)

```cpp
[[nodiscard]] static BatchRunResult writeShowNfos(
    tfm::file::IFileSystem& fs,
    std::string_view rootDir,
    const std::vector<TvShow>& shows,
    const tfm::file::CancelToken& cancel,
    const ProgressFn& onProgress = {},
    const NfoWriteOpts& nfoOpts = {});
```

- Derives `showDir` from the first episode's grandparent/parent directory (`<showDir>/Season XX/<ep>.mkv` -> `<showDir>` when parent starts with `Season ` / `Specials`, else parent dir).
- Writes `<showDir>/tvshow.nfo` atomically using `NfoCodec::writeTvShowNfo()` + `fs.writeAtomic()`.
- For each episode with a primary video file, writes `<epDir>/<epStem>.nfo` atomically using `NfoCodec::writeEpisodeNfo()`.
- Checks `cancel.isCanceled()` before each show and episode; invokes `onProgress(done, total, label)`.
- Counts each show (`tvshow.nfo`) and each episode (`<epStem>.nfo`) in `totalItems` / `succeeded` / `failed`.

### 3.2 `BatchMediaRunner::renameEpisodes()` (`libs/MediaCore/BatchMediaRunner.{h,cpp}`)

```cpp
[[nodiscard]] static BatchRunResult renameEpisodes(
    tfm::file::IFileSystem& fs,
    std::string_view rootDir,
    const std::vector<TvShow>& shows,
    std::string_view fileTmpl,
    bool applyChanges,
    const tfm::file::CancelToken& cancel,
    const ProgressFn& onProgress = {},
    std::string_view journalPath = {});
```

- Default `fileTmpl` when empty: `"${showTitle} - S${season02}E${episode02} - ${episodeTitle}"` (already supported after Config-to-Engine Token Alignment).
- Populates `RenameMetadata` from `TvShow` + `Episode` + primary video `TechInfo`.
- Collects all non-video sidecar files belonging to the episode (`ep.files`).
- Uses `RenamerEngine::buildPlan()` and (when `applyChanges` is `true`) `RenamerEngine::applyPlan(plan, fs, journalPath)`.
- Skips no-op plans cleanly as succeeded; increments `failed` on `InvalidTemplate` / `Collision` / `IoError`.

### 3.3 Tier 2 & 3 (`FileManagerController`, `MainWindow`)

- Add `batchWriteShowNfos()` / `batchRenameEpisodes()` on `FileManagerController` (mirroring `batchWriteMovieNfos()` / `batchRenameMovies()` and passing `renameJournalPath()`).
- In [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp#L721-L740), set `allowBatch = true` for `page == 2` (TV Shows) and dispatch to the new controller methods.

---

## 4. Safety & Compliance Invariants

- **Atomic writes:** Every `tvshow.nfo` and `<epStem>.nfo` uses `fs.writeAtomic()`.
- **Power-cut safety:** `renameEpisodes()` passes `journalPath` through to `RenamerEngine::applyPlan()` for crash-recoverable moves.
- **Cooperative cancellation:** Honors `CancelToken` before every show and episode.
- **Zero Qt in Tier 1:** `BatchMediaRunner.{h,cpp}` lives in `libs/MediaCore`.
- **Zero `std::regex`**, strict `<cstdint>`/`<cstddef>` IWYU, `{}` on all `if`, function names `< 30` chars.

---

## 5. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `writeShowNfos()` and `renameEpisodes()` in `libs/MediaCore/BatchMediaRunner.{h,cpp}` | `TestMediaCore` compiles with 0 warnings |
| **2** | Add unit & edge-case tests in `tests/MediaCoreTests/TestBulkEditorAndBatch.cpp` | `tvshow.nfo` + `<epStem>.nfo` writes, `Season XX` parent detection, dry-run vs apply, sidecar coupling, journal pass-through, cancellation, and invalid-template failure pass |
| **3** | Optional follow-up: wire `FileManagerController` + `MainWindow` (`page == 2`, `allowBatch = true`) | `TestFileManagerQt` & `tfm-gui` build cleanly |
| **4** | Run `TestMediaCore`, static compliance checks, and update [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L89) | All checks pass |

---

## 6. Edge-Case Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestBulkEditorAndBatch.cpp` | 1. `writeShowNfos()` writes `tvshow.nfo` and `<epStem>.nfo` cleanly for multi-season show (Season subfolder -> show root detection).<br>2. Episode with no video file is skipped without failing the batch.<br>3. `renameEpisodes()` dry-run performs zero mutations; apply renames video + `.srt`/`.nfo` sidecars using `${showTitle} - S${season02}E${episode02} - ${episodeTitle}`.<br>4. Invalid template reports `failed == totalItems` with zero mutations.<br>5. Pre-canceled `CancelToken` stops immediately with `canceled == true`.<br>6. Write fault injection increments `failed` accurately. |
