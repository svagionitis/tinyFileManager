# Implementation Plan: Batch NFO / Rename for TV Shows & Episodes

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [renamer_token_alignment_plan.md](renamer_token_alignment_plan.md) | [batch_rename_journal_wiring_plan.md](batch_rename_journal_wiring_plan.md)

## 1. Problem Statement

Section **2.2 (TV Show & Episode Management — Batch NFO/Rename for TV Shows & Episodes)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L89) tracks TV batch NFO rewrite and episode batch rename.

- **Completed (Tier 1):** `BatchMediaRunner::writeShowNfos()` and `BatchMediaRunner::renameEpisodes()` are implemented in [BatchMediaRunner.h](../libs/MediaCore/BatchMediaRunner.h) and covered by `TestBulkEditorAndBatch.cpp`.
- **Remaining gap (Tier 2/3 wiring):**
  - [FileManagerController.h](../libs/FileManagerQt/FileManagerController.h#L705-L718) only exposes `enqueueBatchNfoWrite()` and `enqueueBatchRename()` for `Movie` rows.
  - [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp#L801-L855) sets `allowBatch = true` only for Movies (`page == 1`), leaves `allowBatch = false` for TV Shows (`page == 2`), and ignores `tvShowTreeView_` selections when Tree mode is active.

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

### 3.3 Tier 2 & 3 Wiring (`FileManagerController`, `MainWindow`)

#### `FileManagerController` (`libs/FileManagerQt/FileManagerController.{h,cpp}`)

Mirror the existing `scheduler_` + `taskTracker_` + `Qt::QueuedConnection` completion pattern used by `enqueueBatchNfoWrite()` and `enqueueBatchRename()` ([FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp#L1135-L1215)):

```cpp
/// @brief Enqueue a tracked background batch NFO rewrite job for selected TV shows.
/// @param[in] rootDir Library root directory containing the shows.
/// @param[in] showRows Zero-based source row indices in TvShowTableModel.
void enqueueBatchShowNfoWrite(const QString& rootDir, const QList<int>& showRows);

/// @brief Enqueue a tracked background batch rename job for episodes of selected TV shows.
/// @param[in] rootDir Library root directory containing the shows.
/// @param[in] showRows Zero-based source row indices in TvShowTableModel.
/// @param[in] tmpl Renamer template string (empty uses BatchMediaRunner default).
/// @param[in] applyChanges True to execute renames; false for dry-run validation.
void enqueueBatchShowRename(const QString& rootDir,
                            const QList<int>& showRows,
                            const QString& tmpl,
                            bool applyChanges);
```

- **Row filtering:** Bounds-check `showRows` against `tvShowModel_.shows()`; return early with no queued task when `selected.empty()`.
- **NFO options:** Build `NfoWriteOpts` using the same controller dialect setting passed to `writeMovieNfos()` (`nfoOpts`).
- **Task progress total:**
  - `enqueueBatchShowNfoWrite()`: sum `1` per show (`tvshow.nfo`) plus `1` per episode with a primary video file (matches `BatchMediaRunner::writeShowNfos()` progress ticks).
  - `enqueueBatchShowRename()`: sum episodes with a primary video file; pass `RenameJournalStore::defaultPath(workspace_.dataDir())` as `journalPath`.
- **Default template behavior:** Unlike movie `enqueueBatchRename()`, allow an empty `tmpl` string so `BatchMediaRunner::renameEpisodes()` applies its default `${showTitle} - S${season02}E${episode02} - ${episodeTitle}` template.
- **Result handling:** Map `res.canceled -> Cancelled`, `(res.failed > 0 && res.succeeded == 0) -> Failed`, else `Completed`; emit `statusChanged()` on the GUI thread with `ok`/`fail` counts and call `refreshTaskModel()`.

#### `MainWindow::openBulkEditDialog()` (`apps/gui-qt/MainWindow.cpp`)

- For `page == 2` ([MainWindow.cpp](../apps/gui-qt/MainWindow.cpp#L813-L820)):
  - Set `allowBatch = true`.
  - Collect selected `showIdx` rows from `tvShowTreeView_` when `tvShowTreeView_->isVisible()` (deduplicated via `std::set<int>`), otherwise from `tvShowView_->selectionModel()->selectedRows()` mapped through `tvShowProxy_`.
- After `BulkEditDialog` accepts ([MainWindow.cpp](../apps/gui-qt/MainWindow.cpp#L850-L852)):
  - Apply `controller_.applyBulkShowEdit(sourceRows, patch)`.
  - If `dlg.writeNfoRequested()`, call `controller_.enqueueBatchShowNfoWrite(QStringLiteral("."), sourceRows)`.
  - If `dlg.renameRequested()`, call `controller_.enqueueBatchShowRename(QStringLiteral("."), sourceRows, dlg.renameTemplate(), true)`.
- **Unchanged:** `page == 1` (Movies) and `page == 3` (Songs) remain identical.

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
| **1** | *(Done)* Add `writeShowNfos()` and `renameEpisodes()` in `libs/MediaCore/BatchMediaRunner.{h,cpp}` | `TestMediaCore` compiles with 0 warnings |
| **2** | *(Done)* Add unit & edge-case tests in `tests/MediaCoreTests/TestBulkEditorAndBatch.cpp` | `tvshow.nfo` + `<epStem>.nfo` writes, `Season XX` parent detection, dry-run vs apply, sidecar coupling, journal pass-through, cancellation, and invalid-template failure pass |
| **3** | Add `enqueueBatchShowNfoWrite()` and `enqueueBatchShowRename()` in `libs/FileManagerQt/FileManagerController.{h,cpp}` | `FileManagerQt` compiles cleanly with 0 warnings |
| **4** | Enable `allowBatch = true` and `tvShowTreeView_` selection resolution for `page == 2` in `apps/gui-qt/MainWindow.cpp` | `tfm-gui` compiles cleanly with 0 warnings |
| **5** | Add Tier 2 edge-case tests in `tests/FileManagerQtTests/TestFileManagerQt.cpp`, run regression checks, and mark gap *None* in [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L89) | All tests and static checks pass |

---

## 6. Edge-Case Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestBulkEditorAndBatch.cpp` | *(Done)* 1. `writeShowNfos()` writes `tvshow.nfo` and `<epStem>.nfo` cleanly for multi-season show (Season subfolder -> show root detection).<br>2. Episode with no video file is skipped without failing the batch.<br>3. `renameEpisodes()` dry-run performs zero mutations; apply renames video + `.srt`/`.nfo` sidecars using `${showTitle} - S${season02}E${episode02} - ${episodeTitle}`.<br>4. Invalid template reports `failed == totalItems` with zero mutations.<br>5. Pre-canceled `CancelToken` stops immediately with `canceled == true`.<br>6. Write fault injection increments `failed` accurately. |
| `TestFileManagerQt.cpp` | 1. `enqueueBatchShowNfoWrite()` with empty/out-of-range `showRows` queues no task.<br>2. `enqueueBatchShowNfoWrite()` writes `tvshow.nfo` + `<epStem>.nfo` and finishes `Completed`.<br>3. `enqueueBatchShowRename()` with empty `tmpl` applies default template, renames video + sidecar, and respects `applyChanges = false` dry-run.<br>4. `enqueueBatchShowRename()` with invalid template records `Failed` without mutating files. |
