# Implementation Plan: Multiple NFO Dialects

> Related specs & docs: [nfo_schema.md](protocols/nfo_schema.md) | [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [ModuleConfigs.h](../libs/MediaCore/ModuleConfigs.h)

## 1. Objective & Scope

Extend `libs/MediaCore/NfoCodec` and its downstream callers (`BatchMediaRunner`, `tfm-cli`, `FileManagerQt`, `tfm-gui`) to support **five NFO XML dialects** with universal dialect-agnostic reading, strict XML security bounds, and zero breaking changes to existing callers:

1. **Kodi v17+** (`kodi`, default) — modern `<uniqueid>`, `<ratings>`, `<set><name>`, `<fileinfo><streamdetails>` with HDR/bit-depth.
2. **Kodi v16 Legacy / XBMC** (`kodi-legacy` / `kodi-v16` / `xbmc`) — flat `<id>`, flat `<rating>`/`<votes>`, flat `<set>Name</set>`, legacy `<streamdetails>`.
3. **Jellyfin / Emby** (`jellyfin` / `emby`) — `<lockdata>`, explicit `<imdbid>`/`<tmdbid>`/`<tvdbid>`/`<collectionnumber>`, `<uniqueid>`, `<ratings>` + flat `<rating>`, `<musicbrainzartistid>`/`<musicbrainzalbumid>`.
4. **Plex** (`plex`) — XBMCnfoMoviesImporter-compatible `<id>`, `<tmdbid>`, `<uniqueid>`, flat `<rating>` + `<ratings>`, flat `<set>Name</set>`.
5. **MediaPortal** (`mediaportal` / `mp`) — MovingPictures/MyVideos-compatible `<id>`/`<imdb>`/`<tmdbid>`, flat `<rating>`/`<votes>`, `<sets><set>Name</set></sets>`, `<watched>`/`<playcount>`.

---

## 2. Architecture & Data Flow

```text
+-------------------------------------------------------------------------------+
|                      MULTIPLE NFO DIALECT ARCHITECTURE                        |
|                                                                               |
|  [Config & Clients]                                                           |
|   • movies.json / tvShows.json  (nfoFormat: "kodi"|"jellyfin"|"plex"|...)     |
|   • tfm-cli nfo <validate|read|convert> --dialect <slug>                      |
|   • tfm-cli batch <dir> --write-nfo --dialect <slug>                          |
|   • tfm-gui ScanSettingsDialog -> FileManagerController                       |
|         │                                                                     |
|         ▼                                                                     |
|  [Tier 1: libs/MediaCore/NfoCodec.{h,cpp}]  (Pure C++17, zero Qt, zero regex) |
|   • NfoDialect enum + noexcept parseNfoDialect() / nfoDialectSlug()           |
|   • NfoWriteOpts { dialect, lockData, includeStreamDetails, includeArtwork }  |
|   • Universal Reader: parse{Movie,TvShow,Episode,Artist,Album}Nfo()           |
|       - Reads all 5 dialects automatically + deduplicates ExternalIds         |
|       - detectDialect(xml) -> NfoDialect                                      |
|   • Dialect Writer: write{Movie,TvShow,Episode,Artist,Album}Nfo(e, opts)      |
|       - Dispatches ID, rating, set, lockdata, and streamdetails formatting    |
|         │                                                                     |
|         ▼                                                                     |
|  [libs/MediaCore/XmlLite.{h,cpp}]  (<= 4 MiB, depth <= 32, DTD/XXE rejected)  |
+-------------------------------------------------------------------------------+
```

```mermaid
flowchart TD
    subgraph Clients["Clients & Persistence"]
        CFG["ModuleConfigs (movies.json / tvShows.json)"]
        CLI["tfm-cli (nfo read/validate/convert, batch --dialect)"]
        QT["FileManagerController &amp; ScanSettingsDialog"]
    end

    subgraph MediaCore["Tier 1: libs/MediaCore"]
        DIAL["NfoDialect + NfoWriteOpts (zero-heap slug parser)"]
        READ["Universal NfoCodec::parse*Nfo + detectDialect"]
        WRITE["Dialect-Aware NfoCodec::write*Nfo"]
        BATCH["BatchMediaRunner::writeMovieNfos(..., opts)"]
        XML["XmlLite (4 MiB cap, depth 32, no DTD/XXE)"]
    end

    CFG --> QT
    QT --> BATCH
    CLI --> READ
    CLI --> WRITE
    CLI --> BATCH
    BATCH --> WRITE
    DIAL --> WRITE
    READ --> XML
    WRITE --> XML
```

---

## 3. Dialect Tag Matrix

| Metadata Field | Kodi v17+ (`kodi`) | Kodi v16 (`kodi-legacy`) | Jellyfin/Emby (`jellyfin`) | Plex (`plex`) | MediaPortal (`mediaportal`) |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **External IDs** | `<uniqueid type="..." default="...">` | `<id>` (IMDb/TVDb) + `<tmdbid>` | `<uniqueid>` + `<imdbid>`, `<tmdbid>`, `<tvdbid>` | `<id>` + `<tmdbid>` + `<uniqueid>` | `<id>` + `<imdb>` + `<tmdbid>` |
| **Ratings** | `<ratings><rating name="..." default="..."><value>` + `<votes>` | Flat `<rating>` + `<votes>` | `<ratings>` + flat `<rating>` | `<ratings>` + flat `<rating>` | Flat `<rating>` + `<votes>` |
| **Movie Set** | `<set><name>...</name></set>` | `<set>Name</set>` (flat) | `<set><name>...</name></set>` + `<collectionnumber>` (if TMDb set ID) | `<set>Name</set>` (flat) | `<sets><set>Name</set></sets>` |
| **Lock Flag** | Omitted | Omitted | `<lockdata>true\|false</lockdata>` | Omitted | Omitted |
| **Stream Details** | Full `<fileinfo><streamdetails>` (incl. `<hdrtype>`, `<bitdepth>`) | Legacy `<streamdetails>` (no `<hdrtype>`/`<bitdepth>`) | Full `<fileinfo><streamdetails>` | Full `<fileinfo><streamdetails>` | Legacy `<streamdetails>` |
| **Music IDs** | `<uniqueid type="musicbrainz">` + `<musicBrainzArtistID>` / `<musicBrainzAlbumID>` | `<musicBrainzArtistID>` / `<musicBrainzAlbumID>` | `<musicbrainzartistid>` / `<musicbrainzalbumid>` + `<lockdata>` | `<uniqueid type="musicbrainz">` | `<musicBrainzArtistID>` / `<musicBrainzAlbumID>` |
| **Watched State** | `<playcount>` + `<watched>` | `<playcount>` + `<watched>` | `<playcount>` + `<watched>` | `<playcount>` + `<watched>` | `<playcount>` + `<watched>` |

---

## 4. Detailed Implementation Steps

### Step 1 — Dialect Types & Zero-Heap Helpers (`libs/MediaCore/NfoCodec.{h,cpp}`)
- Add `enum class NfoDialect : std::uint8_t { Kodi = 0U, KodiLegacy, Jellyfin, Plex, MediaPortal };`.
- Add `struct NfoWriteOpts final`:
  - `NfoDialect dialect{NfoDialect::Kodi};`
  - `bool lockData{false};` (emitted as `<lockdata>` for Jellyfin/Emby)
  - `bool includeStreamDetails{true};`
- Add `noexcept` zero-heap helpers (`STR37-C` / `ERR55-CPP` compliant):
  - `[[nodiscard]] static std::string_view dialectSlug(NfoDialect d) noexcept;`
  - `[[nodiscard]] static bool parseDialect(std::string_view text, NfoDialect& out) noexcept;` (accepts `"kodi"`, `"kodi-v17"`, `"kodi-legacy"`, `"kodi-v16"`, `"xbmc"`, `"jellyfin"`, `"emby"`, `"plex"`, `"mediaportal"`, `"mp"` case-insensitively).
  - `[[nodiscard]] static NfoDialect detectDialect(std::string_view xml);` (inspects parsed `XmlNode` tags: `<lockdata>`/`<imdbid>` -> `Jellyfin`, `<sets><set>`/`<imdb>` -> `MediaPortal`, flat `<set>` + `<uniqueid>` -> `Plex`, `<id>` or flat `<set>` without `<uniqueid>` -> `KodiLegacy`, else `Kodi`).
- Verify: `NfoCodec` compiles cleanly; `parseDialect`/`dialectSlug` verified zero-heap via `ZeroHeapGuard`.

### Step 2 — Universal Dialect-Agnostic Reader (`libs/MediaCore/NfoCodec.cpp`)
- Extend `parseMovieNfo`, `parseTvShowNfo`, `parseEpisodeNfo`, `parseArtistNfo`, and `parseAlbumNfo` without changing existing signatures:
  - Parse `<imdbid>`, `<imdb>`, `<tmdbid>`, `<tvdbid>`, and `<id>` (inferring `MetadataProvider::Imdb` when text starts with `"tt"`, `Tvdb` when numeric inside `<tvshow>`/`<episodedetails>`, `Tmdb` otherwise) alongside `<uniqueid>`.
  - Deduplicate `(provider, id)` pairs so mixed tags (`<uniqueid>` + `<imdbid>`) never produce duplicate entries in `externalIds`.
  - Parse `<votes>` alongside flat `<rating>` into the primary `RatingEntry` when `<ratings>` is absent.
  - Parse `<set><name>`, flat `<set>Text</set>`, and MediaPortal `<sets><set>Text</set></sets>` into `Movie::setName`.
  - Parse lowercase `<musicbrainzartistid>` and `<musicbrainzalbumid>` (Jellyfin/Emby casing) in addition to Kodi camelCase tags.
  - Preserve existing XML security bounds (`4 MiB` max size, depth `<= 32`, DTD/XXE rejected).
- Verify: existing `TestNfoCodec` and `TestFuzzRegression` tests remain 100% green.

### Step 3 — Dialect-Specific Writers (`libs/MediaCore/NfoCodec.{h,cpp}`)
- Keep all existing 1-argument `write*Nfo(const Entity&)` methods as thin wrappers calling the new `(const Entity&, const NfoWriteOpts&)` overloads with default `NfoWriteOpts{}` (Kodi v17+), preserving 100% backward compatibility.
- Implement focused private helper functions (`< 30` char names) for:
  - `writeExternalIds(XmlNode&, const std::vector<ExternalId>&, NfoDialect, bool isTv)`
  - `writeRatings(XmlNode&, const std::vector<RatingEntry>&, NfoDialect)`
  - `writeMovieSet(XmlNode&, const Movie&, NfoDialect)`
  - `writeFileInfo(XmlNode&, const std::vector<MediaFile>&, NfoDialect)` (omitting `<hdrtype>`/`<bitdepth>` on `KodiLegacy` and `MediaPortal`).
  - `writeLockData(XmlNode&, const NfoWriteOpts&)` (emits `<lockdata>` for `NfoDialect::Jellyfin`).
- Verify: round-trip tests for all 5 dialects pass across Movie, TV Show, Episode, Artist, and Album.

### Step 4 — `BatchMediaRunner`, `tfm-cli`, and `FileManagerQt` / `tfm-gui` Wiring
- **`libs/MediaCore/BatchMediaRunner.{h,cpp}`:**
  - Add optional `const NfoWriteOpts& nfoOpts = {}` parameter (or overload) to `writeMovieNfos()` so batch NFO writes honor the configured dialect.
- **`apps/cli/Cli{Types.h,Parser.cpp,App.cpp}`:**
  - Add `NfoAction::Convert` (`tfm-cli nfo convert <file> --dialect <slug> [--kind movie|tvshow|episode|artist|album] [--out <file>]`).
  - Add `--dialect <kodi|kodi-legacy|jellyfin|emby|plex|mediaportal>` to `tfm-cli nfo` and `tfm-cli batch`.
  - Include detected `"dialect"` field in `tfm-cli nfo read --json` and `tfm-cli nfo validate --json`.
- **`libs/FileManagerQt/FileManagerController.{h,cpp}` & `apps/gui-qt/ScanSettingsDialog.{h,cpp}`:**
  - Wire `MoviesConfig::nfoFormat` into `FileManagerController::applyBulkMovieEdit()` / batch NFO writes by parsing `moduleConfigs_.movies.nfoFormat` via `NfoCodec::parseDialect()`.
  - Expose an NFO Dialect selector in `ScanSettingsDialog` backed by `movies.json` / `tvShows.json`.
- Verify: CLI `nfo convert` and `batch --dialect` produce dialect-accurate NFOs; Qt config round-trips `nfoFormat`.

### Step 5 — Protocol Spec & Gap Analysis Sync
- Update [nfo_schema.md](protocols/nfo_schema.md) to document all 5 dialects, tag mappings, and security bounds (required by wire/schema spec sync rule).
- Update [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) section 2.3 to reflect Multiple NFO Dialects implementation.
- Verify: `python .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict` passes with 0 errors.

---

## 5. Edge-Case, MC/DC & Regression Test Matrix

| Test Suite | Coverage |
| :--- | :--- |
| [TestNfoCodec.cpp](../tests/MediaCoreTests/TestNfoCodec.cpp) | Round-trip all 5 dialects (Movie, TvShow, Episode, Artist, Album); cross-dialect read interoperability; `detectDialect()` for all 5 dialects; `parseDialect()` / `dialectSlug()` zero-heap `ZeroHeapGuard` test; MC/DC vectors for `<id>` prefix inference (`tt*` vs numeric vs empty), `<set>` nested vs flat vs `<sets><set>`, duplicate ID deduplication, and empty/malformed/DTD-rejected XML. |
| [TestBulkEditorAndBatch.cpp](../tests/MediaCoreTests/TestBulkEditorAndBatch.cpp) | `BatchMediaRunner::writeMovieNfos()` with `NfoDialect::Jellyfin` and `NfoDialect::MediaPortal` writes expected tags atomically. |
| [TestCliParser.cpp](../tests/CliTuiTests/TestCliParser.cpp) & [TestCliApp.cpp](../tests/CliTuiTests/TestCliApp.cpp) | Parse `--dialect` aliases (`emby`, `mp`, `xbmc`, `kodi-v16`), reject invalid dialect slug; `tfm-cli nfo convert` converts Kodi NFO -> Jellyfin/MediaPortal NFO; `nfo read --json` reports detected dialect. |
| [TestFileManagerQt.cpp](../tests/FileManagerQtTests/TestFileManagerQt.cpp) | `MoviesConfig::nfoFormat = "jellyfin"` flows through `FileManagerController` batch NFO write and persists across restarts. |
| **Full Verification Gate** | Zero-warning RelWithDebInfo build, full CTest suite (`233+` tests, 100% pass), `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`. |
