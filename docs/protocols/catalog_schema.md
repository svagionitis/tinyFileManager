# Modular JSON Configuration & SQLite3 Catalog Schema (v5)

> Implementation plans: [catalog_persistence_plan.md](../catalog_persistence_plan.md), [module_json_configs_plan.md](../module_json_configs_plan.md)

## 1. On-Disk Layout

Stored under `PlatformPaths::configDir()` (`%APPDATA%/tfm/` on Windows; `$XDG_CONFIG_HOME/tfm/` or `~/.config/tfm/` on Linux):

- `config.json` — Global UTF-8 JSON configuration (`AppConfig`: `version`, `catalogDbPath`, `language`, `uiTheme`, `ffmpegPath`, `gstreamerPath`, `whisperPath`).
- `files.json` — Files module configuration (`FilesConfig`: `GenericFiles` `dataSources[]`, `autoIndexMedia`, `renamerTemplate`, and embedded `ScanSettings`).
- `movies.json` — Movies module configuration (`MoviesConfig`: `Movies` `dataSources[]`, scraper chain, NFO format/filename, renamer patterns, artwork/trailer/subtitle templates, stacking/disc/cleaning rules).
- `tvShows.json` — TV Shows module configuration (`TvShowsConfig`: `TvShows` `dataSources[]`, scraper chain, show/episode NFO naming, show/season/episode renamer patterns, specials folder, artwork/subtitle/cleaning rules).
- `music.json` — Music module configuration (`MusicConfig`: `Music` `dataSources[]`, scraper chain, `musicLayout`, artist/album/track renamer patterns, cover/sidecar rules).
- `data/backup/<name>.json.bak.1..5` — Rolling backups rotated before every atomic write and whenever a corrupt JSON file is recovered to defaults.
- `data/catalog.sqlite` — SQLite3 WAL database (`PRAGMA journal_mode=WAL; PRAGMA foreign_keys=ON;`) storing all scan results.

### Corrupt JSON Resilience

`ModuleConfigStore::loadAll()` loads each of the five JSON files independently. If any file is malformed, truncated, exceeds `1 MiB`, or exceeds JSON nesting depth `16`:
1. The corrupt file is rotated into `data/backup/<name>.json.bak.1` via `BackupRotator::rotate()`.
2. That module resets cleanly to compile-time defaults.
3. Its filename is recorded in `ModuleLoadReport::recoveredFiles` so callers emit a status warning without blocking startup or affecting healthy sibling configs.

## 2. SQLite3 Schema v4 Tables

In addition to schema v1–v3 tables (`data_sources`, `movies`, `movies_fts`, `tv_shows`, `episodes`, `generic_files`, `artists`, `albums`, `songs`, `songs_fts`, `file_fingerprints`), migration **v4** adds:

- `scanned_files(source_id, rel_path, size_bytes, mtime_ms, is_dir, device_id, file_id, media_kind)` — `PRIMARY KEY (source_id, rel_path)`, `FOREIGN KEY (source_id) REFERENCES data_sources(id) ON DELETE CASCADE`. Enables direct SQL queries and size aggregations over scanned files.
- `source_snapshots(source_id, kind, saved_epoch_ms, payload_blob)` — `PRIMARY KEY (source_id)`, `FOREIGN KEY (source_id) REFERENCES data_sources(id) ON DELETE CASCADE`. Stores SHA-256-verified `TFMSNAP1` payload for full-fidelity restoration of `Movies`, `TechInfo`, `TvShows`/`Seasons`/`Episodes`, and `Songs` within the same ACID transaction.
- `replaceSourceScan()` atomically synchronizes `scanned_files`, `movies` (+ `movies_fts`), `tv_shows` + `episodes`, `songs` (+ `songs_fts`), and `source_snapshots` inside a single `BEGIN IMMEDIATE ... COMMIT` WAL transaction. `removeSourceData()` deletes all relational rows and snapshots for `source_id`.

### Schema v5 Migration (Movie Sets)

Migration **v5** adds:
- `movie_sets(id, name, overview)` — `id INTEGER PRIMARY KEY AUTOINCREMENT`, `name TEXT NOT NULL UNIQUE COLLATE NOCASE`, `overview TEXT NOT NULL DEFAULT ''`.
- Nullable `movies.set_id INTEGER` column added via `ALTER TABLE movies ADD COLUMN set_id INTEGER;` when absent on v1–v4 databases.
- `removeMovieSet(id)` clears `movies.set_id = NULL` before deleting the `movie_sets` row so member movies are never deleted.

### `field_provenance` Table

Created with `CREATE TABLE IF NOT EXISTS` in `SqliteCatalogStore` base schema initialization (no migration required):
- `field_provenance(media_kind, entity_id, field_key, provider_id, updated_at_ms, is_manual_edit)` — `PRIMARY KEY (media_kind, entity_id, field_key)`.
- Index `idx_field_prov_stale(is_manual_edit, updated_at_ms)` supports stale-field refresh scans.
- `removeMovie(id)` and `removeSong(id)` clear matching provenance rows; `saveProvenance()` replaces all rows for `(media_kind, entity_id)` atomically (`<= 64` entries).

## 3. `TFMSNAP1` Binary Payload Layout (`source_snapshots.payload_blob`)

Little-endian binary encoding used inside `source_snapshots.payload_blob` (and as a fallback when `TFM_HAS_SQLITE3` is off):

| Offset / Section | Type | Description |
| :--- | :--- | :--- |
| `0..7` | `char[8]` | ASCII magic `"TFMSNAP1"` |
| `8..11` | `uint32_t` | Format version (`2`) |
| `12..19` | `uint64_t` | `sourceId` (`MediaId`) |
| `20` | `uint8_t` | `DataSourceKind` |
| `21..28` | `int64_t` | `savedEpochMs` (UTC epoch ms) |
| Section 1 | `uint32_t count` + `ScannedEntry[]` | Root-relative paths, `FileStat`, `MediaFileKind` |
| Section 2 | `uint32_t count` + `Movie[]` | Movie metadata, `genres`, `tags`, `ratings`, `watched`, `playCount`, `MediaFile[]` + full `TechInfo` (container/video/audio/3D/disc + `audioStreams[]` + `subtitleStreams[]`) |
| Section 3 | `uint32_t count` + `TvShow[]` | Series metadata, `genres`, `tags`, `ratings`, `Season[]` + `Episode[]` |
| Section 4 | `uint32_t count` + `Song[]` | Song metadata, `genres`, `tags`, `rating`, `MediaFile` + full `TechInfo` |
| Trailer (last 32 B) | `uint8_t[32]` | SHA-256 digest of all preceding bytes |

## 4. Security & Integrity Invariants

- All SQL statements use parameterized bindings (`sqlite3_bind_*`); zero SQL string interpolation.
- Per-source scan updates execute inside a single `BEGIN IMMEDIATE ... COMMIT` transaction.
- `TFMSNAP1` decoders verify the trailing 32-byte SHA-256 digest before decoding and enforce strict bounds (`<= 1,000,000` entries/section, `<= 65,536` bytes/string, `<= 4,096` list items/entity, `<= 64` audio/subtitle streams per `MediaFile`, validated `HdrFormat`/`Stereo3DFormat`/`DiscFormat` enum ranges).
- `AppConfig::fromJson()` enforces a 1 MiB file cap and depth limit (`16`) with zero `std::regex`.
