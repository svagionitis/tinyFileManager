# Implementation Plan: Missing Episodes Detection

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [rich_entity_fields_plan.md](rich_entity_fields_plan.md) | [client_feature_parity.md](client_feature_parity.md)

## 1. Problem Statement

Section **2.2 (TV Show & Episode Management — Missing Episodes Detection)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L83) notes that tinyFileManager cannot diff local TV episode files against a scraped TVDb/TMDb episode list to report missing episodes, with toggles for **Specials (Season 0)** and **unaired future episodes**.

---

## 2. Target Architecture

### ASCII Diagram: Pure C++17 Episode Gap Diff Engine

```
+-------------------------------------------------------------------------------+
|  Tier 1 (Zero Qt) — libs/MediaCore/MissingEpisodeDetector.{h,cpp}             |
|                                                                               |
|   localShow (TvShow)   +   remoteEpisodes (vector<Episode>)                   |
|           |                           |                                       |
|           +-------------+-------------+                                       |
|                         v                                                     |
|           MissingEpisodeDetector::detect(localShow, remote, opts)             |
|             - opts.includeSpecials (default: false -> skip season 0)          |
|             - opts.includeUnaired  (default: false -> skip aired > todayUtc)  |
|             - opts.todayIso        (YYYY-MM-DD, deterministic for tests)      |
|                         |                                                     |
|                         v                                                     |
|           MissingEpisodeReport {                                              |
|             showTitle, localCount, remoteEvaluated, unairedSkipped,           |
|             specialsSkipped, missing[] (season, episode, title, aired)        |
|           }                                                                   |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Detection & Filtering Flow

```mermaid
flowchart TD
    LOC["Local TvShow<br/>(Present Episode (S,E) Keys)"] --> DIFF["MissingEpisodeDetector::detect()"]
    REM["Scraped Remote Episode List<br/>(TVDb / TMDb)"] --> DIFF
    OPTS["MissingEpisodeOptions<br/>(includeSpecials, includeUnaired, todayIso)"] --> DIFF
    DIFF --> FLT{"Filter Rules"}
    FLT -->|Season == 0 &amp; !includeSpecials| SK1["Increment specialsSkipped"]
    FLT -->|aired &gt; todayIso &amp; !includeUnaired| SK2["Increment unairedSkipped"]
    FLT -->|Key Present Locally| OK["Already On Disk"]
    FLT -->|Key Absent Locally| MISS["Append to report.missing[] (Sorted S/E)"]
```

---

## 3. Detailed Component Design

### 3.1 `MissingEpisodeDetector` (`libs/MediaCore/MissingEpisodeDetector.{h,cpp}`)

Zero Qt, zero `std::regex`, deterministic (accepts explicit `todayIso` string so unit tests never depend on wall-clock date):

```cpp
struct MissingEpisodeOptions final {
    bool includeSpecials{false}; ///< Include Season 0 specials in missing diff.
    bool includeUnaired{false};  ///< Include episodes with aired > todayIso (or empty aired).
    std::string todayIso{};      ///< Reference UTC date "YYYY-MM-DD" (empty -> no date cutoff).
};

struct MissingEpisodeEntry final {
    std::uint16_t seasonNumber{0U};
    std::uint16_t episodeNumber{0U};
    std::string title{};
    std::string aired{};
    bool isSpecial{false};
    bool isUnaired{false};
};

struct MissingEpisodeReport final {
    std::string showTitle{};
    std::size_t localCount{0U};
    std::size_t remoteEvaluated{0U};
    std::size_t specialsSkipped{0U};
    std::size_t unairedSkipped{0U};
    std::vector<MissingEpisodeEntry> missing{}; ///< Deterministically sorted by (season, episode).
};
```

- **Presence key:** `(seasonNumber, episodeNumber)` packed into `std::uint32_t` (`(static_cast<std::uint32_t>(s) << 16U) | e`).
- **Date comparison:** Reuses ISO `YYYY-MM-DD` validation (`isValidIsoDate()` from `MediaValueObjects.h`). An episode is marked `isUnaired = true` when:
  - `todayIso` is valid AND (`aired` is valid and `aired > todayIso`) OR (`aired` is empty and `!includeUnaired`? Empty `aired` is treated as unaired when `todayIso` is set so unscheduled TBD episodes do not cause false positives).
- **Local file check:** An episode in `localShow` counts as present only when `!ep.files.empty()` (so placeholder/missing stubs without files are still detected as missing).
- **Deduplication & sorting:** Remote duplicate `(S, E)` entries are deduplicated; output `missing[]` is sorted ascending by `(seasonNumber, episodeNumber)`.

### 3.2 Safety & Compliance Invariants

- **Zero Qt in Tier 1:** Lives in `libs/MediaCore`.
- **No `std::regex`**, strict `<cstdint>`/`<cstddef>` IWYU, `{}` on all `if`, explicit `static_cast`.
- **Deterministic:** Tests pass explicit `todayIso` (e.g. `"2026-12-24"`).

---

## 4. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `libs/MediaCore/MissingEpisodeDetector.{h,cpp}` and register in `libs/MediaCore/CMakeLists.txt` | Compiles cleanly with 0 warnings |
| **2** | Add unit & boundary tests in `tests/MediaCoreTests/TestMissingEpisodes.cpp` | Specials toggle, unaired cutoff, empty `aired`, no-file stubs, dedup, sorting, and empty-input cases pass |
| **3** | Optional follow-up: wire Tier 2 `FileManagerController` toggle & TV show inspector/CLI `missing-episodes` view | Full CTest + static compliance checks pass |
| **4** | Mark row *Implemented* in [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L83) | `verify_relative_paths.py --strict` passes |

---

## 5. Edge-Case Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestMissingEpisodes.cpp` | 1. Detects missing aired episodes while skipping present episodes with files.<br>2. Local `Episode` entry with empty `files` vector is still reported as missing.<br>3. `includeSpecials = false` skips Season 0 and increments `specialsSkipped`; `true` includes them with `isSpecial = true`.<br>4. `includeUnaired = false` skips future (`aired > todayIso`) and unscheduled (`aired == ""`) episodes and increments `unairedSkipped`; `true` includes them with `isUnaired = true`.<br>5. Deduplicates duplicate remote `(S, E)` entries and sorts output ascending by `(season, episode)`.<br>6. Handles empty local show, empty remote list, and `aired == todayIso` (counts as aired, included). |
