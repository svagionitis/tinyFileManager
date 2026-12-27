# Implementation Plan: Split `BuiltinMediaProbe.cpp`, `SqliteCatalogStore.cpp`, and `NfoCodec.cpp`

> Related docs: [codebase_architecture_review.md](codebase_architecture_review.md), [qt_ui_controller_split_plan.md](qt_ui_controller_split_plan.md), [cli_app_split_plan.md](cli_app_split_plan.md)

## 1. Problem Statement

Three remaining `MediaCore` implementation files exceed `1,300` lines each:

- [BuiltinMediaProbe.cpp](../libs/MediaCore/BuiltinMediaProbe.cpp) (`1,462` lines) — all container parsers in one TU.
- [SqliteCatalogStore.cpp](../libs/MediaCore/SqliteCatalogStore.cpp) (`1,385` lines) — migrations, CRUD for all entities, fingerprints, and full-source scan snapshots in one TU.
- [NfoCodec.cpp](../libs/MediaCore/NfoCodec.cpp) (`1,322` lines) — dialect detection plus movie, TV, multi-episode, artist, and album parsers/writers in one TU.

---

## 2. Target Architecture (Zero Public Header / API Changes)

### ASCII Diagram: Modular `MediaCore` TU Layout

```
+-------------------------------------------------------------------------------+
|  libs/MediaCore/  (zero Qt, unchanged public headers)                         |
|                                                                               |
|   BuiltinMediaProbe.h (unchanged)                                             |
|     • BuiltinMediaProbe.cpp           (probe/probeBytes dispatch + helpers)   |
|     • BuiltinMediaProbeMkv.cpp        (EBML / Matroska parser)                |
|     • BuiltinMediaProbeMp4.cpp        (ISOBMFF / MP4 / MOV parser)            |
|     • BuiltinMediaProbeContainers.cpp (AVI/RIFF, ASF/WMV, FLV, MPEG-TS/M2TS)  |
|                                                                               |
|   SqliteCatalogStore.h (unchanged)                                            |
|     • SqliteCatalogStore.cpp          (open/close/migrations/sources + stubs) |
|     • SqliteCatalogStoreMedia.cpp     (movies, sets, shows, episodes, files)  |
|     • SqliteCatalogStoreMusic.cpp     (artists, albums, songs, fingerprints)  |
|     • SqliteCatalogStoreScan.cpp      (replace/load/removeSourceData)         |
|                                                                               |
|   NfoCodec.h (unchanged)                                                      |
|     • NfoCodecHelpers.h               (private shared XML helpers)            |
|     • NfoCodec.cpp                    (dialect detection + Movie NFO)         |
|     • NfoCodecTv.cpp                  (TvShow, Episode, Multi-Ep NFO)         |
|     • NfoCodecMusic.cpp               (Artist & Album NFO)                    |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Split Boundaries

```mermaid
flowchart TD
    BMP["BuiltinMediaProbe.h"] --> BMP0["BuiltinMediaProbe.cpp"] & BMP1["Mkv.cpp"] & BMP2["Mp4.cpp"] & BMP3["Containers.cpp"]
    SCS["SqliteCatalogStore.h"] --> SCS0["SqliteCatalogStore.cpp"] & SCS1["Media.cpp"] & SCS2["Music.cpp"] & SCS3["Scan.cpp"]
    NFO["NfoCodec.h"] --> NFO0["NfoCodec.cpp"] & NFO1["NfoCodecTv.cpp"] & NFO2["NfoCodecMusic.cpp"]
```

---

## 3. Detailed Component Splits

### 3.1 `BuiltinMediaProbe` Split
- Move shared bounds-checked big/little-endian binary readers (`readBe16/32/64`, `readLe16/32/64`, etc.) to private `libs/MediaCore/BuiltinMediaProbeHelpers.h`.
- Keep `probe()` and `probeBytes()` dispatcher in `BuiltinMediaProbe.cpp`.
- Split container parsers into `BuiltinMediaProbeMkv.cpp`, `BuiltinMediaProbeMp4.cpp`, and `BuiltinMediaProbeContainers.cpp` (each `< 500` lines).

### 3.2 `SqliteCatalogStore` Split
- Guard all new SQLite TUs with `#if defined(TFM_HAS_SQLITE3)`.
- Keep `#else` no-SQLite stub implementations (`L1342–1381`) in `SqliteCatalogStore.cpp`.
- Split CRUD into:
  - `SqliteCatalogStoreMedia.cpp` (`L272–569`, `L1232–1340`): movies, movie sets, TV shows, episodes, generic files.
  - `SqliteCatalogStoreMusic.cpp` (`L570–927`): artists, albums, songs, fingerprints.
  - `SqliteCatalogStoreScan.cpp` (`L928–1231`): `replaceSourceScan()`, `loadSourceScan()`, `removeSourceData()`.
- Move shared statement/column RAII helpers (`StmtGuard`, `colText`, `bindNullableInt64`, etc.) into private `libs/MediaCore/SqliteCatalogHelpers.h`.

### 3.3 `NfoCodec` Split
- Move shared XML field extraction/escaping helpers (`L1–474` used across entity codecs) into private `libs/MediaCore/NfoCodecHelpers.h`.
- `NfoCodec.cpp`: `dialectSlug`, `parseDialect`, `detectDialect`, `parseMovieNfo`, `writeMovieNfo`.
- `NfoCodecTv.cpp`: `parseTvShowNfo`, `writeTvShowNfo`, `parseEpisodeNfo`, `writeEpisodeNfo`, `parseMultiEpNfo`, `writeMultiEpNfo`.
- `NfoCodecMusic.cpp`: `parseArtistNfo`, `writeArtistNfo`, `parseAlbumNfo`, `writeAlbumNfo`.

### 3.4 CMake Registration
- Add all new `.cpp` and private `*Helpers.h` files to `MediaCore` in [libs/MediaCore/CMakeLists.txt](../libs/MediaCore/CMakeLists.txt).

---

## 4. Safety & Compliance Invariants

- **Zero Qt in `MediaCore`** (`enforce_zero_qt(MediaCore)`).
- **Zero public header / wire / schema changes:** no changes to `BuiltinMediaProbe.h`, `SqliteCatalogStore.h`, `NfoCodec.h`, or `docs/protocols/`.
- **Strict `<cstdint>`/`<cstddef>` IWYU**, `#pragma once`, co-located files, and function names `< 30` chars.
- **No-SQLite build preserved:** `#if defined(TFM_HAS_SQLITE3)` guards all SQLite TUs cleanly.

---

## 5. Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Split `NfoCodec.cpp` -> 3 TUs + `NfoCodecHelpers.h` | `TestMediaCore` builds with `0` warnings and passes `100%` |
| **2** | Split `SqliteCatalogStore.cpp` -> 4 TUs + `SqliteCatalogHelpers.h` | `TestMediaCore` passes `100%` (including SQLite & movie-set tests) |
| **3** | Split `BuiltinMediaProbe.cpp` -> 4 TUs + `BuiltinMediaProbeHelpers.h` | `TestMediaCore` passes `100%` |
| **4** | Run static checks (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_relative_paths.py --strict`) | `0` errors, `0` warnings |
| **5** | Mark candidate done in [codebase_architecture_review.md](codebase_architecture_review.md) | `verify_relative_paths.py --strict` passes |
