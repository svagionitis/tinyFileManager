# Implementation Plan: SQLite `field_provenance` Persistence (*Implemented*)

> Parent roadmap: [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md) (Section 2.8) | Related: [scraper_diagnostics_provenance_plan.md](scraper_diagnostics_provenance_plan.md) | Schema spec: [catalog_schema.md](protocols/catalog_schema.md)

Detailed plan for persisting per-field scraper attribution, timestamps, and manual-edit locks (`tfm::media::FieldProvenanceMap`) in `data/catalog.sqlite` via `CREATE TABLE IF NOT EXISTS field_provenance` in base schema initialization (no DB migration required) across `ICatalogStore`, `MemoryCatalogStore`, and `SqliteCatalogStore`.

---

## 1. Current State & Exact Gap

| Component | Current State | Gap |
| :--- | :--- | :--- |
| [FieldProvenance.h](../libs/MediaCore/FieldProvenance.h) / `.cpp` | Defines `FieldOrigin` (`providerId`, `updatedAtMs`, `isManualEdit`), `FieldProvenanceMap`, `markFieldManual()`, `clearFieldManual()`, `isFieldFresh()`, `serializeProvenance()`, and `parseProvenance()` (`<= 64` entries, `<= 32 KiB`). | Pure in-memory; lost on restart. |
| [ICatalogStore.h](../libs/MediaCore/ICatalogStore.h) | Stores `Movie`, `MovieSet`, `TvShow`, `Episode`, `Artist`, `Album`, `Song`, `scanned_files`, `source_snapshots` (Schema **v5**). | No table or methods for persisting `FieldProvenanceMap`. |
| `MetadataMerge::computeStaleMask()`, `mergeMovieProv()`, `diffMovieProv()` | Operate on a caller-supplied `FieldProvenanceMap`. | Cannot survive restarts to protect manual edits or run cross-session stale-field refreshes. |
| [catalog_schema.md](protocols/catalog_schema.md) | Documents current catalog tables. | Add `field_provenance` and `idx_field_prov_stale` in the same implementation change. |

---

## 2. Design Choice: Normalized Table vs. JSON Column

Use a **dedicated normalized `field_provenance` table** (not a JSON column added to `movies`/`tv_shows`/`songs`):

- Works uniformly across **all** media kinds (`Movie`, `TvShow`, `Episode`, `Artist`, `Album`, `Song`) with one schema.
- Avoids altering existing `movies`, `tv_shows`, `episodes`, `songs` table layouts or breaking `TFMSNAP1` binary snapshot compatibility.
- Supports targeted SQL queries (e.g., find all manually locked fields or stale fields older than `cutoffMs` across the library without deserializing every row).
- Keeps NFO XML exports completely free of provenance comments (Kodi/Jellyfin/Emby/Plex compatible).

---

## 3. SQLite Table (`data/catalog.sqlite`)

Create the table directly during `SqliteCatalogStore` schema initialization (no version migration needed in early development):

```sql
CREATE TABLE IF NOT EXISTS field_provenance (
    media_kind     INTEGER NOT NULL,             -- ProvenanceTarget enum value
    entity_id      INTEGER NOT NULL,             -- Movie/TvShow/Episode/Artist/Album/Song MediaId
    field_key      TEXT NOT NULL,                -- Canonical field slug (e.g. "plot", "ratings")
    provider_id    TEXT NOT NULL,                -- Provider slug (e.g. "tmdb") or "manual"
    updated_at_ms  INTEGER NOT NULL,             -- UTC epoch milliseconds
    is_manual_edit INTEGER NOT NULL CHECK (is_manual_edit IN (0, 1)),
    PRIMARY KEY (media_kind, entity_id, field_key)
);

CREATE INDEX IF NOT EXISTS idx_field_prov_stale
    ON field_provenance (is_manual_edit, updated_at_ms);
```

- Delete orphaned provenance rows when an entity is removed (`removeMovie()`, `removeTvShow()`, `removeSong()`, etc.) inside the same transaction.

---

## 4. Target Architecture

### ASCII Diagram: Provenance Persistence Flow

