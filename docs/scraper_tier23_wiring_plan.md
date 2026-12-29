# Implementation Plan: Tier 2/3 Wiring of Quality & Provenance APIs (*Implemented*)

> Parent roadmap: [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md) | Related: [scraper_diagnostics_provenance_plan.md](scraper_diagnostics_provenance_plan.md) | [scraper_matching_quality_plan.md](scraper_matching_quality_plan.md) | [scraper_settings_plan.md](scraper_settings_plan.md)

Focused implementation plan for **Section 2.6 ("Tier 2/3 Wiring of Quality & Provenance APIs")** of [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md). All underlying Tier 1 APIs are already implemented and tested; this plan wires them cleanly into `libs/FileManagerQt`, `apps/cli`, `apps/tui`, and `apps/gui-qt`.

---

## 1. Current State & Exact Call Sites

| Feature (Tier 1 Ready) | Existing Call Sites | Gap |
| :--- | :--- | :--- |
| **`MatchPinStore` + `ScrapeMatchSession::search(..., &pinStore)`** | [FileManagerControllerScrape.cpp](../libs/FileManagerQt/FileManagerControllerScrape.cpp) (`L64, L320, L408, L437, L466`), [TuiApp.cpp](../apps/tui/TuiApp.cpp) (`L528, L549`), [CliAppScrape.cpp](../apps/cli/CliAppScrape.cpp), [ScrapeMatchDialog.h](../apps/gui-qt/ScrapeMatchDialog.h) | All callers omit `pinStore` (`nullptr`). No CLI/TUI/GUI actions exist to pin an external ID, unpin, or reject a bad candidate. |
| **`SubtitleDownloader::saveSidecar(..., EncodingPolicy::NormalizeToUtf8, hint, out)`** | [FileManagerControllerMedia.cpp](../libs/FileManagerQt/FileManagerControllerMedia.cpp) (`L567, L628`), [TuiActions.cpp](../apps/tui/TuiActions.cpp) (`L354`), [CliAppMedia.cpp](../apps/cli/CliAppMedia.cpp) (`L426`) | All 4 call sites invoke the legacy raw UTF-8 overload; legacy CP1253/CP1252/UTF-16 subtitles are not normalized on save. |
| **`SubtitleMatchContext` + `ArtworkQualityPolicy`** | `MediaEntities.h` already stores `tech.frameRateFps` (`double`, `0.0` if unknown); `SubtitleDownloader::rankCandidates(subs, ctx)` and `ArtworkDownloader::filterArtwork()` / `rankArtwork(cands, lang, policy)` exist in Tier 1 | Neither subtitle ranking nor artwork pickers pass `videoFps` / filename context or apply resolution/aspect-ratio thresholds. |
| **`computeStaleMask()` + `FieldProvenanceMap` + `mergeMovieProv()`** | [FileManagerControllerScrape.cpp](../libs/FileManagerQt/FileManagerControllerScrape.cpp) (`L488, L527`), [TuiApp.cpp](../apps/tui/TuiApp.cpp) (`L666, L675`) | Merge call sites call `MetadataMerge::mergeMovie()` / `mergeTvShow()` directly; no age-based stale-field refresh flow protects manual edits. |

---

## 2. Target Architecture

### ASCII Diagram: Tier 2/3 Wiring Topology

