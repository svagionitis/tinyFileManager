# Implementation Plan: Runtime in Seconds & `hh:mm:ss` Display

## 1. Does This Make Sense?

**Yes**, with one strict boundary rule:

- **Internal storage in seconds (`std::uint32_t`)**: Fixes short clips (`asl_gestures/` 1.5–3.7 s, trailers, samples) that currently truncate to `std::nullopt` under `(durationMs + 30000) / 60000`. It also aligns `Movie` with `Song::durationSec` (`std::uint32_t`), avoids floating-point rounding drift, and safely spans up to `136+` years (`UINT32_MAX` seconds).
- **UI display as `hh:mm:ss`**: Gives uniform, scannable durations across tables, inspectors, TUI, and exports (e.g., `00:00:02`, `00:00:03`, `01:36:00`, `02:16:00`).
- **External boundary rule (keep minutes on the wire)**: Kodi/Jellyfin/Plex/Emby `<runtime>` NFO XML and all scraper APIs (TMDb, Trakt, MdbList, Mpdb, iTunes, Wikidata) define runtime strictly in **minutes**. Convert at those boundaries (`minutes * 60U` on read, `(seconds + 30U) / 60U` on write) so wire compatibility is never broken.

### Architecture Overview

```
+-----------------------------------------------------------------------+
|  External Boundaries (Minutes)                                        |
|  • NFO XML <runtime> (Kodi/Jellyfin/Plex/Emby)  : min <-> sec         |
|  • Scrapers (TMDb/Trakt/MdbList/Mpdb/iTunes/WD) : min  -> sec         |
|  • MediaFilter criteria (minRuntime/maxRuntime) : min <-> sec         |
+---------------------------------+-------------------------------------+
                                  │
                                  ▼
+-----------------------------------------------------------------------+
|  Tier 1 Core (Seconds)                                                |
|  • MediaValueObjects: RuntimeSeconds (std::uint32_t, [0, 3600000])    |
|  • MediaValueObjects: formatHms(std::uint32_t seconds, buf) noexcept  |
|  • MediaEntities: Movie::runtime (std::optional<RuntimeSeconds>)      |
|  • MediaLibraryIndexer: round durationMs -> seconds (min 1s if > 0)   |
|  • Persistence: SQLite (runtime_sec column), TFMSNAP1 u32 seconds       |
+---------------------------------+-------------------------------------+
                                  │
                                  ▼
+-----------------------------------------------------------------------+
|  Tier 2 & Tier 3 Presentation (hh:mm:ss)                              |
|  • MovieTableModel: DisplayRole -> "hh:mm:ss", sort role -> uint32    |
|  • MediaInspectorBuilder, MediaInfoFormatter, CatalogExporter, TUI    |
|  • EntityEditDialog: QSpinBox / HH:MM:SS input bound to seconds       |
+-----------------------------------------------------------------------+
```

```mermaid
flowchart LR
    subgraph Ext["External Boundaries (Minutes)"]
        NFO["NFO XML &lt;runtime&gt;"]
        SCR["Scrapers (TMDb/Trakt/...)"]
    end

    subgraph Core["Tier 1 Core (Seconds)"]
        PRB["BuiltinMediaProbe (durationMs)"]
        IDX["MediaLibraryIndexer (round to sec)"]
        VO["RuntimeSeconds + formatHms()"]
        DB["SQLite + TFMSNAP1"]
    end

    subgraph UI["Tier 2 / Tier 3 UI (hh:mm:ss)"]
        QT["MovieTableModel / EntityEditDialog"]
        INSP["MediaInspectorBuilder / TUI / Export"]
    end

    PRB --> IDX --> VO
    NFO <-->|"min * 60 / round(/60)"| VO
    SCR -->|"min * 60"| VO
    VO <--> DB
    VO --> QT
    VO --> INSP
```

---

## 2. Key Design Decision: Additive vs. Replacement

| Approach | Pros | Cons |
| :--- | :--- | :--- |
| **A. Replace `Movie::runtime` (`RuntimeMinutes`) with `RuntimeSeconds` (Recommended)** | Single source of truth; impossible for `runtime` and `durationSec` to diverge; matches `Song::durationSec`. | Touches ~20 call sites across `libs/`, `apps/`, `tests/`. |
| **B. Keep `Movie::runtime` + add `durationSec`** | Smaller diff on scrapers/NFO. | Two fields representing the same concept; stale-sync bugs on edit/merge. |

This plan uses **Approach A** (`RuntimeSeconds` as the single source of truth), with minute conversion strictly at NFO, scraper, and filter-query boundaries.

