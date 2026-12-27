# Implementation Plan: TVDb Episode Pagination Truncation Notice

> Related docs: [codebase_architecture_review.md](codebase_architecture_review.md)

## 1. Problem Statement

In [TvdbScraper.cpp](../libs/ScraperCore/TvdbScraper.cpp), `fetchTvdbEpMap()` stops paginating at `kMaxTvdbPages = 20U` even when `tvdbHasNextPage(root)` is still `true`. Currently the loop exits silently and returns `ScraperError::Ok`, giving callers and users no signal that an episode group is partial.

---

## 2. Target Architecture

### ASCII Diagram: Truncation Flag Propagation

```
+-------------------------------------------------------------------------------+
|  TvdbScraper::fetchEpisodeGroups()                                            |
|    fetchTvdbEpMap(..., "default", baseMap, baseTruncated)                     |
|    fetchTvdbEpMap(..., spec.slug, altMap, altTruncated)                       |
|      • If page + 1U == kMaxTvdbPages && tvdbHasNextPage(root):                |
|          outTruncated = true                                                  |
|    group.truncated = baseTruncated || altTruncated                            |
+-------------------------------------------------------------------------------+
                                  │
                                  ▼
+-------------------------------------------------------------------------------+
|  EpisodeOrderDialog (Tier 3 Qt)                                               |
|    • Appends " [partial]" to combo box label when grp.truncated == true       |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: End-to-End Signal

```mermaid
flowchart TD
    PAGE["fetchTvdbEpMap() loop<br/>(page = 0 .. kMaxTvdbPages-1)"] --> NEXT{"tvdbHasNextPage(root)?"}
    NEXT -->|No| OK["outTruncated = false"]
    NEXT -->|"Yes on last page"| TRUNC["outTruncated = true"]
    OK & TRUNC --> GRP["group.truncated = baseTruncated || altTruncated"]
    GRP --> UI["EpisodeOrderDialog<br/>adds ' [partial]' badge"]
```

---

## 3. Detailed Component Design

1. **[EpisodeOrdering.h](../libs/MediaCore/EpisodeOrdering.h):**
   - Add `bool truncated{false};` to `tfm::media::EpisodeGroup` (additive, backward-compatible default).
2. **[TvdbScraper.cpp](../libs/ScraperCore/TvdbScraper.cpp):**
   - Add `bool& outTruncated` parameter to anonymous-namespace `fetchTvdbEpMap()`.
   - Initialize `outTruncated = false;`.
   - When `tvdbHasNextPage(root)` is `true` and `(page + 1U) == kMaxTvdbPages`, set `outTruncated = true;`.
   - In `TvdbScraper::fetchEpisodeGroups()`, set `group.truncated = baseTruncated || altTruncated;`.
3. **[EpisodeOrderDialog.cpp](../apps/gui-qt/EpisodeOrderDialog.cpp):**
   - Append `grp.truncated ? QStringLiteral(" [partial]") : QString{}` to each remote group combo label.
4. **Tests (`tests/ScraperCoreTests/TestProviders.cpp`):**
   - Mock TVDb responding with `links.next = "page=..."` for all `20` pages on `default` (or `dvd`) and assert `group.truncated == true`.
   - Mock TVDb ending pagination on page 2 (`links.next = null`) and assert `group.truncated == false`.

---

## 4. Safety & Compliance Invariants

- **Zero Qt in `MediaCore` and `ScraperCore`.**
- **Bounded pagination preserved:** `kMaxTvdbPages = 20U` stays enforced to prevent runaway HTTP loops.
- **Backward compatibility:** Default `EpisodeGroup::truncated = false`; zero signature changes to `IMetadataScraper::fetchEpisodeGroups()`.
- **Strict `<cstdint>`/`<cstddef>` IWYU** and function names `< 30` chars.

---

## 5. Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `EpisodeGroup::truncated`, propagate in `TvdbScraper.cpp`, display `[partial]` in `EpisodeOrderDialog.cpp` | `ScraperCore`, `MediaCore`, `GuiQtCore` build with `0` warnings |
| **2** | Add truncation + non-truncated pagination tests in `TestProviders.cpp` | `TestScraperCore` passes `100%` |
| **3** | Run static checks (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_relative_paths.py --strict`) | `0` errors, `0` warnings |
| **4** | Mark P2 item done in [codebase_architecture_review.md](codebase_architecture_review.md) | `verify_relative_paths.py --strict` passes |
