# Implementation Plan: Episode Groups / Ordering

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [missing_episodes_detection_plan.md](missing_episodes_detection_plan.md) | [client_feature_parity.md](client_feature_parity.md)

## 1. Problem Statement

Section **2.2 (TV Show & Episode Management — Episode Groups / Ordering)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L85) notes that `Episode` in [MediaEntities.h](../libs/MediaCore/MediaEntities.h#L163-L181) currently holds only a single `(seasonNumber, episodeNumber)` pair, with no episode-order model, alternate ordering mapper, or side-by-side comparison view.

---

## 2. Target Architecture

### ASCII Diagram: Episode Group Ordering & Compare Pipeline

```
+-------------------------------------------------------------------------------+
|  Tier 1 (Zero Qt) — libs/MediaCore/EpisodeOrdering.{h,cpp}                    |
|                                                                               |
|   enum class EpisodeOrder : std::uint8_t {                                    |
|     Aired = 0U, Dvd, Absolute, Streaming, Digital                             |
|   }                                                                           |
|                                                                               |
|   EpisodeGroup { id, name, order, entries[] { targetS, targetE, airedS, airedE } } |
|                                                                               |
|   EpisodeOrdering::compareOrders(localShow, group)                            |
|     -> EpisodeOrderDiff[] { title, airedS, airedE, targetS, targetE, changed }|
|                                                                               |
|   EpisodeOrdering::remapShow(localShow, group)                                |
|     -> remaps Episode (S, E) & rebuilds Season buckets deterministically      |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  Tier 2/3 (Optional Follow-up)                                                |
|    - Scraper fetch of TMDb/TVDb episode groups into EpisodeGroup              |
|    - Qt6 Compare dialog showing side-by-side Current vs Target (S, E)         |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Compare & Remap Flow

```mermaid
flowchart TD
    SHOW["Local TvShow (Current Seasons/Episodes)"] --> CMP["EpisodeOrdering::compareOrders()"]
    GRP["EpisodeGroup (Aired / DVD / Absolute / Streaming / Digital)"] --> CMP
    CMP --> DIFF["EpisodeOrderDiff[] (Side-by-Side Table)"]
    DIFF --> USER{"Apply Remap?"}
    USER -->|Yes| REMAP["EpisodeOrdering::remapShow()"]
    REMAP --> OUT["Re-bucketed TvShow (Sorted Seasons & Episodes)"]
    USER -->|No| KEEP["Preserve Original Order"]
```

---

## 3. Detailed Component Design

### 3.1 `EpisodeOrdering` (`libs/MediaCore/EpisodeOrdering.{h,cpp}`)

```cpp
enum class EpisodeOrder : std::uint8_t {
    Aired = 0U,
    Dvd,
    Absolute,
    Streaming,
    Digital
};

struct EpisodeGroupEntry final {
    std::uint16_t sourceSeason{0U};  ///< Existing Aired/current season number.
    std::uint16_t sourceEpisode{0U}; ///< Existing Aired/current episode number.
    std::uint16_t targetSeason{0U};  ///< Target season number (1 for Absolute).
    std::uint16_t targetEpisode{0U}; ///< Target episode number.
};

struct EpisodeGroup final {
    std::string id{};
    std::string name{};
    EpisodeOrder order{EpisodeOrder::Aired};
    std::vector<EpisodeGroupEntry> entries{};
};

struct EpisodeOrderDiff final {
    std::string title{};
    std::uint16_t sourceSeason{0U};
    std::uint16_t sourceEpisode{0U};
    std::uint16_t targetSeason{0U};
    std::uint16_t targetEpisode{0U};
    bool changed{false};
};
```

- **Slug helpers:** `orderSlug(EpisodeOrder)` and `parseOrder(std::string_view, EpisodeOrder&)` using `AsciiUtils` (`"aired"`, `"dvd"`, `"absolute"`, `"streaming"`, `"digital"`).
- **Compare:** Matches each local episode by packed `(sourceSeason, sourceEpisode)` key. Unmapped episodes retain their original `(S, E)` with `changed = false`.
- **Remap:** Produces a **new** `TvShow` with remapped episodes re-bucketed into sorted `Season` vectors (never mutates the input in-place; empty seasons are omitted). Detects target `(targetSeason, targetEpisode)` collisions and returns `false` without partial mutation.

### 3.2 Safety & Compliance Invariants

- **Collision safety:** `remapShow()` rejects duplicate target `(S, E)` assignments cleanly before modifying output.
- **Zero Qt, zero `std::regex`, CERT STR37-C (`AsciiUtils`), strict `<cstdint>`/`<cstddef>` IWYU.**

---

## 4. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `libs/MediaCore/EpisodeOrdering.{h,cpp}` and register in `libs/MediaCore/CMakeLists.txt` | Compiles cleanly with 0 warnings |
| **2** | Add unit & collision tests in `tests/MediaCoreTests/TestEpisodeOrdering.cpp` | Aired/DVD/Absolute/Streaming/Digital mapping, compare diffs, collision rejection, and sorting pass |
| **3** | Tier 2/3 Compare dialog wired (`FileManagerController` + `MainWindow`); remote scraper fetch tracked in [remote_episode_group_fetch_plan.md](remote_episode_group_fetch_plan.md) | `TestFileManagerQt` & `tfm-gui` compile cleanly with 0 warnings |
| **4** | Mark row *Implemented* in [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L85) | `verify_relative_paths.py --strict` passes |

---

## 5. Edge-Case Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestEpisodeOrdering.cpp` | 1. `parseOrder()` / `orderSlug()` round-trip for all 5 orders + invalid slug rejection.<br>2. `compareOrders()` marks changed vs unchanged vs unmapped episodes.<br>3. `remapShow()` maps multi-season Aired -> single-season Absolute (`Season 1`) cleanly and sorts seasons/episodes.<br>4. Collision where two source episodes map to the same target `(S, E)` returns `false` safely.<br>5. Empty show or empty group returns cleanly with zero changes. |