> **Open decision:** For `EntityEditDialog`, prefer editing runtime as a `QSpinBox` in **seconds** (simplest), a `QTimeEdit` (`HH:mm:ss`), or keeping **minutes** in the dialog.

---

## 3. Phased Implementation Plan

### Phase 1 — Core Value Object & Formatter (`libs/MediaCore`)
- **Step 1.1:** Add `RuntimeSeconds` in `libs/MediaCore/MediaValueObjects.{h,cpp}`:
  - Backed by `std::uint32_t`, bounded `[0, 3600000]` (1000 hours max; rejects overflow).
  - `[[nodiscard]] static std::optional<RuntimeSeconds> create(std::uint32_t seconds) noexcept;`
  - `[[nodiscard]] static std::optional<RuntimeSeconds> fromMinutes(std::uint16_t minutes) noexcept;` (explicit `static_cast<std::uint32_t>(minutes) * 60U`).
  - `[[nodiscard]] constexpr std::uint32_t value() const noexcept;`
  - `[[nodiscard]] constexpr std::uint16_t toMinutes() const noexcept;` (`static_cast<std::uint16_t>((seconds_ + 30U) / 60U)`).
- **Step 1.2:** Add a zero-heap, `noexcept` helper `formatDurationHms(std::uint32_t seconds, char* outBuf, std::size_t bufSize) noexcept` (plus a thin `std::string formatHms(std::uint32_t seconds)` wrapper for formatters):
  - Always emits `hh:mm:ss` (e.g., `2` -> `"00:00:02"`, `65` -> `"00:01:05"`, `5760` -> `"01:36:00"`, `360000` -> `"100:00:00"`).
  - Pure integer arithmetic, zero heap allocation in the buffer overload (`CERT ERR55-CPP`), explicit `static_cast` (`INT31-C`).
- **Step 1.3:** Update `Movie::runtime` in `libs/MediaCore/MediaEntities.h` from `std::optional<RuntimeMinutes>` to `std::optional<RuntimeSeconds>`.
- **Verify:** `TestMediaCore --gtest_filter="*MediaValueObjects*"` — covers `0`, `1`, `2`, `59`, `60`, `3599`, `3600`, `>= 100h`, `fromMinutes()` overflow, `toMinutes()` rounding, and zero-heap `formatDurationHms`.

### Phase 2 — Indexer Backfill (`libs/MediaCore/MediaLibraryIndexer.cpp`)
- **Step 2.1:** Update `backfillMovieRuntimes()` (lines 161–176):
  - Compute `secs = (mf.tech.durationMs + 500U) / 1000U`.
  - If `mf.tech.durationMs > 0U && secs == 0U`, clamp `secs = 1U` so sub-500 ms clips still record a non-zero duration.
  - Set `movie.runtime = RuntimeSeconds::create(static_cast<std::uint32_t>(secs))` when `secs <= 3600000U`.
- **Step 2.2:** Keep `backfillSongDurations()` consistent (optional: clamp sub-500 ms to 1 s if desired, otherwise leave untouched to keep diff minimal).
- **Verify:** Index `asl_gestures/` (or a synthetic 2.6 s MKV fixture): `again.mkv` -> `3 s` (`00:00:03`), `eat.mkv` -> `2 s` (`00:00:02`), `book.mkv` -> `4 s` (`00:00:04`).

### Phase 3 — Persistence & Schema Sync (`libs/MediaCore` + `docs/protocols/`)
- **Step 3.1 (SQLite):** In `SqliteCatalogStore.{h,cpp}`, `SqliteCatalogStoreMedia.cpp`, and `SqliteCatalogStoreScan.cpp`:
  - Replace the `movies.runtime` column directly with `runtime_sec INTEGER NOT NULL DEFAULT 0` (no migration needed during early development).
  - Bind/read `runtime_sec` directly as `std::uint32_t` seconds.
- **Step 3.2 (Binary Snapshot `TFMSNAP1`):** In `CatalogSnapshotCodec.cpp` (lines 439, 631):
  - Write/read `u32` seconds directly (no legacy v1 minute fallback needed if early dev; otherwise bump snapshot version).
- **Step 3.3 (Docs):** Update `docs/protocols/nfo_schema.md` (note internal seconds conversion for `<runtime>` minutes) and snapshot/SQLite schema docs under `docs/protocols/` if present.
- **Verify:** `TestCatalogSnapshot` (new round-trip) and `TestAppConfigAndSqliteScan` (persist/reopen `runtime_sec`).

