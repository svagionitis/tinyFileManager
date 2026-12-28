# Detailed Implementation Plan: Faceted & Missing-Metadata Filtering

> Parent roadmap: [future_features.md](future_features.md) | Probing & badges: [stream_probing_badges_plan.md](stream_probing_badges_plan.md) | UI simplification: [ui_step2_facet_filter_plan.md](ui_step2_facet_filter_plan.md)

## 1. Objective & Architectural Constraints

Provide unified **Faceted & Missing-Metadata Filtering** across `tfm-gui`, `tfm-cli`, and `tfm-tui` so users can filter media libraries by missing NFO, missing artwork, missing subtitles (sidecar or embedded), watched/unwatched state, release year range, video resolution (`4K`/`1440p`/`1080p`/`720p`/`SD`), HDR format, video/audio codec, and duplicate membership—using a single pure C++17 Tier 1 filter engine.

### Non-Negotiable Invariants
- **Single Source of Truth in Tier 1 (`libs/MediaCore`, zero Qt):** All facet evaluation, missing-metadata detection, query-DSL parsing, and facet counting live in `libs/MediaCore/MediaFilter.{h,cpp}` with zero Qt dependencies.
- **Zero-Heap Evaluation Fast Path (CERT ERR55-CPP):** `MediaFilter::matchesSummary()` and `MediaFilter::summarizeMovie()` are `noexcept` and allocate zero heap memory per row so filtering 50,000+ rows in `QSortFilterProxyModel::filterAcceptsRow()` runs without allocations.
- **Explicit Enums Over Booleans:** Use strongly-typed `TriFilter`, `ResolutionFilter`, and `HdrFilter` enums rather than boolean flags.
- **Zero `std::regex` & Locale-Independent ASCII:** Hand-written `std::string_view` tokenizers using `AsciiUtils` (`toLowerAscii`, `equalsIgnoreCase`).
- **Backward Compatibility:** When `MediaFilterCriteria::isDefault()` is true, every row passes identically to current behavior; existing `MainWindow::setFilterText()` continues to work seamlessly alongside facet controls.

---

## 2. System Architecture

### ASCII Diagram: Faceted Filtering Pipeline

```
+-------------------------------------------------------------------------------+
|                   FACETED & MISSING-METADATA FILTERING                        |
|                                                                               |
|  [Filter Inputs]                                                              |
|   • GUI FacetFilterBar (Missing NFO/Art/Subs, Watched, Year Min/Max,          |
|                         Resolution, Codec, HDR, Duplicates Only, Text)        |
|   • CLI `tfm-cli filter` flags OR compact DSL (`missing:nfo res:4k year:2020..`)
|   • TUI `/` filter bar with facet tokens                                      |
|       │                                                                       |
|       ▼  MediaFilterCriteria (TriFilter, ResolutionFilter, HdrFilter, range)  |
|  [Tier 1: MediaFilter (libs/MediaCore, pure C++17, noexcept 0-heap match)]    |
|   • summarizeMovie() / summarizeShow() -> MediaFacetSummary                   |
|     (checks MediaFile::kind Nfo/Artwork/Subtitle + TechInfo::subtitleStreams  |
|      + MediaBadgeFormatter video/audio codec + duplicate-path set)            |
|   • matchesMovie() / matchesShow() -> bool (AND across active facets)         |
|   • computeFacetCounts() -> FacetCounts (missing NFO/Art/Subs, unwatched, 4K) |
|       │                                                                       |
|       ├───────────────────────┬────────────────────────┐                      |
|       ▼                       ▼                        ▼                      |
|  [Tier 2: FileManagerQt]  [tfm-cli]               [tfm-tui]                   |
|  MediaFilterProxyModel    `tfm-cli filter`        `/` DSL facet tokens        |
|  (QSortFilterProxyModel)  (--missing, --res,      + active facet indicator    |
|       │                    --codec, --year-min,                               |
|       ▼                    --duplicates, --json)                              |
|  [Tier 3: tfm-gui]                                                            |
|  FacetFilterBar + MainWindow (Movies & TV Shows views + live match counter)   |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Component Dependencies

```mermaid
flowchart TD
    DSL["CLI Flags / TUI Filter / GUI FacetFilterBar"] --> CRIT["MediaFilterCriteria"]
    CRIT --> ENGINE["MediaFilter (libs/MediaCore, 0-heap noexcept)"]
    BADGE["MediaBadgeFormatter"] --> ENGINE
    DUP["Duplicate Path Set (Exact/Media Dup Finder)"] --> ENGINE
    ENGINE --> PROXY["MediaFilterProxyModel (libs/FileManagerQt)"]
    PROXY --> GUI["MainWindow + FacetFilterBar (apps/gui-qt)"]
    ENGINE --> CLI["CliApp::runFilter (apps/cli)"]
    ENGINE --> TUI["TuiController (apps/tui)"]
