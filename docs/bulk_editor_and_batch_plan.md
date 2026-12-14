# Detailed Implementation Plan: Bulk Editor & Batch Queue Actions

> Parent roadmap: [future_features.md](future_features.md) | Architecture guide: [architecture.md](../.agents/rules/architecture.md)

## 1. Objective & Architectural Constraints

Enable users in `tfm-gui` and `tfm-cli` to multi-select **Movies, TV Shows, Episodes, or Songs** and batch-edit **genres, tags, watched state, and ratings** atomically, or enqueue tracked background **batch NFO rewrite, rename, and scrape jobs** through `TaskScheduler` and `TaskTracker`.

### Non-Negotiable Invariants
- **Strict 3-Tier Architecture:**
  - **Tier 1 (`libs/MediaCore`, zero Qt):** Pure C++17 `BulkMetadataEditor` and `BatchMediaRunner` (NFO rewrite + rename batch execution with `CancelToken` and progress callbacks). Zero `#include <Q...>` and zero `ScraperCore` coupling.
  - **Tier 2 (`libs/FileManagerQt`):** `FileManagerController` bulk-edit and batch-queue facade forwarding jobs to `TaskScheduler` + `TaskTracker`.
  - **Tier 3 (`apps/gui-qt` & `apps/cli`):** Modal `BulkEditDialog` + `MainWindow` multi-select wiring; `tfm-cli batch` subcommand.
- **Locale-Independent ASCII Normalization (SEI CERT STR37-C):** Genre/tag trimming and case-insensitive deduplication use `AsciiUtils` (`equalsIgnoreCaseAscii`), never `<cctype>` on signed `char` and never `std::regex`.
- **Zero-Heap No-Op Fast Path (CERT ERR55-CPP):** `BulkMetadataEditor::isNoOp()` is `noexcept` with zero dynamic heap allocations (`ZeroHeapGuard` verified).
- **Safe Bounds & Atomicity:** Ratings are validated via `RatingScore::create()` (`[0.0f, 10.0f]`); batch NFO writes use `IFileSystem::writeAtomic()`; batch renames use `RenamerEngine::buildPlan()` + `applyPlan()` with rollback on conflict.
- **Backward Compatibility:** New fields on `TvShow`, `Song`, and `MusicRow` (`tags`, `ratings`/`rating`) are appended at the end of existing structs.

---

## 2. System Architecture

### ASCII Diagram: 3-Tier Bulk Metadata Edit & Batch Queue Pipeline

```
+-------------------------------------------------------------------------------+
|                    BULK EDITOR & BATCH QUEUE ACTIONS                          |
|                                                                               |
|  [Tier 3: apps/gui-qt & apps/cli]                                             |
|    • MainWindow: ExtendedSelection on Movies / TV Shows / Music tables        |
|    • BulkEditDialog: Genres/Tags (Add/Remove/Replace), Watched, Rating,       |
|      + optional Batch Queue checkboxes (Rewrite NFO / Batch Rename)           |
|    • tfm-cli batch: headless --add-genre / --add-tag / --watched / --rating   |
|         │                                                                     |
|         ▼                                                                     |
|  [Tier 2: libs/FileManagerQt — FileManagerController]                         |
|    • applyBulkMovieEdit() / applyBulkShowEdit() / applyBulkMusicEdit()        |
|    • enqueueBatchNfoWrite() / enqueueBatchRename()                            |
|      -> submits bounded cooperative jobs to TaskScheduler + TaskTracker       |
|         │                                                                     |
|         ▼                                                                     |
|  [Tier 1: libs/MediaCore — Pure C++17 Zero-Qt]                                |
|    • BulkMetadataEditor: deterministic patch apply (Movie/TvShow/Episode/Song)|
|    • BatchMediaRunner: atomic NFO rewrite & RenamerEngine batch execution     |
|      with CancelToken + per-item progress callbacks                           |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Bulk Edit & Batch Queue Flow

```mermaid
flowchart TD
    SEL["Multi-Select Movies / TV Shows / Songs"] --> DLG["Open BulkEditDialog (or tfm-cli batch)"]
    DLG --> PATCH["Build BulkEditPatch (Genres, Tags, Watched, Rating)"]
    PATCH --> CHECK{"BulkMetadataEditor::isNoOp()?"}
    CHECK -->|No| APPLY["BulkMetadataEditor::applyMovie / applyShow / applySong"]
    CHECK -->|Yes| QUEUE
    APPLY --> REFRESH["Refresh Qt Models & Emit bulkEditCompleted()"]
    REFRESH --> QUEUE{"Batch Queue Actions Checked?"}
    QUEUE -->|Rewrite NFO| NFO["Submit BatchMediaRunner::rewriteMovieNfos() to TaskScheduler"]
    QUEUE -->|Batch Rename| REN["Submit BatchMediaRunner::renameMovies() to TaskScheduler"]
    QUEUE -->|None| DONE["Done"]
    NFO & REN --> TRACK["TaskTracker Updates Bottom TaskProgressBarWidget"]
    TRACK --> DONE
