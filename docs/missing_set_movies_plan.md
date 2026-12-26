# Implementation Plan: Missing Movies in Set & Lock/Unlock

> Related docs: [movie_sets_module_plan.md](movie_sets_module_plan.md) | [tmdb_collection_scraping_plan.md](tmdb_collection_scraping_plan.md) | [missing_episodes_detection_plan.md](missing_episodes_detection_plan.md) | [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md)

## 1. Problem Statement

Section **2.1 (Movie Sets / Collections — Missing movies in set detection & lock/unlock inside set view)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L76) notes that while `MovieSet` CRUD, `MovieSetTreeModel`, `TmdbScraper::fetchMovieSet()`, and `Movie::lockData` ([MediaEntities.h](../libs/MediaCore/MediaEntities.h#L157)) already exist:

- There is no Tier 1 helper to diff local movies in a set against the scraped `TMDb` collection `parts[]` list.
- `FileManagerController` has no `setMovieLock()` or `detectMissingSetMovies()` helper.
- `MainWindow`'s `Sets View` context menu does not display missing movies or allow toggling `lockData` on a movie inside a set.

---

## 2. Target Architecture

### ASCII Diagram: Set Completeness Diff & Lock Toggle

```
+-------------------------------------------------------------------------------+
|  Tier 1 (Zero Qt) — libs/MediaCore/MissingSetMovieDetector.{h,cpp}            |
|                                                                               |
|   struct MissingSetMovieOpts {                                                |
|     bool includeUnreleased{true};                                             |
|     std::uint16_t currentYear{0U}; // 0 = no release-year cutoff              |
|   }                                                                           |
|                                                                               |
|   MissingSetMovieDetector::detect(localMovies, knownCollectionMovies, opts)   |
|     - Matches primarily by TMDb external ID (case-insensitive exact match)    |
|     - Falls back to normalized (lowercase title, release year) key            |
|     - Filters future releases when includeUnreleased == false & currentYear>0 |
|     - Deduplicates & sorts missing movies by (year, title)                    |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  Tier 2 — libs/FileManagerQt/FileManagerController.{h,cpp}                    |
|                                                                               |
|   detectMissingSetMovies(knownMovies, opts) -> std::vector<Movie>             |
|   setMovieLocked(movieRow, locked) -> bool   (updates Movie::lockData)        |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  Tier 3 — apps/gui-qt/MainWindow.cpp (Sets View)                              |
|                                                                               |
|   - Set node context menu -> "Check Missing Movies..." (uses fetchMovieSet)   |
|   - Movie leaf context menu -> "Lock Metadata" / "Unlock Metadata"            |
|   - MovieSetTreeModel Status column shows "Locked" badge when lockData==true  |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Missing Set Movies & Lock Flow

```mermaid
flowchart TD
    SET["Set Node in Sets View"] --> FETCH["controller.fetchMovieSet(collectionId)"]
    FETCH --> DIFF["MissingSetMovieDetector::detect(localMovies, remoteParts, opts)"]
    DIFF --> DLG["Missing Movies Dialog (list title + year)"]
    LEAF["Movie Leaf in Sets View"] --> LOCK["controller.setMovieLocked(movieIdx, !lockData)"]
    LOCK --> MODEL["MovieTableModel + MovieSetTreeModel Refresh"]
```

---

## 3. Detailed Component Design

### 3.1 `MissingSetMovieDetector` (`libs/MediaCore/MissingSetMovieDetector.{h,cpp}`)

```cpp
struct MissingSetMovieOpts final {
    bool includeUnreleased{true};  ///< Include future-year entries when false -> filter.
    std::uint16_t currentYear{0U}; ///< Cutoff year for includeUnreleased == false (0 = disabled).
};

class MissingSetMovieDetector final {
public:
    /// @brief Diff local catalog movies against a scraped collection movie list.
    [[nodiscard]] static std::vector<Movie> detect(
        const std::vector<Movie>& localMovies,
        const std::vector<Movie>& collectionMovies,
        const MissingSetMovieOpts& opts = {});
};
```

- **Matching rules:**
  1. Build a `std::set<std::string>` of local TMDb IDs (`ExternalProvider::Tmdb`, non-empty).
  2. Build a `std::set<std::string>` of fallback keys: `lowerAscii(title) + '\x1f' + std::to_string(year)` (when `year` is present) or `lowerAscii(title)` when `year` is absent.
  3. For each candidate in `collectionMovies`:
     - Skip if its TMDb ID matches a local TMDb ID.
     - Skip if it has no TMDb ID and its fallback key matches a local movie.
     - When `!opts.includeUnreleased && opts.currentYear > 0U`, skip if `candidate.year.has_value() && candidate.year->value() > opts.currentYear`.
     - Deduplicate by TMDb ID (if present) or fallback key.
  4. Sort result by `(year.value_or(0), lowerAscii(title))`.
- Zero Qt, zero `std::regex`, `CERT STR37-C` (`AsciiUtils`).

### 3.2 Tier 2 (`libs/FileManagerQt/FileManagerController.{h,cpp}`, `MovieSetTreeModel.cpp`)

```cpp
/// @brief Diff current catalog movies against a scraped collection's member list.
[[nodiscard]] std::vector<tfm::media::Movie> detectMissingSetMovies(
    const std::vector<tfm::media::Movie>& collectionMovies,
    const tfm::media::MissingSetMovieOpts& opts = {}) const;

/// @brief Toggle Movie::lockData on movieRow without touching other fields.
[[nodiscard]] bool setMovieLocked(int movieRow, bool locked);
```

- `MovieSetTreeModel::data()` (`kColStatus`): append ` [Locked]` when `m.lockData` is `true` (e.g., `"Watched [Locked]"` or `"Unwatched [Locked]"`).

### 3.3 Tier 3 (`apps/gui-qt/MainWindow.cpp`)

In `movieSetTreeView_`'s `customContextMenuRequested`:
- On `SetNodeKind::Set`: add `"Check Missing Movies..."` (fetches via `fetchMovieSet()`, runs `detectMissingSetMovies()`, and shows missing titles/years).
- On `SetNodeKind::Movie`: add `"Lock Metadata"` / `"Unlock Metadata"` toggling `controller_.setMovieLocked(ref.movieIdx, !m.lockData)`.

---

## 4. Safety & Compliance Invariants

- **Zero Qt in Tier 1 (`MediaCore`).**
- **Reuses existing `Movie::lockData`** — no entity or SQLite schema changes required.
- **No `std::regex`; STR37-C (`AsciiUtils`), strict `<cstdint>`/`<cstddef>` IWYU, `{}` on all `if`, function names `< 30` chars.**

---

## 5. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `libs/MediaCore/MissingSetMovieDetector.{h,cpp}` and register in `libs/MediaCore/CMakeLists.txt` | `MediaCore` compiles cleanly with 0 warnings |
| **2** | Add unit & edge-case tests in `tests/MediaCoreTests/TestMovieSets.cpp` | TMDb ID match, title/year fallback, unreleased cutoff, deduplication, sorting, empty inputs pass |
| **3** | Add `detectMissingSetMovies()` and `setMovieLocked()` on `FileManagerController` + `[Locked]` display in `MovieSetTreeModel` + context menu actions in `MainWindow` | `TestFileManagerQt` & `tfm-gui` build cleanly with 0 warnings |
| **4** | Add Tier 2 edge-case tests in `tests/FileManagerQtTests/TestFileManagerQt.cpp` and mark gap *None* in [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L76) | Full tests + static checks + `verify_relative_paths.py --strict` pass |

---

## 6. Edge-Case Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestMovieSets.cpp` | 1. TMDb ID match marks movie present even when local title differs.<br>2. Fallback `(lowerAscii(title), year)` match works when local movie lacks TMDb ID.<br>3. `includeUnreleased = false` with `currentYear` filters future releases.<br>4. Duplicate candidates in `collectionMovies` are emitted only once.<br>5. Result sorted by `(year, title)`; empty inputs return empty vector. |
| `TestFileManagerQt.cpp` | 1. `setMovieLocked()` toggles `lockData` on valid row and returns `false` on out-of-range row.<br>2. `MovieSetTreeModel` displays `[Locked]` in `kColStatus` when `lockData` is `true`.<br>3. `detectMissingSetMovies()` returns only missing movies against `movieModel_`. |
