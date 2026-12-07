# Phase 2 Implementation Plan — `libs/MediaCore` (Entities, Kodi NFO, Probe & SQLite Catalog)

> Parent roadmap: [implementation_plan.md](implementation_plan.md) | Previous phase: [phase1_implementation_plan.md](phase1_implementation_plan.md) | NFO Spec: [nfo_schema.md](protocols/nfo_schema.md)

## 1. Objective & Exit Criteria

Phase 2 delivers the zero-Qt, cross-platform (**Windows + Linux**) `libs/MediaCore` library covering strongly-typed media entities, a zero-dependency bounded-depth Kodi `.nfo` XML parser/writer, a lightweight zero-dependency binary container probe (MP4/MKV), and a catalog persistence layer (`ICatalogStore` + `MemoryCatalogStore` + `SqliteCatalogStore` with WAL/FTS5/migrations).

**Phase 2 is complete only when all exit gates pass:**
1. Clean build with `-DWARNINGS_AS_ERRORS=ON -DENABLE_HARDENING=ON -DTFM_ENABLE_QT=OFF` on Windows MSVC 2022 and Linux GCC/Clang.
2. Full CTest suite (`TestPhase0Smoke` + `TestFileCore` + `TestMediaCore`) passes 100% with 0 failures.
3. Negative security tests verify XXE/`<!ENTITY` rejection, XML recursion depth limit (`<= 32`), oversized NFO rejection, and truncated/malformed MP4/MKV container rejection.
4. Static audits pass with exit code `0`:
   - `verify_iwyu_cstdint.py --strict libs tests`
   - `verify_function_lengths.py libs tests`
   - `verify_type_conversions.py libs tests`
   - `verify_relative_paths.py --strict`
5. Zero regressions in Phase 0 / Phase 1 tests and zero `#include <Q...>` anywhere in `libs/MediaCore`.

---

## 2. `libs/MediaCore` Architecture

### ASCII Diagram: Component & Seam Architecture

```
+-------------------------------------------------------------------------------+
|                         libs/MediaCore (tfm::media)                           |
|                                                                               |
|   [Domain Layer]                                                              |
|     MediaValueObjects (MediaId, ReleaseYear, RatingScore, ExternalId)         |
|     MediaEntities     (DataSource, Movie, MovieSet, TvShow, Season, Episode,  |
|                        Artist, Album, Song, MediaFile, TechInfo, GenericFile) |
|               │                                                               |
|               ├──► XmlLite + NfoCodec  (bounded-depth XML, no XXE, Kodi NFO)  |
|               ├──► IMediaProbe ◄── BuiltinMediaProbe (MP4/MKV header probe)   |
|               └──► ICatalogStore                                              |
|                      ├── MemoryCatalogStore (zero-dep offline/test store)     |
|                      └── SqliteCatalogStore (WAL, migrations, FTS5 search)    |
|                                                                               |
|   Depends on: libs/FileCore (Tier 1) + optional tfm_sqlite3 (third_party)     |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: MediaCore Dependencies

```mermaid
flowchart TD
    FC["libs/FileCore<br/>(IFileSystem, RelativePath, ContentHash)"]
    VO["MediaValueObjects &amp; MediaEntities"]
    XML["XmlLite (Bounded Depth, No XXE)"]
    NFO["NfoCodec (Movie/TvShow/Episode)"]
    PRB["IMediaProbe &amp; BuiltinMediaProbe<br/>(MP4 / MKV Header Parser)"]
    CAT["ICatalogStore"]
    MEM["MemoryCatalogStore"]
    SQL["SqliteCatalogStore<br/>(WAL + FTS5 + Migrations)"]

    VO --> FC
    NFO --> XML & VO
    PRB --> FC & VO
    CAT --> VO
    MEM --> CAT
    SQL --> CAT