```

---

## 3. Data Model & API Design

### 3.1 `libs/MediaCore/MediaEntities.h` (Additive Trailing Fields)
- Append `std::vector<std::string> tags{};` and `std::vector<RatingEntry> ratings{};` at the end of `TvShow`.
- Append `std::optional<RatingScore> rating{};` at the end of `Song`.

### 3.2 `libs/MediaCore/BulkMetadataEditor.{h,cpp}`

```cpp
enum class ListEditMode : std::uint8_t {
    NoChange = 0U, ///< Leave existing list untouched.
    Add,           ///< Append non-empty items not already present (ASCII case-insensitive).
    Remove,        ///< Remove matching items (ASCII case-insensitive).
    Replace        ///< Replace entire list with deduplicated items.
};

enum class WatchedEdit : std::uint8_t {
    NoChange = 0U,
    MarkWatched,
    MarkUnwatched
};

enum class RatingEdit : std::uint8_t {
    NoChange = 0U,
    Set,           ///< Upsert rating entry for ratingSource (or set single Episode/Song rating).
    Clear          ///< Clear ratings list (or reset single Episode/Song rating).
};

struct BulkEditPatch final {
    ListEditMode genresMode{ListEditMode::NoChange};
    std::vector<std::string> genres{};
    ListEditMode tagsMode{ListEditMode::NoChange};
    std::vector<std::string> tags{};
    WatchedEdit watchedEdit{WatchedEdit::NoChange};
    bool cascadeWatchedToEpisodes{true};
    RatingEdit ratingEdit{RatingEdit::NoChange};
    std::string ratingSource{"user"};
    std::optional<RatingScore> ratingScore{};
    std::uint32_t ratingVotes{1U};
};

struct BulkEditReport final {
    std::size_t itemsEvaluated{0U};
    std::size_t itemsModified{0U};
    std::size_t fieldsChanged{0U};
};
```

Key methods on `BulkMetadataEditor`:
- `[[nodiscard]] static bool isNoOp(const BulkEditPatch& patch) noexcept;` (zero-heap `ZeroHeapGuard` verified).
- `[[nodiscard]] static bool applyMovie(Movie& movie, const BulkEditPatch& patch, std::size_t& outFields);`
- `[[nodiscard]] static bool applyShow(TvShow& show, const BulkEditPatch& patch, std::size_t& outFields);`
- `[[nodiscard]] static bool applyEpisode(Episode& episode, const BulkEditPatch& patch, std::size_t& outFields);`
- `[[nodiscard]] static bool applySong(Song& song, const BulkEditPatch& patch, std::size_t& outFields);`
- `[[nodiscard]] static BulkEditReport applyMovies(std::vector<Movie>& movies, const std::vector<std::size_t>& indices, const BulkEditPatch& patch);` (and sibling `applyShows`, `applySongs`).
- `[[nodiscard]] static std::vector<std::string> parseTokenList(std::string_view csv);` (splits on `,` / `;`, trims ASCII spaces, drops empty tokens, deduplicates case-insensitively).

### 3.3 `libs/MediaCore/BatchMediaRunner.{h,cpp}`

```cpp
enum class BatchJobKind : std::uint8_t {
    WriteNfo = 0U,
    Rename,
    Scrape
};

struct BatchRunResult final {
    std::size_t totalItems{0U};
    std::size_t succeeded{0U};
    std::size_t failed{0U};
    bool canceled{false};
};