```

---

## 3. Data Model & API Design (Tier 1 — `libs/MediaCore/MediaFilter.{h,cpp}`)

### 3.1 Strongly-Typed Facet Enums & Criteria

```cpp
enum class TriFilter : std::uint8_t {
    Any = 0U, ///< Do not filter on this facet.
    OnlyYes,  ///< Require facet to be present / true.
    OnlyNo    ///< Require facet to be missing / false.
};

enum class ResolutionFilter : std::uint8_t {
    Any = 0U,
    Uhd4K,    ///< >= 3800w or >= 2100h (includes 4K/8K).
    Qhd1440p, ///< 1440p tier.
    Fhd1080p, ///< 1080p tier.
    Hd720p,   ///< 720p tier.
    Sd        ///< < 720p (576p, 480p, SD).
};

enum class HdrFilter : std::uint8_t {
    Any = 0U,
    AnyHdr,      ///< Any non-SDR format (HDR10, HDR10+, HLG, DV).
    SdrOnly,     ///< Strictly SDR.
    Hdr10,       ///< HDR10 or HDR10+.
    Hlg,         ///< HLG.
    DolbyVision  ///< Dolby Vision.
};

struct MediaFilterCriteria final {
    std::string textQuery{};
    TriFilter watched{TriFilter::Any};
    TriFilter hasNfo{TriFilter::Any};
    TriFilter hasArtwork{TriFilter::Any};
    TriFilter hasSubtitles{TriFilter::Any};
    TriFilter isDuplicate{TriFilter::Any};
    std::uint16_t minYear{0U}; ///< 0 = unbounded.
    std::uint16_t maxYear{0U}; ///< 0 = unbounded.
    ResolutionFilter resolution{ResolutionFilter::Any};
    HdrFilter hdr{HdrFilter::Any};
    std::string videoCodec{};  ///< Canonical label ("HEVC", "AVC", "AV1", "VP9").
    std::string audioCodec{};  ///< Canonical label ("Atmos", "TrueHD", "EAC3", etc.).

