# Implementation Plan: Hierarchical Tree View (`Show -> Season -> Episode`)

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [single_entity_metadata_editor_plan.md](single_entity_metadata_editor_plan.md) | [episode_groups_ordering_plan.md](episode_groups_ordering_plan.md)

## 1. Problem Statement

Section **2.2 (TV Show & Episode Management — Hierarchical Tree View)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L86) notes that `tfm-gui` currently renders TV Shows in a flat `QTableView` (`tvShowView_`) backed by [TvShowTableModel.h](../libs/FileManagerQt/TvShowTableModel.h), so users cannot expand seasons or inspect/edit individual episodes directly.

---

## 2. Target Architecture

### ASCII Diagram: Flat-Index-Backed `TvShowTreeModel` (Zero Raw `new`/`delete`)

```
+-------------------------------------------------------------------------------+
|  Tier 2 — libs/FileManagerQt/TvShowTreeModel.{h,cpp} (QAbstractItemModel)     |
|                                                                               |
|   std::vector<Node> nodes_ (contiguous arena; internalId = node index + 1)    |
|     Node { kind: Show | Season | Episode, showIdx, seasonIdx, epIdx,          |
|            parentNodeIdx, firstChild, childCount }                            |
|                                                                               |
|   Tree Hierarchy:                                                             |
|     [Show]    "Andor"          | 2022 | 1 | 12 | Continuing                   |
|       [Season]  "Season 01"    |      |   | 12 |                              |
|         [Episode] "S01E01 - Kassa"          | 2022-09-21 | Watched            |
|         [Episode] "S01E02 - That Would Be Me" | 2022-09-21 | Missing/Unwatched|
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  Tier 3 — apps/gui-qt/MainWindow                                              |
|    - Keeps existing TvShowTableModel intact (zero breaking changes)           |
|    - Optional QTreeView backed by TvShowTreeModel synchronized with model     |
|      resets, selection -> Inspector, and double-click -> EntityEditDialog     |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Selection & Editing Dispatch

```mermaid
flowchart TD
    DATA["std::vector&lt;TvShow&gt; (from TvShowTableModel)"] --> TREE["TvShowTreeModel::setShows()"]
    TREE --> ARENA["Contiguous Node Arena (0 Raw new/delete)"]
    ARENA --> VIEW["QTreeView (Show -> Season -> Episode)"]
    VIEW --> SEL{"NodeKind"}
    SEL -->|Show| SH["controller.selectTvShow(showIdx)"]
    SEL -->|Season| SE["Show Season Summary in Inspector"]
    SEL -->|Episode| EP["Show Episode Files/Details &amp; Edit Episode Dialog"]
```

---

## 3. Detailed Component Design

### 3.1 `TvShowTreeModel` (`libs/FileManagerQt/TvShowTreeModel.{h,cpp}`)

Uses a contiguous `std::vector<TreeNode>` arena (no raw `new`/`delete`, O(1) `index()` and `parent()` via `internalId()` storing 1-based node index):

- **Columns:**
  - `kColTitle = 0` (`Title`)
  - `kColDate = 1` (`Year / Aired`)
  - `kColSeasons = 2` (`Seasons`)
  - `kColEpisodes = 3` (`Episodes`)
  - `kColStatus = 4` (`Status / Watched`)
  - `kColumnCount = 5`
- **Public API:**
  - `void setShows(std::vector<tfm::media::TvShow> shows);`
  - `[[nodiscard]] NodeRef nodeRefAt(const QModelIndex& idx) const noexcept;` (returns `{ kind, showIdx, seasonIdx, epIdx }`, `kind == NodeKind::Invalid` on bad index).
  - Standard `QAbstractItemModel` overrides: `index()`, `parent()`, `rowCount()`, `columnCount()`, `data()`, `headerData()`.
- **Display rules:**
  - `Show`: `title`, premiere `year`, `seasons.size()`, total episodes count, `status`.
  - `Season`: `name` or `"Season %02d"` (`"Specials"` when `seasonNumber == 0`), empty date, empty seasons, `episodes.size()`, watched count (`"%1/%2"`).
  - `Episode`: `"S%02dE%02d - %s"`, `aired`, empty, empty, `"Watched"` / `"Unwatched"` (or `"Missing"` when `ep.files.empty()`).
- **Backward compatibility:** Existing `TvShowTableModel` stays completely untouched so all existing proxy/layout/table tests keep passing with zero risk.

### 3.2 Safety & Compliance Invariants

- **Zero raw `new`/`delete`:** Contiguous `std::vector<TreeNode>` arena owned by `TvShowTreeModel`.
- **Bounds checks:** `index()`, `parent()`, `rowCount()`, `data()`, and `nodeRefAt()` validate `internalId()` against `nodes_.size()` safely.
- **Zero Qt in Tier 1:** `TvShowTreeModel` resides strictly in Tier 2 (`libs/FileManagerQt`).

---

## 4. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `libs/FileManagerQt/TvShowTreeModel.{h,cpp}` and register in `libs/FileManagerQt/CMakeLists.txt` | `FileManagerQt` compiles with 0 warnings |
| **2** | Add unit & boundary tests in `tests/FileManagerQtTests/TestFileManagerQt.cpp` | `Show -> Season -> Episode` hierarchy, `parent()`/`index()` round-trips, `Specials` label, `Missing` status, `nodeRefAt()`, and empty model pass |
| **3** | Optional follow-up: wire toggleable `QTreeView` in `MainWindow` alongside `tvShowView_` | `tfm-gui` builds cleanly |
| **4** | Run `TestFileManagerQt` and static compliance checks, update [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L86) | All checks pass |

---

## 5. Edge-Case Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestFileManagerQt.cpp` (`TvShowTreeModelExpandsHierarchyAndValidatesIndices`) | 1. Empty model returns `rowCount == 0` and invalid `index()`/`nodeRefAt()`.<br>2. Multi-season show builds `Show -> Season -> Episode` hierarchy with exact `rowCount()` at each level.<br>3. `parent()` of `Show` is invalid; `parent()` of `Season` is `Show`; `parent()` of `Episode` is `Season`.<br>4. Season 0 renders `"Specials"`; episode with empty `files` renders `"Missing"`; watched episode renders `"Watched"`.<br>5. `nodeRefAt()` returns exact `(showIdx, seasonIdx, epIdx)` for each node kind. |