class BatchMediaRunner final {
public:
    using ProgressFn = std::function<void(std::size_t done, std::size_t total, std::string_view label)>;

    [[nodiscard]] static BatchRunResult writeMovieNfos(
        tfm::file::IFileSystem& fs,
        std::string_view rootDir,
        const std::vector<Movie>& movies,
        const tfm::file::CancelToken& cancel,
        const ProgressFn& onProgress = {});

    [[nodiscard]] static BatchRunResult renameMovies(
        tfm::file::IFileSystem& fs,
        std::string_view rootDir,
        const std::vector<Movie>& movies,
        std::string_view tmpl,
        bool applyChanges,
        const tfm::file::CancelToken& cancel,
        const ProgressFn& onProgress = {});
};
```
- Checks `cancel.isCanceled()` before every item and stops cleanly without partial NFO corruption.
- Uses `NfoCodec::writeMovie()` + `fs.writeAtomic()` for NFO sidecars (`<stem>.nfo`) and `RenamerEngine::buildPlan()` + `applyPlan()` for renames.

### 3.4 Tier 2 (`libs/FileManagerQt`) & Tier 3 (`apps/gui-qt`, `apps/cli`)

- **`FileManagerController`:**
  - `[[nodiscard]] Q_INVOKABLE int applyBulkMovieEdit(const QList<int>& rows, const tfm::media::BulkEditPatch& patch);`
  - `[[nodiscard]] Q_INVOKABLE int applyBulkShowEdit(const QList<int>& rows, const tfm::media::BulkEditPatch& patch);`
  - `[[nodiscard]] Q_INVOKABLE int applyBulkMusicEdit(const QList<int>& rows, const tfm::media::BulkEditPatch& patch);`
  - `Q_INVOKABLE void enqueueBatchNfoWrite(const QList<int>& movieRows);`
  - `Q_INVOKABLE void enqueueBatchRename(const QList<int>& movieRows, const QString& tmpl, bool applyChanges);`
  - Signal: `void bulkEditCompleted(int modifiedCount);`
- **`BulkEditDialog` (`apps/gui-qt/BulkEditDialog.{h,cpp}`):**
  - Target kind label + selection count.
  - Genres mode combo + line edit; Tags mode combo + line edit; Watched combo (+ cascade checkbox for TV Shows); Rating mode combo + double spin box `[0.0, 10.0]` + source input.
  - Optional batch queue checkboxes: `Write updated .nfo sidecars` and `Batch rename using template`.
  - Pure `buildPatch()` helper for deterministic offscreen unit testing.
- **`MainWindow`:**
  - Enable `QAbstractItemView::ExtendedSelection` on `movieView_`, `tvShowView_`, `musicView_`.
  - Add `Bulk Edit...` toolbar/menu action (`openBulkEditDialog()`) mapping proxy-selected rows back to source model indices.
- **`tfm-cli batch`:**
  - `tfm-cli batch <dir> [--add-genre G] [--remove-genre G] [--add-tag T] [--remove-tag T] [--watched|--unwatched] [--rating R] [--write-nfo] [--apply] [--json]`.

---

## 4. Step-by-Step Implementation Plan

### Step 1: Tier 1 `MediaCore` — `BulkMetadataEditor` & `BatchMediaRunner`
- **Files:**
  - `libs/MediaCore/MediaEntities.h` (append `tags`/`ratings` to `TvShow`, `rating` to `Song`)
  - `libs/MediaCore/BulkMetadataEditor.{h,cpp}` & `BatchMediaRunner.{h,cpp}` (registered in `libs/MediaCore/CMakeLists.txt`)
  - `tests/MediaCoreTests/TestBulkEditorAndBatch.cpp` (registered in `tests/MediaCoreTests/CMakeLists.txt`)
- **Verify:**
  - `ZeroHeapGuard` verifies 0 heap allocations in `BulkMetadataEditor::isNoOp()`.
  - MC/DC unit tests cover `Add`/`Remove`/`Replace`/`NoChange` with case-insensitive deduplication, empty/whitespace tokens, `MarkWatched`/`MarkUnwatched` + TV episode cascade, `RatingEdit::Set`/`Clear` upsert & bounds, out-of-range index guards, `BatchMediaRunner::writeMovieNfos()` atomic writes, `renameMovies()` dry-run vs apply, and mid-batch `CancelToken` cancellation.

### Step 2: Tier 2 `FileManagerQt` & Tier 3 `apps/gui-qt` (`BulkEditDialog` + `MainWindow`)
- **Files:**
  - `libs/FileManagerQt/MusicTableModel.{h,cpp}` (append `genres`/`tags`/`rating` to `MusicRow`)
  - `libs/FileManagerQt/MovieTableModel.{h,cpp}`, `TvShowTableModel.{h,cpp}` (ensure bulk update refresh)
  - `libs/FileManagerQt/FileManagerController.{h,cpp}`
  - `apps/gui-qt/BulkEditDialog.{h,cpp}` (registered in `apps/gui-qt/CMakeLists.txt`)
  - `apps/gui-qt/MainWindow.{h,cpp}` (multi-select + `openBulkEditDialog()`)
- **Verify:**
  - Extend `tests/FileManagerQtTests/TestFileManagerQt.cpp` to verify multi-row `applyBulkMovieEdit()`, `applyBulkShowEdit()`, `applyBulkMusicEdit()`, `BulkEditDialog::buildPatch()`, and `enqueueBatchNfoWrite()` completing via `TaskTracker`.

### Step 3: CLI `tfm-cli batch` Integration
- **Files:**
  - `apps/cli/CliTypes.h`, `CliParser.cpp`, `CliApp.cpp`
  - `tests/CliTuiTests/TestCliParser.cpp`, `TestCliApp.cpp`
- **Verify:**
  - `TestCliParser` validates `batch` flags and rejects invalid `--rating` bounds (`< 0` or `> 10`).
  - `TestCliApp` runs `tfm-cli batch <dir> --add-genre Sci-Fi --watched --rating 8.5 --write-nfo --apply --json` on `MockFileSystem` and verifies updated `.nfo` contents on disk.

### Step 4: Full Verification & Compliance Gate
- **Checks:**
  - Clear `FileManagerQt.dir`, `GuiQtCore.dir`, and `TestFileManagerQt.dir` before rebuilding so MSBuild AutoMOC stays consistent.
  - Full `RelWithDebInfo` build (0 warnings under `/W4`).
  - Full CTest suite (100% pass, including `TestFileManagerQt`).
  - All 4 static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`).
  - Mark **Bulk Editor & Batch Queue Actions** as *Done* in [future_features.md](future_features.md).