### Phase 4 — External Boundaries: NFO, Scrapers, Duplicate Finder, Filter
- **Step 4.1 (NFO XML):** In `libs/MediaCore/NfoCodec.cpp` (lines 141–144, 337–338):
  - Read: `RuntimeSeconds::fromMinutes(static_cast<std::uint16_t>(rt))`.
  - Write: `std::to_string(movie.runtime->toMinutes())` (keeps Kodi XML 100% compliant).
- **Step 4.2 (Scrapers — 6 providers):** Update to call `RuntimeSeconds::fromMinutes(...)`:
  - `libs/ScraperCore/ItunesScraper.cpp` (line 159)
  - `libs/ScraperCore/MdbListScraper.cpp` (line 223)
  - `libs/ScraperCore/MpdbScraper.cpp` (line 137)
  - `libs/ScraperCore/TmdbScraper.cpp` (line 186)
  - `libs/ScraperCore/TraktScraper.cpp` (line 154)
  - `libs/ScraperCore/WikidataScraper.cpp` (line 463)
- **Step 4.3 (MetadataMerge):** In `libs/ScraperCore/MetadataMerge.cpp` (lines 487–488), format diff preview strings with `formatHms(...)` instead of `" min"`.
- **Step 4.4 (MediaDuplicateFinder):** In `libs/MediaCore/MediaDuplicateFinder.cpp` (lines 388–390), compute `static_cast<std::uint64_t>(movie.runtime->value()) * 1000ULL` (now exact to the second instead of `* 60000ULL`).
- **Step 4.5 (MediaFilter):** In `libs/MediaCore/MediaFilter.cpp` (lines 598–601), keep `minRuntime`/`maxRuntime` filter DSL in minutes by converting `movie.runtime->toMinutes()` (avoids breaking saved filter presets and queries like `runtime>=90`).
- **Verify:** Full `TestScraperCore` + `TestNfoCodec` + `TestMediaFilter` + `TestMediaDuplicateFinder`.

### Phase 5 — Presentation Layer (`hh:mm:ss`)
- **Step 5.1 (`libs/MediaCore/MediaInspectorBuilder.cpp`, lines 277–283):** Replace `"<N> min"` with `formatHms(movie.runtime->value())`.
- **Step 5.2 (`libs/MediaCore/MediaInfoFormatter.cpp`, lines 336–337):** Replace `"Runtime: <N> min"` with `"Runtime: " + formatHms(...)`.
- **Step 5.3 (`libs/MediaCore/CatalogExporter.cpp`, lines 455–456):** Replace `"<N> min"` with `formatHms(...)`.
- **Step 5.4 (`apps/tui/TuiApp.cpp`, lines 386–387):** Replace `" | <N> min"` with `" | " + formatHms(...)`.
- **Step 5.5 (`libs/FileManagerQt/MovieTableModel.cpp`, lines 88–89):**
  - Return `QString` formatted as `hh:mm:ss` for `Qt::DisplayRole` (tabular font already supported by `ThemePalette`).
  - Keep numeric `seconds` for sorting (e.g., via `SortRole` or `UserRole`) so column sorting remains numerical, not lexicographical (matters for `>= 100:00:00`).
- **Step 5.6 (`apps/gui-qt/EntityEditDialog.{h,cpp}`, lines 144, 271–272, 323, 727–728):** Update runtime editor to seconds (`QSpinBox` or `QTimeEdit` per user decision).
- **Verify:** `TestMediaInfoFormatter`, `TestMediaInspectorBuilder`, `TestFileManagerQt`, and `TestCliTui`.

### Phase 6 — Full Regression & Compliance Gate
- **Step 6.1:** Update existing unit tests asserting raw minute counts (e.g., `136U` -> `136U * 60U` or `fromMinutes(136U)`), and add new tests for sub-minute videos (`2 s`, `3 s`, `0 s`).
- **Step 6.2:** Confirm zero compiler warnings under `-Wall -Wextra -pedantic -Werror`.
- **Step 6.3:** Run full `ctest --test-dir build --output-on-failure` (all 447+ tests passing).
- **Step 6.4:** Run repository compliance scripts (`verify_iwyu_cstdint.py`, `verify_type_conversions.py`, `verify_function_lengths.py`, `verify_relative_paths.py`).

---

## 4. Risks & Mitigations

| Risk | Mitigation |
| :--- | :--- |
| Breaking Kodi NFO or scraper contracts | Convert strictly at `NfoCodec` and scraper boundaries; external `<runtime>` stays in minutes. |
| Breaking saved `MediaFilter` queries | Evaluate `minRuntime`/`maxRuntime` in minutes via `toMinutes()`. |
| `>= 100` hour durations mis-sorting | Sort by numeric `uint32_t` seconds, display as `hh:mm:ss`. |