```
+-------------------------------------------------------------------------------+
|               Tier 2/3 (cli / tui / gui-qt / scraper-imgui)                   |
|  • Manual edit  -> markFieldManual()  -> saveProvenance(kind, id, prov)       |
|  • Scrape merge -> mergeMovieProv()   -> saveProvenance(kind, id, prov)       |
|  • Stale refresh-> loadProvenance()   -> computeStaleMask() -> re-scrape      |
|  • Diff preview -> loadProvenance()   -> diffMovieProv()                      |
+-------------------------------------------------------------------------------+
                                       │
                                       ▼
+-------------------------------------------------------------------------------+
|                    ICatalogStore (libs/MediaCore, Zero Qt)                    |
|  • loadProvenance(kind, entityId, outProv) -> CatalogError                    |
|  • saveProvenance(kind, entityId, prov)    -> CatalogError (atomic replace)   |
|  • clearProvenance(kind, entityId)         -> CatalogError                    |
|                                                                               |
|        ┌────────────────────────────┴────────────────────────────┐            |
|        ▼                                                         ▼            |
|  [MemoryCatalogStore]                                   [SqliteCatalogStore]  |
|  • std::map<(kind, id), FieldProvenanceMap>             • field_provenance    |
|  • Same bounds & validation                             • Schema v6 WAL       |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Lifecycle & Manual-Edit Lock Protection

```mermaid
flowchart TD
    LOAD["Load entity + loadProvenance(kind, id)"] --> ACT{"User or Batch Action"}
    ACT -->|Manual Edit| MARK["markFieldManual(prov, key, nowMs)"]
    MARK --> SAVE["saveProvenance(kind, id, prov)"]
    ACT -->|Stale Refresh| STALE["computeStaleMask(prov, nowMs, maxAgeMs)<br/>(skips isManualEdit == true)"]
    STALE --> SCRAPE["Scrape only stale unlocked fields"]
    SCRAPE --> MERGE["mergeMovieProv(cur, scraped, prov, provider, nowMs)"]
    MERGE --> SAVE
    ACT -->|Delete Entity| DEL["removeMovie(id) / removeTvShow(id)<br/>Deletes field_provenance in same TX"]
    SAVE --> DB["catalog.sqlite (field_provenance)"]
    DEL --> DB
```

---

## 5. API Additions (`libs/MediaCore/`)

### Additive `ICatalogStore` Methods

Use **default virtual implementations** returning `CatalogError::NotSupported`? No — follow the repository pattern where both `MemoryCatalogStore` and `SqliteCatalogStore` implement every `ICatalogStore` method cleanly (if external mocks exist, audit them first during implementation).

```cpp
/// @enum ProvenanceTarget
/// @brief Entity table discriminator for field_provenance rows.
enum class ProvenanceTarget : std::uint8_t {
    Movie = 0U,
    TvShow = 1U,
    Episode = 2U,
    Artist = 3U,
    Album = 4U,
    Song = 5U
};

/// @brief Load persisted per-field provenance map for an entity (empty map if none).
[[nodiscard]] virtual CatalogError loadProvenance(ProvenanceTarget target,
                                                  MediaId entityId,
                                                  FieldProvenanceMap& outProv) = 0;

/// @brief Atomically replace persisted provenance for an entity (enforces entry bounds).
[[nodiscard]] virtual CatalogError saveProvenance(ProvenanceTarget target,
                                                  MediaId entityId,
                                                  const FieldProvenanceMap& prov) = 0;

/// @brief Remove all provenance rows for an entity.
[[nodiscard]] virtual CatalogError clearProvenance(ProvenanceTarget target,
                                                   MediaId entityId) = 0;