---

## 5. Risk & Edge-Case Matrix

| Edge Case | Mitigation | Test Coverage |
| :--- | :--- | :--- |
| Duplicate genres/tags differing only in ASCII case (`"Sci-Fi"` vs `"sci-fi"`) | `equalsIgnoreCaseAscii()` deduplication in `Add`/`Replace`/`Remove` | `TestBulkEditorAndBatch` case-insensitive dedup test |
| Empty or whitespace-only CSV tokens (`"Action, , ,Drama"`) | `parseTokenList()` trims ASCII whitespace and skips empty tokens | `TestBulkEditorAndBatch` token parser test |
| Invalid rating (`-1.0` or `11.5`) supplied via CLI or API | Validated via `RatingScore::create()`; CLI returns `UsageError` | `TestCliParser` + `TestBulkEditorAndBatch` |
| Out-of-range or duplicate row indices passed from UI selection | `applyMovies`/`applyShows`/`applySongs` bounds-check and deduplicate indices | `TestBulkEditorAndBatch` + `TestFileManagerQt` |
| Proxy model sorting/filtering active when user multi-selects rows | `MainWindow::openBulkEditDialog()` maps `QModelIndex` via `mapToSource()` | `TestFileManagerQt` filtered multi-select test |
| User cancels a running batch NFO/rename job mid-flight | `BatchMediaRunner` checks `cancel.isCanceled()` before each item and exits cleanly | `TestBulkEditorAndBatch` cancellation test |
| No-op patch applied to 1,000 items | `isNoOp()` short-circuits in O(1) with zero heap allocations and zero disk writes | `TestBulkEditorAndBatch` `ZeroHeapGuard` test |