```
+-------------------------------------------------------------------------------+
|               SECTION 2.6 TIER 2/3 WIRING (EXISTING TIER 1 APIS)              |
|                                                                               |
|  [Tier 3: Clients]                                                            |
|    apps/cli (tfm-cli)          apps/tui (tfm-tui)       apps/gui-qt (tfm-gui) |
|      • scraper pin|unpin|      • TuiActions pin/reject  • ScrapeMatchDialog   |
|        reject|pins             • NormalizeToUtf8 save     Pin / Reject btns   |
|      • subs --encoding <enc>   • FPS + artwork policy   • Artwork filter bar  |
|      • refresh --max-age-days                           • Stale refresh btn   |
|              │                         │                         │            |
|              │                         │                         ▼            |
|              │                         │          [Tier 2: FileManagerQt]     |
|              │                         │            • matchPinStore path      |
|              │                         │            • pin/unpin/reject slots  |
|              │                         │            • NormalizeToUtf8 saves   |
|              │                         │            • videoFps -> MatchCtx    |
|              │                         │            • stale refresh helper    |
|              └─────────────────────────┴─────────────────────────┘            |
|                                        │                                      |
|                                        ▼                                      |
|  [Tier 1: ScraperCore / MediaCore (ALREADY IMPLEMENTED)]                      |
|    MatchPinStore | SubtitleEncoding | SubtitleMatchContext |                  |
|    ArtworkQualityPolicy | FieldProvenance | computeStaleMask | mergeMovieProv |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Cross-Tier Data Flow

```mermaid
flowchart TD
    subgraph Tier3["Tier 3: Applications"]
        CLI["apps/cli<br/>scraper pin/unpin/reject/pins<br/>subs --encoding<br/>refresh --max-age-days"]
        TUI["apps/tui<br/>TuiActions pin/reject<br/>NormalizeToUtf8 save<br/>FPS context"]
        GUI["apps/gui-qt<br/>ScrapeMatchDialog Pin/Reject<br/>ArtworkQualityPolicy filters<br/>Stale refresh action"]
    end

    subgraph Tier2["Tier 2: FileManagerQt"]
        CTRL["FileManagerController<br/>MatchPinStore lifecycle<br/>NormalizeToUtf8 saveSidecar<br/>computeStaleMask refresh"]
    end

    subgraph Tier1["Tier 1: ScraperCore &amp; MediaCore (Ready)"]
        PIN["MatchPinStore<br/>match_pins.json"]
        ENC["SubtitleEncoding<br/>EncodingPolicy::NormalizeToUtf8"]
        RNK["SubtitleMatchContext &amp;<br/>ArtworkQualityPolicy"]
        PRV["FieldProvenance &amp;<br/>computeStaleMask()"]
    end

    GUI --> CTRL
    CTRL --> PIN & ENC & RNK & PRV
    CLI --> PIN & ENC & RNK & PRV
    TUI --> PIN & ENC & RNK & PRV