    [[nodiscard]] bool isDefault() const noexcept;
};
```

### 3.2 Facet Summary, Zero-Heap Matching & Query DSL

- `MediaFacetSummary` (computed via `summarizeMovie(movie, isDup)` / `summarizeShow(show, isDup)`):
  - `hasNfo`: any `MediaFile::kind == MediaFileKind::Nfo`.
  - `hasArtwork`: `!movie.artwork.empty()` or any `MediaFile::kind == MediaFileKind::Artwork`.
  - `hasSubtitles`: any `MediaFile::kind == MediaFileKind::Subtitle` **or** any video `MediaFile::tech.subtitleStreams` non-empty.
  - `width`, `height`, `hdrFormat`, `videoCodec`, `audioCodec` from the primary video `MediaFile::tech`.
- `matchesSummary(summary, title, originalTitle, year, watched, criteria) noexcept`:
  - Zero heap allocations (`ZeroHeapGuard` verified).
  - Year range boundary: if `minYear > 0 && maxYear > 0 && minYear > maxYear`, returns `false` cleanly (no wrap/crash). Entities with missing year fail when either `minYear > 0` or `maxYear > 0`.
- `parseQueryExpr(std::string_view expr, MediaFilterCriteria& outCriteria)`:
  - Zero-regex whitespace-delimited parser supporting:
    - `missing:nfo`, `missing:art|artwork`, `missing:sub|subs|subtitles`
    - `has:nfo`, `has:art|artwork`, `has:sub|subs|subtitles`
    - `watched:yes|true|no|false`
    - `dup:yes|no`
    - `year:2020`, `year:2010..2024`, `year:2010..`, `year:..2000`
    - `res:4k|1440p|1080p|720p|sd`
    - `hdr:any|sdr|hdr10|hlg|dv`
    - `codec:hevc|avc|av1|vp9`, `audio:truehd|atmos|eac3|dts|aac|flac`
    - Unrecognized bare tokens append to `textQuery` for substring matching.
- `FacetCounts`: aggregates `{total, missingNfo, missingArtwork, missingSubtitles, unwatched, uhd4k, fhd1080p, duplicates}`.

---

## 4. Step-by-Step Implementation Plan

### Step 1: Implement `MediaFilter` Engine (`libs/MediaCore`) & Unit Tests
- **Files:**
  - `libs/MediaCore/MediaFilter.h` & `libs/MediaCore/MediaFilter.cpp` (registered in `libs/MediaCore/CMakeLists.txt`)
  - `tests/MediaCoreTests/TestMediaFilter.cpp` (registered in `tests/MediaCoreTests/CMakeLists.txt`)
- **Verify:**
  - `ZeroHeapGuard` verifies 0 heap allocations in `summarizeMovie()`, `summarizeShow()`, and `matchesSummary()`.
  - MC/DC tests for every facet (missing NFO/artwork/sidecar-vs-embedded subtitles, watched/unwatched, year min/max/inverted/missing-year, resolution 4K/1440p/1080p/720p/SD, HDR, video/audio codec normalization, duplicate set membership, compound AND combinations).
  - Query DSL parser tests including malformed year ranges, unknown prefixes, and mixed bare text + facet tokens.

### Step 2: Implement `MediaFilterProxyModel` (`libs/FileManagerQt`) & `FacetFilterBar` (`apps/gui-qt`)
- **Files:**
  - `libs/FileManagerQt/MediaFilterProxyModel.h` & `libs/FileManagerQt/MediaFilterProxyModel.cpp` (registered in `libs/FileManagerQt/CMakeLists.txt`)
  - `apps/gui-qt/FacetFilterBar.h` & `apps/gui-qt/FacetFilterBar.cpp` (registered in `apps/gui-qt/CMakeLists.txt`)
  - `apps/gui-qt/MainWindow.h` & `apps/gui-qt/MainWindow.cpp`: replace `movieProxy_` and `tvShowProxy_` with `MediaFilterProxyModel`, add `FacetFilterBar` above the Movies/TV views, connect `criteriaChanged` -> proxy `setCriteria()`, and wire `FileManagerController::duplicatesUpdated` to refresh duplicate paths on the proxy.
- **Verify:**
  - Extend `tests/FileManagerQtTests/TestFileManagerQt.cpp` with offscreen tests verifying `MediaFilterProxyModel` filtering on `MovieTableModel` & `TvShowTableModel` (missing NFO, missing subs, unwatched, 4K+HEVC, year range, duplicate paths, reset to default) and `FacetFilterBar` signal emission & clear button.

### Step 3: CLI (`tfm-cli filter`) & TUI (`/` Facet DSL) Integration
- **Files:**
  - `apps/cli/CliTypes.h`, `apps/cli/CliParser.cpp`, `apps/cli/CliApp.{h,cpp}`:
    - Add `tfm-cli filter <dir> [--type movies|tvshows] [--missing nfo|artwork|subs] [--watched yes|no] [--year-min Y] [--year-max Y] [--res 4k|1440p|1080p|720p|sd] [--codec <c>] [--hdr <h>] [--duplicates] [--query <dsl>] [--probe] [--json]`.
  - `apps/tui/TuiState.cpp`:
    - Support `missing:*` / `watched:*` / `res:*` / `codec:*` / `dup:*` tokens inside the TUI `/` filter text (checking `TuiItem::label`, `detail`, and `badges`), preserving plain substring filtering.
- **Verify:**
  - Extend `tests/CliTuiTests/TestCliParser.cpp` and `tests/CliTuiTests/TestCliApp.cpp` with `filter` flag validation, missing-NFO/resolution/year/codec filtering in text and `--json`, and invalid flag rejection.

### Step 4: Full Verification & Compliance Gate
- **Checks:**
  - Full `RelWithDebInfo` build with `/W4` + `/WX` (zero warnings).
  - Full CTest suite (100% pass, including `TestFileManagerQt`).
  - All 4 static compliance scripts:
    - `verify_iwyu_cstdint.py --strict`
    - `verify_function_lengths.py libs apps tests`
    - `verify_type_conversions.py libs apps tests`
    - `verify_relative_paths.py --strict`
  - Mark **Faceted & Missing-Metadata Filtering** as *Done* in [future_features.md](future_features.md).

---

## 5. Risk & Edge-Case Matrix

| Edge Case | Mitigation | Test Coverage |
| :--- | :--- | :--- |
| Embedded MKV/MP4 subtitles without `.srt` sidecar | `hasSubtitles` checks both `MediaFileKind::Subtitle` and `!tech.subtitleStreams.empty()` | `TestMediaFilter` embedded-vs-sidecar sub test |
| Movie with no release year when `minYear`/`maxYear` set | Returns `false` cleanly instead of matching `0 <= maxYear` | `TestMediaFilter` missing-year boundary test |
| Inverted year range (`minYear > maxYear`) | Returns `false` for all items; DSL rejects malformed numeric bounds | `TestMediaFilter` inverted-range test |
| Raw codec string (`V_MPEGH/ISO/HEVC` vs `hvc1` vs `HEVC`) | Normalize both entity and criteria via `MediaBadgeFormatter::videoCodecLabel()` | `TestMediaFilter` codec-normalization test |
| Duplicate filtering when no duplicate scan has run | Empty `duplicatePaths` set -> `OnlyYes` returns 0 items cleanly | `TestFileManagerQt` duplicate-facet test |
| Per-row heap allocations in `QSortFilterProxyModel` | `matchesSummary()` is `noexcept` zero-heap (`ZeroHeapGuard` verified) | `TestMediaFilter` `ZeroHeapGuard` test |