```

---

## 3. Deliverables & Exact File List

All headers (`.h`) and implementations (`.cpp`) are co-located directly inside `libs/MediaCore/`.

| Step | Production Files (`libs/MediaCore/`) | Companion Tests (`tests/MediaCoreTests/`) |
| :--- | :--- | :--- |
| **2.1** | `MediaValueObjects.{h,cpp}`, `MediaEntities.h` | `TestMediaValueObjects.cpp` |
| **2.2** | `XmlLite.{h,cpp}`, `NfoCodec.{h,cpp}` + `docs/protocols/nfo_schema.md` | `TestNfoCodec.cpp` |
| **2.3** | `IMediaProbe.h`, `BuiltinMediaProbe.{h,cpp}` | `TestBuiltinMediaProbe.cpp` |
| **2.4** | `ICatalogStore.h`, `MemoryCatalogStore.{h,cpp}`, `SqliteCatalogStore.{h,cpp}` | `TestCatalogStore.cpp` |
| **2.5** | `libs/MediaCore/CMakeLists.txt` + root `CMakeLists.txt` | `tests/MediaCoreTests/CMakeLists.txt` + `tests/CMakeLists.txt` |

---

## 4. Detailed Step-by-Step Plan (Verifiable Goals)

### Step 2.1 — Media Value Objects & Domain Entities
- **`MediaValueObjects.{h,cpp}`**:
  - `MediaId` (`std::uint64_t`, `isValid()` requires `!= 0`).
  - `ReleaseYear` (`std::uint16_t`, factory `create()` enforces `[1888, 2150]`).
  - `RatingScore` (`float`, factory `create()` rejects NaN/Inf and enforces `[0.0f, 10.0f]`).
  - `RuntimeMinutes` (`std::uint16_t`, bounded `[0, 60000]`).
  - `ExternalProvider` (`Tmdb`, `Imdb`, `Tvdb`, `Trakt`, `Custom`) + `ExternalId` (`provider`, `id`).
  - `ArtworkKind` (`Poster`, `Fanart`, `Banner`, `ClearLogo`, `Thumb`, `DiscArt`).
  - `DataSourceKind` (`GenericFiles`, `Movies`, `TvShows`).
- **`MediaEntities.h`**:
  - `DataSource`, `TechInfo`, `MediaFile`, `Person`, `RatingEntry`, `ArtworkRef`, `Movie`, `MovieSet`, `Episode`, `Season`, `TvShow`, `GenericFileEntry`.
- **Verify:** `TestMediaValueObjects` validates boundary checks (`1887`, `1888`, `2150`, `2151`, `-0.1f`, `10.1f`, `NaN`, `Inf`).

### Step 2.2 — Bounded-Depth `XmlLite` & Kodi `NfoCodec`
- **`XmlLite.{h,cpp}`**:
  - Zero external deps, zero `std::regex`.
  - Enforces `kMaxDepth = 32U` **inside** recursive parsing and `kMaxPayloadBytes = 4 MiB`.
  - Rejects `<!DOCTYPE` and `<!ENTITY` to prevent XXE and entity-expansion DoS.
  - Escapes/unescapes `&amp;`, `&lt;`, `&gt;`, `&quot;`, `&apos;`, and numeric character refs.
- **`NfoCodec.{h,cpp}`** (conforming to [nfo_schema.md](protocols/nfo_schema.md)):
  - `parseMovieNfo` / `writeMovieNfo` (`<movie>`)
  - `parseTvShowNfo` / `writeTvShowNfo` (`<tvshow>`)
  - `parseEpisodeNfo` / `writeEpisodeNfo` (`<episodedetails>`)
- **Verify:** `TestNfoCodec` verifies round-trip fidelity for Movie, TvShow, and Episode NFOs, XML entity escaping, XXE rejection, and depth-overflow (`> 32`) rejection.

### Step 2.3 — Lightweight Container `IMediaProbe` & `BuiltinMediaProbe`
- **`IMediaProbe.h`**: pure virtual seam `probe(const IFileSystem&, std::string_view path, TechInfo& outInfo)`.
- **`BuiltinMediaProbe.{h,cpp}`**:
  - Bounded read (max 256 KiB header probe) with strict integer-overflow checks (`INT31-C`) and nesting limit (`kMaxBoxDepth = 16U`).
  - **MP4 / ISO BMFF**: detects `ftyp`, walks `moov` -> `mvhd` (duration) and `trak` -> `tkhd` (width/height).
  - **MKV / EBML**: detects `0x1A 0x45 0xDF 0xA3`, parses VINT IDs/lengths safely, extracts `TimestampScale`, `Duration`, `PixelWidth`, `PixelHeight`, and `CodecID`.
- **Verify:** `TestBuiltinMediaProbe` parses synthetic valid MP4 and MKV headers into `TechInfo` and safely rejects truncated, zero-length-loop, and deeply nested corrupted buffers.

### Step 2.4 — `ICatalogStore`, `MemoryCatalogStore` & `SqliteCatalogStore`
- **`ICatalogStore.h`**:
  - `schemaVersion()`, `upsertSource`, `listSources`, `upsertMovie`, `findMovie`, `searchMovies`, `removeMovie`, `upsertTvShow`, `findTvShow`, `upsertEpisode`, `listEpisodes`, `upsertGeneric`, `findGeneric`.
- **`MemoryCatalogStore.{h,cpp}`**:
  - Deterministic, zero-dependency in-memory `ICatalogStore` supporting full CRUD and ASCII case-insensitive substring search.
- **`SqliteCatalogStore.{h,cpp}`** (compiled when `TFM_HAS_SQLITE3=ON`):
  - WAL mode (`PRAGMA journal_mode=WAL; PRAGMA foreign_keys=ON;`), parameterized prepared statements only, versioned `schema_migrations` table, and FTS5 `movies_fts` search index.
- **Verify:** `TestCatalogStore` runs the full CRUD/search/update/delete contract suite against `MemoryCatalogStore` (and `SqliteCatalogStore` `:memory:` when `TFM_HAS_SQLITE3=ON`).

### Step 2.5 — CMake Wiring & Full Verification Gate
- Add `libs/MediaCore/CMakeLists.txt`, register `add_subdirectory(libs/MediaCore)` in root `CMakeLists.txt`, add `tests/MediaCoreTests/CMakeLists.txt`, and wire `tests/CMakeLists.txt`.
- **Verify:**
  - `cmake --build build --config RelWithDebInfo --parallel` -> 0 warnings, 0 errors.
  - `ctest --test-dir build -C RelWithDebInfo --output-on-failure --parallel` -> 100% pass (Phase 0 + Phase 1 + Phase 2).
  - `verify_iwyu_cstdint.py --strict libs tests`, `verify_function_lengths.py libs tests`, `verify_type_conversions.py libs tests`, and `verify_relative_paths.py --strict` all exit `0`.

---

## 5. Key Risks & Guardrails

- **Untrusted NFO XML & Binary Media Headers:** Both `XmlLite` and `BuiltinMediaProbe` operate on untrusted disk/synced payloads; every offset addition must guard against `std::size_t` wraparound (`INT31-C`) and every nested container/element must enforce an internal depth counter.
- **Zero-Size Box Infinite Loops (MP4):** ISO BMFF boxes with size `0` or `< 8` can trap naive parsers; `BuiltinMediaProbe` must break or fail immediately on invalid box sizes.
- **SQLite Availability:** `SqliteCatalogStore` is conditionally compiled under `TFM_HAS_SQLITE3` so offline builds without `third_party/sqlite3/sqlite3.c` remain 100% green via `MemoryCatalogStore`.

---

## 6. Additive Extension — Phase 2B (Music & Songs Support)

Extending `libs/MediaCore` to manage **Songs, Albums, and Artists** additively (preserving all existing Movie/TvShow/Episode APIs and tests):

### Step 2B.1 — Music Value Objects & Entities
- Add `DataSourceKind::Music` and `ExternalProvider::MusicBrainz` / `ExternalProvider::Discogs` in `MediaValueObjects.h`.
- Add `TrackNumber` (`std::uint16_t`, bounded `[1, 9999]`) and `DiscNumber` (`std::uint16_t`, bounded `[1, 999]`).
- Extend `TechInfo` additively with `std::uint32_t sampleRateHz{0U}` and `std::uint32_t bitrateKbps{0U}` (zero-initialized defaults preserve all existing callers).
- Add `Artist`, `Album`, and `Song` entities in `MediaEntities.h`:
  - `Song`: `MediaId id`, `MediaId albumId`, `MediaId artistId`, `MediaId sourceId`, `title`, `artistName`, `albumTitle`, `optional<TrackNumber>`, `optional<DiscNumber>`, `optional<ReleaseYear>`, `durationSec`, `genres`, `tags`, `lyrics`, `externalIds`, `MediaFile file`, `playCount`.
  - `Album`: `MediaId id`, `MediaId artistId`, `title`, `optional<ReleaseYear>`, `genres`, `review`, `externalIds`, `artwork`, `songs`.
  - `Artist`: `MediaId id`, `name`, `sortName`, `biography`, `genres`, `externalIds`, `artwork`.

### Step 2B.2 — Kodi Music NFO (`artist.nfo` & `album.nfo`)
- Add `NfoCodec::parseArtistNfo` / `writeArtistNfo` (`<artist>`) and `parseAlbumNfo` / `writeAlbumNfo` (`<album>` with `<track>` entries) per [nfo_schema.md](protocols/nfo_schema.md).

### Step 2B.3 — Audio Header Probing (`BuiltinMediaProbe`)
- Extend `BuiltinMediaProbe::probeBytes` with zero-dependency binary parsers:
  - **FLAC (`fLaC` magic):** parses `STREAMINFO` metadata block (`sampleRateHz`, `audioChannels`, `totalSamples` -> `durationMs`, `audioCodec = "flac"`) and optional `VORBIS_COMMENT` tags (`TITLE`, `ARTIST`, `ALBUM`, `TRACKNUMBER`).
  - **MP3 (`ID3` v2.3/v2.4 header + sync frame):** parses synchsafe ID3v2 header size safely (`INT31-C` overflow guards) and MPEG audio frame header (`sampleRateHz`, `bitrateKbps`, `audioCodec = "mp3"`).

### Step 2B.4 — Catalog Store Song/Album/Artist Operations
- Extend `ICatalogStore`, `MemoryCatalogStore`, and `SqliteCatalogStore` (schema migration v2: `artists`, `albums`, `songs`, `songs_fts`):
  - `upsertArtist`, `findArtist`, `upsertAlbum`, `findAlbum`, `upsertSong`, `findSong`, `searchSongs`, `listAlbumSongs`, `removeSong`.
- **Verify:**
  - Existing 46 CTest tests remain 100% green (zero regressions).
  - New `TestMusicEntitiesAndNfo`, `TestAudioProbe` (FLAC + MP3 valid & malformed/truncated MC/DC vectors), and `TestCatalogSongs` pass with 0 warnings and 100% IWYU compliance.