```

---

## 3. Detailed Wiring Design

### 3.1 Part A: Subtitle Encoding Normalization Everywhere (Smallest, Immediate Payoff)

Switch all 4 existing `SubtitleDownloader::saveSidecar()` call sites to the 9-argument `EncodingPolicy::NormalizeToUtf8` overload:

1. [FileManagerControllerMedia.cpp](../libs/FileManagerQt/FileManagerControllerMedia.cpp) (`L567`, `L628`): pass `EncodingPolicy::NormalizeToUtf8, SubtitleEncoding::Auto`.
2. [TuiActions.cpp](../apps/tui/TuiActions.cpp) (`L354`): pass `EncodingPolicy::NormalizeToUtf8, SubtitleEncoding::Auto`.
3. [CliAppMedia.cpp](../apps/cli/CliAppMedia.cpp) (`L426`): pass `EncodingPolicy::NormalizeToUtf8, parseEncodingFlag(req.subEncoding)` (default `Auto`). Add optional `--encoding <auto|utf8|utf16le|utf16be|cp1253|cp1252|latin1>` flag in [CliParser.cpp](../apps/cli/CliParser.cpp).

**Zero breaking changes:** `Auto` passes clean UTF-8 through untouched (only normalizes CRLF -> LF / strips BOM) and auto-transcodes legacy CP1253/CP1252/UTF-16 payloads.

---

### 3.2 Part B: `MatchPinStore` in CLI, TUI, and GUI

**Canonical file path:** `<dataDir>/match_pins.json` (using the same `--data-dir` / platform app-data directory as `ScraperConfigStore`).

1. **CLI ([CliAppScrape.cpp](../apps/cli/CliAppScrape.cpp) & [CliParser.cpp](../apps/cli/CliParser.cpp)):**
   - Extend `tfm-cli scraper` with:
     - `tfm-cli scraper pin <kind> <title> <provider> <extId> [--year <Y>] [--data-dir <dir>]`
     - `tfm-cli scraper unpin <kind> <title> [--year <Y>] [--data-dir <dir>]`
     - `tfm-cli scraper reject <kind> <title> <provider> <extId> [--year <Y>] [--data-dir <dir>]`
     - `tfm-cli scraper pins [--json] [--data-dir <dir>]` (read-only count/status summary)
   - Validate `<kind>` (`movie|tvshow|episode|artist|album|song`), non-empty `<title>`, and valid `<provider>` / `<extId>`. Return non-zero exit code with clear stderr message on invalid input or atomic write error.

2. **Tier 2 ([FileManagerController.h](../libs/FileManagerQt/FileManagerController.h) & [FileManagerControllerScrape.cpp](../libs/FileManagerQt/FileManagerControllerScrape.cpp)):**
   - Hold a `tfm::scraper::MatchPinStore matchPinStore_{};` member and `std::string matchPinsPath_{};`.
   - Load best-effort on startup / data-dir change; pass `&matchPinStore_` into `ScrapeMatchSession::search()` calls at `L64`, `L320`, `L408`, `L437`, `L466`.
   - Expose Q_INVOKABLE / public methods:
     - `bool pinScrapeCandidate(ScraperMediaKind kind, const QString& title, int year, const QString& providerId, const QString& externalId);`
     - `bool unpinScrapeMatch(ScraperMediaKind kind, const QString& title, int year);`
     - `bool rejectScrapeCandidate(ScraperMediaKind kind, const QString& title, int year, const QString& providerId, const QString& externalId);`
   - Persist atomically on each mutation and emit a status/error message if `save()` fails.

3. **GUI ([ScrapeMatchDialog.h](../apps/gui-qt/ScrapeMatchDialog.h) & `.cpp`):**
   - Add two compact buttons next to candidate preview: **"Pin Match"** and **"Reject Candidate"**.
   - **"Pin Match"** pins the currently selected candidate and refreshes its score indicator (`1.0`).
   - **"Reject Candidate"** adds it to `MatchPinStore` and removes it from the candidate list immediately (re-selecting next valid row if any).

4. **TUI ([TuiApp.cpp](../apps/tui/TuiApp.cpp) & [TuiActions.h](../apps/tui/TuiActions.h)):**
   - Load `MatchPinStore` from `<dataDir>/match_pins.json` and pass `&matchPinStore_` into `ScrapeMatchSession::search()` (`L528`, `L549`).
   - Add `pinSelectedCandidate()` and `rejectSelectedCandidate()` helpers in `TuiActions` (with deterministic status bar feedback).

---

### 3.3 Part C: Smart Ranking Context (`IMediaProbe` FPS & Artwork Quality Policy)

1. **Subtitle FPS context:**
   - Whenever a video entity or probed `MediaTechInfo` is available (`tech.frameRateFps > 0.0`), populate:
     ```cpp
     tfm::scraper::SubtitleMatchContext matchCtx{};
     matchCtx.videoFileName = videoPath;
     matchCtx.videoFps = static_cast<float>(tech.frameRateFps);
     ```
   - Call `SubtitleDownloader::rankCandidates(candidates, matchCtx)` in:
     - [FileManagerControllerMedia.cpp](../libs/FileManagerQt/FileManagerControllerMedia.cpp) (subtitle search handler)
     - [CliAppMedia.cpp](../apps/cli/CliAppMedia.cpp) (`subs` command)
     - [TuiActions.cpp](../apps/tui/TuiActions.cpp) (subtitle picker)
   - When `tech.frameRateFps <= 0.0`, `matchCtx.videoFps` stays `0.0F` (filename token matching still runs; FPS scoring stays neutral).

2. **Artwork quality filters:**
   - Add optional `ArtworkQualityPolicy` configuration in `ArtworkChooserDialog` (GUI) and `CliAppScrape.cpp` (`artwork` command flags `--min-width`, `--min-height`, `--prefer-textless`).
   - Apply `ArtworkDownloader::filterArtwork(candidates, policy)` followed by `ArtworkDownloader::rankArtwork(candidates, lang, policy)` so tiny thumbnails and wrong-aspect images are filtered/demoted before display or download.

---

### 3.4 Part D: Stale-Field Provenance Refresh (`computeStaleMask()`)

1. **Tier 2 ([FileManagerControllerScrape.cpp](../libs/FileManagerQt/FileManagerControllerScrape.cpp)):**
   - Add `std::int64_t staleMaxAgeDays` parameter to batch/targeted refresh helper `refreshStaleMovieFields(int movieRow, std::int64_t maxAgeDays)`:
     - Computes `maxAgeMs = maxAgeDays * 86'400'000LL` (guarded against overflow).
     - Calls `computeStaleMask(provMap, nowMs, maxAgeMs)` to build a `ScrapeFieldMask` that skips `isManualEdit == true` fields and already-fresh fields.
     - Merges via `MetadataMerge::mergeMovieProv()` stamping the winning provider and `nowMs`.
2. **CLI ([CliAppScrape.cpp](../apps/cli/CliAppScrape.cpp)):**
   - Optional `--max-age-days <N>` flag on movie refresh/scrape paths to invoke the same `computeStaleMask()` + `mergeMovieProv()` flow without clobbering manual edits.

---

## 4. Verifiable Implementation Steps

Each step follows `Step -> verify: [check]`:

1. **Encoding normalization wiring (`FileManagerControllerMedia.cpp`, `TuiActions.cpp`, `CliAppMedia.cpp`, `CliParser.cpp`):**
   - Switch all 4 `saveSidecar()` call sites to `EncodingPolicy::NormalizeToUtf8`.
   - Add `--encoding` CLI flag.
   - Verify: targeted CLI, TUI, and Qt tests pass with a legacy CP1253 Greek subtitle saved as valid UTF-8.

2. **`MatchPinStore` wiring (`CliAppScrape.cpp`, `CliParser.cpp`, `FileManagerControllerScrape.cpp`, `ScrapeMatchDialog.{h,cpp}`, `TuiApp.cpp`, `TuiActions.{h,cpp}`):**
   - Wire CLI `pin|unpin|reject|pins`, Tier 2 `FileManagerController` methods, GUI buttons, and TUI actions.
   - Verify: `TestCliApp`, `TestTuiParity`, and `TestFileManagerQt` cover pin promotion, rejection filtering, invalid args, and atomic persistence failure.

3. **FPS & artwork quality context (`FileManagerControllerMedia.cpp`, `CliAppMedia.cpp`, `TuiActions.cpp`, `ArtworkChooserDialog.{h,cpp}`):**
   - Thread `tech.frameRateFps` into `SubtitleMatchContext` and wire `ArtworkQualityPolicy` filter/rank into artwork flows.
   - Verify: tests confirm FPS-aligned subtitle wins tie and low-res poster is filtered out when `--min-width` / policy is set.

4. **Stale-field provenance refresh (`FileManagerControllerScrape.cpp`, `CliAppScrape.cpp`):**
   - Wire `computeStaleMask()` + `mergeMovieProv()`.
   - Verify: manual-edit field stays untouched while expired non-manual field updates.

5. **Full regression & compliance gate:**
   - Verify: full `ctest --test-dir build --output-on-failure` (100% pass, 0 warnings), `verify_iwyu_cstdint.py --strict`, `verify_relative_paths.py --strict`, and sanitizers on modified Tier 2/3 test suites.

---

## 5. Edge-Case & Regression Test Matrix

| Layer | Case | Expected Result |
| :--- | :--- | :--- |
| **CLI (`subs`)** | CP1253 Greek subtitle saved via `subs` command | Valid UTF-8 sidecar written with LF endings |
| **CLI (`subs`)** | Invalid `--encoding bogus` | Non-zero exit code, clear stderr error |
| **CLI (`scraper`)** | `pin` -> `search` -> `unpin` -> `reject` -> `pins --json` | Round-trip persists in `<dataDir>/match_pins.json`; JSON output clean |
| **CLI (`scraper`)** | `pin` with invalid media kind or empty title | Non-zero exit code, file untouched |
| **TUI** | `saveSubtitle` with CP1252 smart quotes / Euro | Saved sidecar is valid UTF-8 |
| **TUI** | `rejectSelectedCandidate()` / `pinSelectedCandidate()` | Reflected on next search and persisted |
| **GUI (`FileManagerQt`)** | `pinScrapeCandidate()` + `rejectScrapeCandidate()` | Persists atomically; `search` filters rejected and promotes pinned |
| **GUI (`ScrapeMatchDialog`)** | Click Pin / Reject buttons | Updates candidate list and status label without crash |
| **FPS ranking** | `tech.frameRateFps = 23.976` vs `0.0` (unknown) | Aligned FPS wins tie when known; neutral when `0.0` |
| **Artwork filter** | `minWidth = 800` drops `300x450` poster | Only qualifying candidates displayed/downloaded |
| **Stale refresh** | `isManualEdit = true` field past `maxAgeDays` | Preserved untouched; expired non-manual field refreshed |

---

## 6. Out of Scope / Deferred

- **Section 2.7 Net-New Capabilities** (CP1251/CP1250/CJK encodings, deflate ZIP subtitle extraction, scrape diff preview, persistent batch retry queue): tracked separately in [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md).
- **Schema changes to `match_pins.json` or `FieldProvenance`:** reused verbatim from Tier 1.