```

### Bounds & Safety Invariants

1. **Entry & field limits:** Reuse `kMaxProvenanceEntries` (`64U`) from [FieldProvenance.h](../libs/MediaCore/FieldProvenance.h); reject empty `field_key`, keys `> 64` bytes, `provider_id > 64` bytes, or NUL bytes in either column.
2. **Parameterized SQL only:** Every `SELECT`, `INSERT OR REPLACE`, and `DELETE` uses `sqlite3_bind_*` — zero string interpolation.
3. **Atomic replacement:** `saveProvenance()` runs `DELETE` + bounded `INSERT` loop inside `BEGIN IMMEDIATE ... COMMIT`, rolling back on any bind/step failure so partial provenance maps are never persisted.
4. **Cascade cleanup:** Entity deletion paths (`removeMovie`, `removeTvShow`, `removeSong`, etc.) remove matching `field_provenance` rows inside the same transaction.
5. **Valid `entityId` guard:** Reject `entityId == 0` with `CatalogError::InvalidArgument`.
6. **Zero NFO side effects:** Provenance remains strictly in SQLite; NFO XML files stay clean.

---

## 6. Tier 2/3 Integration

| Layer | Integration |
| :--- | :--- |
| **`FileManagerController`** (`libs/FileManagerQt`) | *Implemented:* `loadMovieProvenance()`, `saveMovieProvenance()`, and automatic persistence on `refreshStaleMovieFields()`. |
| **`apps/cli` (`tfm-cli`)** | *Implemented:* `tfm-cli scraper prov show|lock|unlock|clear <kind> <id> [field] [--data-dir <dir>] [--json]` against `<dataDir>/catalog.sqlite`. |
| **`apps/gui-qt` (`tfm-gui`)** | Optional provenance inspector tooltip/column in `EntityEditDialog` & `ScrapeMatchDialog` showing provider, age, and manual-lock toggle (`markFieldManual` / `clearFieldManual`). |
| **`apps/tui` & `apps/scraper-imgui`** | Reuse the same `ICatalogStore` methods when connected to a workspace catalog. |

---

## 7. Verifiable Implementation Steps

Each step follows `Step -> verify: [check]`:

1. **Audit `ICatalogStore` subclasses & update spec:**
   - Grep all subclasses of `ICatalogStore` across `libs/`, `apps/`, and `tests/`.
   - Update [catalog_schema.md](protocols/catalog_schema.md) to document `field_provenance` and `idx_field_prov_stale` in the same change.
   - Verify: all subclasses identified; `verify_relative_paths.py --strict` passes.
2. **Add `ProvenanceTarget` + `ICatalogStore` methods + `MemoryCatalogStore` implementation:**
   - Enforce `kMaxProvenanceEntries`, non-zero `entityId`, and key/provider length/NUL guards.
   - Verify: unit tests in `tests/MediaCoreTests/` confirm round-trip, replacement, clear, and cascade delete in `MemoryCatalogStore`.
3. **Add `field_provenance` table & SQLite methods (`SqliteCatalogStore*.{h,cpp}`):**
   - Add `CREATE TABLE IF NOT EXISTS field_provenance` and `idx_field_prov_stale` to base schema initialization (no migration).
   - Implement `loadProvenance()`, `saveProvenance()`, `clearProvenance()`, and orphan cleanup on entity removal.
   - Verify: tests confirm reopen round-trips `isManualEdit` and timestamps, rollback on oversized/invalid map leaves prior rows intact, SQL injection strings in keys/providers behave literally, and deleting a movie clears its provenance.
4. **Wire into `FileManagerController` / CLI refresh flows:**
   - Persist manual-edit locks and winning provider origins across restarts.
   - Verify: end-to-end test confirms manual edit survives reopen and `computeStaleMask()` skips the locked field while updating expired unlocked fields.
5. **Full compliance & regression gate:**
   - Verify: full `ctest --test-dir build --output-on-failure`, `./scripts/ci_sanitize_runner.sh asan ubsan tsan`, `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.

---

## 8. Edge-Case & Regression Test Matrix

| Area | Case | Expected Result |
| :--- | :--- | :--- |
| **Table init** | Fresh DB and reopen existing DB | `field_provenance` created idempotently with `CREATE TABLE IF NOT EXISTS`; existing provenance untouched |
| **Round-trip** | Save `plot` (manual, t=100) + `ratings` (tmdb, t=200), reopen | Exact match of `providerId`, `updatedAtMs`, `isManualEdit` |
| **Atomic replace** | Save valid map, then attempt save with `65` entries (`> 64`) | Rejected (`InvalidArgument`); prior valid rows intact |
| **Entity delete** | `removeMovie(id)` / `removeTvShow(id)` / `removeSong(id)` | Associated `field_provenance` rows deleted in same TX |
| **Kind isolation** | Save provenance for `(Movie, 42)` and `(TvShow, 42)` | Independent; clearing Movie 42 leaves TvShow 42 intact |
| **Invalid inputs** | `entityId == 0`, empty key, key with `\0`, `providerId > 64` | Rejected cleanly without DB mutation |
| **SQL injection** | `field_key = "plot'; DROP TABLE field_provenance; --"` | Stored/retrieved literally via bound parameters |
| **Stale refresh** | Reopen DB, run `computeStaleMask()` after `maxAgeMs` | Manual-edit field skipped; unlocked expired field flagged |

---

## 9. Out of Scope / Deferred

- **NFO XML provenance comments:** Intentionally excluded to preserve Kodi/Jellyfin/Emby/Plex parser compatibility.
- **Full provenance audit history (multi-version log):** Stores only the latest origin per `(media_kind, entity_id, field_key)`.
- **`TFMSNAP1` binary snapshot changes:** Not required since provenance lives in its own relational table.
