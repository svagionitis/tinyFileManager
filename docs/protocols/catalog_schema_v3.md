# SQLite Catalog Schema Specification (v3)

> Used by `libs/MediaCore/SqliteCatalogStore.{h,cpp}` and `libs/MediaCore/MemoryCatalogStore.{h,cpp}`. Changes to persisted SQLite tables, columns, indexes, or BLOB formats must update this specification in the same change.

## 1. Overview & Migration Policy

`SqliteCatalogStore` persists media library entities, full-text search indexes (FTS5), and perceptual/content fingerprint cache records in a single SQLite 3 database with `PRAGMA journal_mode=WAL` and `PRAGMA foreign_keys=ON`.

| Schema Version | Added Tables / Features | Upgrade Path |
| :--- | :--- | :--- |
| **v1** | `schema_migrations`, `data_sources`, `movies`, `movies_fts`, `tv_shows`, `episodes`, `generic_files` | Initial schema |
| **v2** | `artists`, `albums`, `songs`, `songs_fts` | Idempotent `CREATE TABLE IF NOT EXISTS` |
| **v3** | `file_fingerprints`, `idx_fp_source_path` | Idempotent `v2 -> v3` migration; preserves all v1/v2 data |

### ASCII Diagram: Catalog Schema v3 Relationships

```text
+-------------------------------------------------------------------------------+
|                      SQLITE CATALOG SCHEMA (v3, WAL + FK)                     |
|                                                                               |
|  [schema_migrations] (version PK: 1, 2, 3)                                    |
|                                                                               |
|  [data_sources] (id PK, name, root_path, kind)                                |
|       |                                                                       |
|       +---> [movies] + [movies_fts (FTS5)]                                    |
|       +---> [tv_shows] ---> [episodes (ON DELETE CASCADE)]                    |
|       +---> [generic_files]                                                   |
|       +---> [songs] + [songs_fts (FTS5)] <--- [artists], [albums]             |
|       +---> [file_fingerprints]                                               |
|               UNIQUE(source_id, rel_path, fp_kind, algo_version)              |
|               INDEX idx_fp_source_path(source_id, rel_path)                   |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Schema v3 Entity & Cache Layout

```mermaid
erDiagram
    data_sources ||--o{ movies : owns
    data_sources ||--o{ tv_shows : owns
    tv_shows ||--o{ episodes : contains
    data_sources ||--o{ generic_files : owns
    data_sources ||--o{ songs : owns
    artists ||--o{ albums : authors
    albums ||--o{ songs : contains
    data_sources ||--o{ file_fingerprints : caches
```

---

## 2. Schema v3 Addition: `file_fingerprints` Table

```sql
CREATE TABLE IF NOT EXISTS file_fingerprints (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    source_id INTEGER NOT NULL,
    rel_path TEXT NOT NULL,
    file_size INTEGER NOT NULL,
    mtime_ms INTEGER NOT NULL,
    fp_kind INTEGER NOT NULL,
    algo_version INTEGER NOT NULL,
    duration_ms INTEGER NOT NULL DEFAULT 0,
    payload BLOB NOT NULL,
    UNIQUE(source_id, rel_path, fp_kind, algo_version)
);
CREATE INDEX IF NOT EXISTS idx_fp_source_path
    ON file_fingerprints(source_id, rel_path);
```

### Column Definitions

| Column | SQLite Type | Constraints | Semantics |
| :--- | :--- | :--- | :--- |
| `id` | `INTEGER` | `PRIMARY KEY AUTOINCREMENT` | Internal row identifier |
| `source_id` | `INTEGER` | `NOT NULL` | `DataSource::id` (`0` allowed for ad-hoc non-catalog paths) |
| `rel_path` | `TEXT` | `NOT NULL` | Root-relative POSIX-normalized path (non-empty) |
| `file_size` | `INTEGER` | `NOT NULL` | File size in bytes when fingerprint was computed |
| `mtime_ms` | `INTEGER` | `NOT NULL` | File modification UTC epoch milliseconds |
| `fp_kind` | `INTEGER` | `NOT NULL` | Fingerprint kind discriminator (see Section 3) |
| `algo_version` | `INTEGER` | `NOT NULL` | Algorithm version tag (`kPerceptualAlgoVersion = 1`) |
| `duration_ms` | `INTEGER` | `NOT NULL DEFAULT 0` | Probed or decoded media duration in milliseconds |
| `payload` | `BLOB` | `NOT NULL` | Deterministic big-endian fingerprint bytes (max `65536` bytes) |

---

## 3. `fp_kind` Registry & Payload BLOB Formats

| `fp_kind` | Enum / Meaning | Payload Binary Encoding | Max Bound |
| :--- | :--- | :--- | :--- |
| `1` | `Sha256` (reserved) | 32-byte raw SHA-256 digest | `32` bytes |
| `2` | `MediaFpKind::VideoPhash` | Sequence of `N` big-endian `uint64_t` 2D DCT pHashes (`serializeVideoFp`) | `256 * 8 = 2048` bytes |
| `3` | `MediaFpKind::AudioSubband` | Sequence of `M` big-endian `uint32_t` Haitsma-Kalker sub-fingerprints (`serializeAudioFp`) | `1400 * 4 = 5600` bytes |
| `4` | `MediaFpKind::VideoDhash` | Sequence of `N` big-endian `uint64_t` gradient dHashes (`serializeVideoFp`) | `256 * 8 = 2048` bytes |

---

## 4. Cache Invalidation & Security Bounds

1. **Stale Detection:** A cached record is valid **if and only if** `cached.fileSize == current.fileSize`, `cached.mtimeMs == current.mtimeMs`, and `deserializeVideoFp()` / `deserializeAudioFp()` succeeds.
2. **Upsert Atomicity:** Updates use `INSERT INTO ... ON CONFLICT(source_id, rel_path, fp_kind, algo_version) DO UPDATE SET ...` via parameterized prepared statements only.
3. **Payload Size Cap:** `SqliteCatalogStore` rejects reads and writes whose BLOB exceeds `65536` bytes (`kMaxFingerprintBlobBytes`) to prevent untrusted database tampering from triggering unbounded heap allocation.
