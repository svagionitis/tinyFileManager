# Application Configuration (`config.json`) & SQLite3 Catalog Schema (v4)

> Implementation plan: [catalog_persistence_plan.md](../catalog_persistence_plan.md)

## 1. On-Disk Layout

Stored under `PlatformPaths::configDir()` (`%APPDATA%/tfm/` on Windows; `$XDG_CONFIG_HOME/tfm/` or `~/.config/tfm/` on Linux):

- `config.json` — Unified UTF-8 JSON configuration (`AppConfig`) containing `version`, `catalogDbPath`, and `dataSources[]` (`id`, `name`, `rootPath`, `kind`, `enabled`, `lastItemCount`). Persisted atomically via `IFileSystem::writeAtomic()` with rolling backups in `data/backup/config.json.bak.1..5`.
- `data/catalog.sqlite` — SQLite3 WAL database (`PRAGMA journal_mode=WAL; PRAGMA foreign_keys=ON;`) storing all scan results.

## 2. SQLite3 Schema v4 Tables

In addition to schema v1–v3 tables (`data_sources`, `movies`, `movies_fts`, `tv_shows`, `episodes`, `generic_files`, `artists`, `albums`, `songs`, `songs_fts`, `file_fingerprints`), migration **v4** adds:

- `scanned_files(source_id, rel_path, size_bytes, mtime_ms, is_dir, device_id, file_id, media_kind)` — `PRIMARY KEY (source_id, rel_path)`, `FOREIGN KEY (source_id) REFERENCES data_sources(id) ON DELETE CASCADE`. Enables direct SQL queries and size aggregations over scanned files.
- `source_snapshots(source_id, kind, saved_epoch_ms, payload_blob)` — `PRIMARY KEY (source_id)`, `FOREIGN KEY (source_id) REFERENCES data_sources(id) ON DELETE CASCADE`. Stores SHA-256-verified `TFMSNAP1` payload for full-fidelity restoration of `Movies`, `TechInfo`, `TvShows`/`Seasons`/`Episodes`, and `Songs` within the same ACID transaction.
- `replaceSourceScan()` atomically synchronizes `scanned_files`, `movies` (+ `movies_fts`), `tv_shows` + `episodes`, `songs` (+ `songs_fts`), and `source_snapshots` inside a single `BEGIN IMMEDIATE ... COMMIT` WAL transaction. `removeSourceData()` deletes all relational rows and snapshots for `source_id`.

## 3. `TFMSNAP1` Binary Payload Layout (`source_snapshots.payload_blob`)

Little-endian binary encoding used inside `source_snapshots.payload_blob` (and as a fallback when `TFM_HAS_SQLITE3` is off):

| Offset / Section | Type | Description |
| :--- | :--- | :--- |
| `0..7` | `char[8]` | ASCII magic `"TFMSNAP1"` |
| `8..11` | `uint32_t` | Format version (`1`) |
| `12..19` | `uint64_t` | `sourceId` (`MediaId`) |
| `20` | `uint8_t` | `DataSourceKind` |
| `21..28` | `int64_t` | `savedEpochMs` (UTC epoch ms) |
| Section 1 | `uint32_t count` + `ScannedEntry[]` | Root-relative paths, `FileStat`, `MediaFileKind` |
| Section 2 | `uint32_t count` + `Movie[]` | Movie metadata, `genres`, `tags`, `ratings`, `watched`, `playCount`, `MediaFile[]` + `TechInfo` |
| Section 3 | `uint32_t count` + `TvShow[]` | Series metadata, `genres`, `tags`, `ratings`, `Season[]` + `Episode[]` |
| Section 4 | `uint32_t count` + `Song[]` | Song metadata, `genres`, `tags`, `rating`, `MediaFile` |
| Trailer (last 32 B) | `uint8_t[32]` | SHA-256 digest of all preceding bytes |

## 4. Security & Integrity Invariants

- All SQL statements use parameterized bindings (`sqlite3_bind_*`); zero SQL string interpolation.
- Per-source scan updates execute inside a single `BEGIN IMMEDIATE ... COMMIT` transaction.
- `TFMSNAP1` decoders verify the trailing 32-byte SHA-256 digest before decoding and enforce strict bounds (`<= 1,000,000` entries/section, `<= 65,536` bytes/string, `<= 4,096` list items/entity).
- `AppConfig::fromJson()` enforces a 1 MiB file cap and depth limit (`16`) with zero `std::regex`.
