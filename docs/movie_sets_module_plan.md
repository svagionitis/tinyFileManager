# Implementation Plan: Dedicated Movie Sets Module & Tree View

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [tv_show_tree_view_plan.md](tv_show_tree_view_plan.md) | [protocols/catalog_schema.md](protocols/catalog_schema.md)

## 1. Problem Statement

Section **2.1 (Movie Sets / Collections)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L73) notes that while `MovieSet` exists in [MediaEntities.h](../libs/MediaCore/MediaEntities.h#L109-L117) and `Movie::setName` is parsed/written by [NfoCodec.cpp](../libs/MediaCore/NfoCodec.cpp#L434-L453):

- [ICatalogStore.h](../libs/MediaCore/ICatalogStore.h), [SqliteCatalogStore.h](../libs/MediaCore/SqliteCatalogStore.h), and `MemoryCatalogStore` have no `MovieSet` CRUD methods or `movie_sets` table.
- No Tier 1 grouping helper derives `MovieSet` collections from indexed movies.
- There is no Tier 2 arena-backed `MovieSetTreeModel` (`Set -> Movies`), no `MainWindow` Movie Sets view, and no `tfm-cli sets` subcommand.

Out of scope for this plan (tracked separately in §2.1): TMDb `collection/{id}` scraping, shared `movieset-artwork` folder conventions, and missing-movies-in-set diffing.

---

## 2. Target Architecture

### ASCII Diagram: Movie Sets Data & UI Flow

```
+-------------------------------------------------------------------------------+
|  Tier 1 (Zero Qt) — libs/MediaCore                                            |
|                                                                               |
|   SqliteCatalogStore (Schema v5 migration: `movie_sets` + `movies.set_id`)    |
|     - upsertMovieSet(MovieSet&) / findMovieSet(id) / listMovieSets()          |
|     - removeMovieSet(id) (clears movies.set_id, never deletes movies)         |
|   MemoryCatalogStore (matching in-memory map for offline/unit tests)          |
|                                                                               |
|   MovieSetGrouper::groupMovies(movies, existingSets)                          |
|     - Deterministic case-insensitive grouping by Movie::setName               |
|     - Preserves existing MovieSet overview/artwork/id when names match        |
|     - Sorts sets alphabetically and movies by (year, title)                   |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  Tier 2 — libs/FileManagerQt                                                  |
|                                                                               |
|   MovieSetTreeModel (arena-backed QAbstractItemModel, zero raw new/delete)    |
|     - 2-level hierarchy: Set -> Movie                                         |
|     - Columns: Title, Year, Count/Runtime, Rating, Status                     |
|     - Reuses TvShowTreeModel arena pattern (1-based internalId())             |
|   FileManagerController                                                       |
|     - movieSetTreeModel(), rebuildMovieSets(), create/rename/deleteMovieSet() |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  Tier 3 — apps/gui-qt & apps/cli                                              |
|                                                                               |
|   MainWindow: toggleable `QTreeView` on Movies page (or dedicated Sets tab)   |
|     - Double-click Movie -> existing EntityEditDialog                         |
|     - Right-click Set -> Rename / Delete Set (movies preserved)               |
|   tfm-cli: `tfm-cli sets list | show <name>` (optional read-only CLI parity)  |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Movie Set Grouping & Persistence

```mermaid
flowchart TD
    M["Indexed Movies (Movie::setName)"] --> GRP["MovieSetGrouper::groupMovies()"]
    EX["Existing MovieSets (Catalog Store)"] --> GRP
    GRP --> SETS["Sorted MovieSet[] + Member Indices"]
    SETS --> DB["ICatalogStore (SQLite v5 / Memory)"]
    SETS --> MODEL["MovieSetTreeModel (Set -> Movie Arena)"]
    MODEL --> UI["MainWindow QTreeView (Sets View)"]
    MODEL --> CLI["tfm-cli sets list / show"]
```

---

## 3. Detailed Component Design

### 3.1 Catalog Store CRUD (`libs/MediaCore/ICatalogStore.h`, `SqliteCatalogStore.{h,cpp}`, `MemoryCatalogStore.{h,cpp}`)

Add virtual methods on `ICatalogStore` with default implementations returning `CatalogError::IoError` or add pure virtual methods implemented in both stores (only 2 concrete stores exist):

```cpp
[[nodiscard]] virtual CatalogError upsertMovieSet(MovieSet& set) = 0;
[[nodiscard]] virtual CatalogError findMovieSet(MediaId id, MovieSet& outSet) const = 0;
[[nodiscard]] virtual CatalogError listMovieSets(std::vector<MovieSet>& outSets) const = 0;
[[nodiscard]] virtual CatalogError removeMovieSet(MediaId id) = 0;
```

- **SQLite migration v5 (`kCurrentSchemaVersion = 5U`):**
  ```sql
  CREATE TABLE IF NOT EXISTS movie_sets (
      id INTEGER PRIMARY KEY AUTOINCREMENT,
      name TEXT NOT NULL UNIQUE COLLATE NOCASE,
      overview TEXT NOT NULL DEFAULT '',
      artwork_json TEXT NOT NULL DEFAULT '[]'
  );
  ```
  - Add nullable `set_id INTEGER` column to `movies` (if not already present) with `ON DELETE SET NULL` semantics (enforced in `removeMovieSet()` via `UPDATE movies SET set_id = NULL WHERE set_id = ?`).
  - Update [protocols/catalog_schema.md](protocols/catalog_schema.md) in the same change (wire/schema sync rule).
- **Safe deletion:** `removeMovieSet()` never deletes member movies; it only clears `set_id` (and caller may clear `setName` if desired).
- **Prepared statements only:** Zero string interpolation; reuse existing JSON helpers for `artwork_json`.

### 3.2 Grouping Helper (`libs/MediaCore/MovieSetGrouper.{h,cpp}`)

```cpp
struct MovieSetGroup final {
    MovieSet set{};
    std::vector<std::size_t> movieIndices{};
};

class MovieSetGrouper final {
public:
    /// @brief Group movies by trimmed case-insensitive Movie::setName.
    [[nodiscard]] static std::vector<MovieSetGroup> groupMovies(
        const std::vector<Movie>& movies,
        const std::vector<MovieSet>& existingSets = {});
};
```

- Uses `AsciiUtils::toLowerAscii` (`CERT STR37-C`) for normalized keys; preserves first-seen display casing unless matched by an `existingSets` entry.
- Movies with empty/whitespace-only `setName` are omitted from set groups.
- Sorts groups alphabetically by normalized name, and sorts `movieIndices` within each group by `(year.value_or(0), title)` for deterministic UI order.
- Zero Qt, zero `std::regex`.

### 3.3 Arena-Backed Tree Model (`libs/FileManagerQt/MovieSetTreeModel.{h,cpp}`)

Follow [TvShowTreeModel.h](../libs/FileManagerQt/TvShowTreeModel.h) verbatim:

```cpp
enum class SetNodeKind : std::uint8_t {
    Invalid = 0U,
    Set,
    Movie
};

struct SetNodeRef final {
    SetNodeKind kind{SetNodeKind::Invalid};
    int setIdx{-1};
    int movieIdx{-1}; ///< Index into the backing Movie list.
};
```

- Contiguous `std::vector<TreeNode>` arena with 1-based `internalId()` (zero raw `new`/`delete`).
- Columns: `Title` (`Set name` / `Movie title`), `Year` (range or year), `Count` (movie count on Set row), `Rating`, `Status` (e.g., `Watched` / `Unwatched`).
- `setData(movies, groups)` calls `beginResetModel()` / `endResetModel()` cleanly.

### 3.4 Controller & UI (`libs/FileManagerQt/FileManagerController.{h,cpp}`, `apps/gui-qt/MainWindow.{h,cpp}`)

- **Controller:**
  - Owns `MovieSetTreeModel movieSetTreeModel_{}`.
  - `rebuildMovieSets()` runs `MovieSetGrouper::groupMovies(movieModel_.movies(), sets_)` and refreshes `movieSetTreeModel_`.
  - `createMovieSet(name, overview)`, `renameMovieSet(setIdx, newName)` (updates `setName` on member movies), `deleteMovieSet(setIdx)` (clears `setName` on member movies without deleting files or movie entries), and `assignMovieToSet(movieRow, setName)`.
- **MainWindow:**
  - Add a `"Sets View"` toggle button on the Movies toolbar (matching the TV Shows `"Tree View"` toggle in [tv_show_tree_view_plan.md](tv_show_tree_view_plan.md)) that switches between flat `movieView_` and `movieSetTreeView_`.
  - Double-clicking a `Movie` leaf opens the existing `EntityEditDialog`.
  - Context menu on a `Set` node provides `Rename Set...` and `Delete Set` (confirming movies remain in library).

### 3.5 CLI Parity (`apps/cli`)

Add read-only `sets` subcommand (zero Qt, reuses `MediaLibraryIndexer::indexMovies()` and `MovieSetGrouper::groupMovies()`):

```text
tfm-cli sets list --root <dir> [--json]
tfm-cli sets show <name> --root <dir> [--json]
```

- **`CliTypes.h`:**
  - Add `Sets` to `CliCommandKind`.
  - Add `std::string setAction{};` (`"list"` or `"show"`) and `std::string setName{};` on `CliOptions` (or `SetsOptions`).
- **`CliParser.cpp`:**
  - Match `"sets"` top-level command; require action (`"list"` or `"show"`).
  - For `"show"`, require non-empty `<name>` argument; reject unknown flags with `CliExitCode::UsageError`.
  - Require `--root <dir>` (default `.` if omitted or consistent with sibling commands).
- **`CliApp.cpp`:**
  - Index movies under `root` via `MediaLibraryIndexer::indexMovies()`, then call `MovieSetGrouper::groupMovies(movies)`.
  - `list`: print table (`Name`, `Movies`, `Years`) or JSON array `[{"name":"...","count":N,"movies":[...]}]`.
  - `show <name>`: case-insensitive lookup via `AsciiUtils::equalsIgnoreCase`; print member movies (`title (year)`) or JSON object; return `CliExitCode::RuntimeError` (or exit `1`) with clear error if set is not found.
- **Safety:** Read-only (no filesystem mutations); uses existing `CatalogExporter::escapeJson()` for JSON output.
- **TUI parity (`apps/tui/TuiActions.{h,cpp}`):** `TuiActions::listMovieSets(state, ctx)` populates `state.modalLines` via `MovieSetGrouper::groupMovies()`, including `[Locked]` badges when `Movie::lockData` is `true`.

---

## 4. Safety & Compliance Invariants

- **Zero Qt in Tier 1 (`MediaCore`).**
- **Zero raw `new`/`delete` in `MovieSetTreeModel`** (arena `std::vector<TreeNode>`).
- **Schema spec sync:** Update [protocols/catalog_schema.md](protocols/catalog_schema.md) in the same commit as SQLite migration v5.
- **No accidental movie deletion:** `removeMovieSet()` / `deleteMovieSet()` clears association only.
- **STR37-C (`AsciiUtils`), strict `<cstdint>`/`<cstddef>` IWYU, `{}` on all `if`, function names `< 30` chars.**

---

## 5. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | *(Done)* Add `MovieSet` CRUD to `ICatalogStore`, `MemoryCatalogStore`, and `SqliteCatalogStore` (migration v5) + update [protocols/catalog_schema.md](protocols/catalog_schema.md) | `TestMediaCore` CRUD + migration v4->v5 tests pass |
| **2** | *(Done)* Add `libs/MediaCore/MovieSetGrouper.{h,cpp}` + unit tests in `tests/MediaCoreTests/TestMovieSets.cpp` | Grouping, casing, sorting, empty `setName`, metadata preservation pass |
| **3** | *(Done)* Add `libs/FileManagerQt/MovieSetTreeModel.{h,cpp}` + controller hooks (`FileManagerController`) | `TestFileManagerQt` model + controller tests pass |
| **4** | *(Done)* Mount toggleable `movieSetTreeView_` in `MainWindow` Movies page | `tfm-gui` builds cleanly with 0 warnings |
| **5** | Add `tfm-cli sets list|show <name> [--json]` (`CliTypes.h`, `CliParser.cpp`, `CliApp.cpp`) | `TestCliApp` & `TestCliParser` pass |
| **6** | Update [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L73) and run `verify_relative_paths.py --strict` | Full CTest + static compliance checks pass |

---

## 6. Edge-Case & Fault-Injection Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestMovieSets.cpp` | 1. `SqliteCatalogStore` v4->v5 migration preserves existing movies and enables `movie_sets` CRUD.<br>2. `upsertMovieSet()` enforces case-insensitive uniqueness; `removeMovieSet()` clears `movies.set_id` without deleting movies.<br>3. `MovieSetGrouper::groupMovies()` merges case-variant `setName` values, ignores empty/whitespace names, preserves existing `overview`/`artwork`, and sorts sets/movies deterministically.<br>4. Duplicate/unmatched `existingSets` handled cleanly. |
| `TestFileManagerQt.cpp` | *(Done)* 1. `MovieSetTreeModel` validates `index()`/`parent()`/`rowCount()`/`nodeRefAt()` for empty library, single-movie set, and multi-movie set.<br>2. Invalid/out-of-range `QModelIndex` returns `SetNodeKind::Invalid` safely.<br>3. `renameMovieSet()` and `deleteMovieSet()` update member movies without deleting them. |
| `TestCliParser.cpp` / `TestCliApp.cpp` | 1. Parses `sets list --json` and `sets show "The Matrix Collection"`.<br>2. Rejects missing action, unknown action, or `sets show` with missing name (`UsageError`).<br>3. `sets list` prints sorted sets and JSON; `sets show` matches case-insensitively and returns error on unknown set. |
