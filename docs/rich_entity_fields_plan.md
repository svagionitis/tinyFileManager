# Rich Entity Fields — Detailed Implementation Plan

> Parent gap analysis: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | Roadmap: [future_features.md](future_features.md) | NFO spec: [protocols/nfo_schema.md](protocols/nfo_schema.md)

## 1. Goal & Scope

Bring `Movie`, `TvShow`, and `Episode` domain entities in `libs/MediaCore` to metadata parity with tinyMediaManager v5 by adding all 16 missing rich entity fields from Section 2.3 of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md):

1. **Certification / MPAA** (`certification`, e.g. `"PG-13"`, `"R"`, `"TV-MA"`, `"FSK 12"`)
2. **Studios / Networks** (`studios`, repeatable `std::vector<std::string>`)
3. **Countries** (`countries`, repeatable `std::vector<std::string>`)
4. **Spoken Languages** (`spokenLanguages`, repeatable `std::vector<std::string>`)
5. **Premiered / Release Date** (`premiered`, ISO `YYYY-MM-DD` string)
6. **Date Added** (`dateAdded`, ISO `YYYY-MM-DD HH:MM:SS` or `YYYY-MM-DD`)
7. **Edition** (`edition` — strongly-typed `MediaEdition` enum: `None`, `DirectorsCut`, `Extended`, `Unrated`, `Theatrical`, `Imax`, `Remastered`, `SpecialEdition`, `UltimateEdition`, `CollectorsEdition`, `Custom` + optional `customEdition` label)
8. **Media Source** (`mediaSource` — strongly-typed `MediaSource` enum: `Unknown`, `BluRay`, `UhdBluRay`, `Dvd`, `WebDl`, `WebRip`, `Hdtv`, `Vhs`, `LaserDisc`, `Cam`, `DiscStub`)
9. **Writers / Credits** (`writers`, repeatable `std::vector<std::string>`)
10. **Producers** (`producers`, repeatable `std::vector<Person>` or `std::vector<std::string>`)
11. **Trailer URL** (`trailerUrl`, `std::string`)
12. **Top 250** (`top250`, `std::uint16_t` `0` = unranked, `1..250` = IMDb Top 250 rank)
13. **Lock Flag** (`lockData`, `bool`, serialized as `<lockdata>true|false</lockdata>`, guards automated scrape overwrites)
14. **3D Flag** (`is3D`, `bool`, synchronized with `TechInfo::stereo3D != Stereo3DFormat::None` and filename tokens)
15. **Personal Note** (`note`, `std::string`, serialized as `<note>` / `<userrating>` companion)
16. **Offline / Disc-Stub Movies** (`isOffline`, `bool`, auto-detected for `*.disc` stub files by `FileClassifier` + `MediaLibraryIndexer`)

---

## 2. Architecture & Data Flow

```
+---------------------------------------------------------------------------------+
|                      RICH ENTITY FIELDS DATA FLOW                               |
|                                                                                 |
|  [Filename / Disk] (*.disc, BluRay, WEB-DL, IMAX, Director's Cut, 3D/HSBS)      |
|         │                                                                       |
|         ▼                                                                       |
|  FileClassifier (zero-heap, zero-regex) + MediaLibraryIndexer                   |
|         │  populates: mediaSource, edition, is3D, isOffline, dateAdded          |
|         ▼                                                                       |
|  MediaEntities (Movie / TvShow / Episode)  ◄──►  NfoCodec (5 Dialects, XML)     |
|         │                                         + docs/protocols/nfo_schema.md|
|         ├──► CatalogSnapshotCodec (TFMSNAP1 v3, SHA-256 verified persistence)   |
|         ├──► ScraperCore::MetadataMerge (ScrapeFieldMask + lockData guard)      |
|         ├──► MediaFilter (certification, studio, edition, source, locked, 3D)   |
|         ├──► MediaInfoFormatter & CatalogExporter (GUI/TUI Inspector + CSV/JSON)|
|         └──► RenamerEngine tokens (${edition}, ${mediasource}, ${certification})|
+---------------------------------------------------------------------------------+
```

```mermaid
flowchart TD
    DISK["Media Files &amp; *.disc Stubs"] --> IDX["FileClassifier &amp; MediaLibraryIndexer"]
    IDX --> ENT["MediaEntities<br/>(Movie, TvShow, Episode)"]
    NFO["NfoCodec (5 Dialects)"] <--> ENT
    SNAP["CatalogSnapshotCodec (v3)"] <--> ENT
    SCR["MetadataMerge (lockData guard)"] --> ENT
    ENT --> FLT["MediaFilter (Extended Facets)"]
    ENT --> FMT["MediaInfoFormatter &amp; CatalogExporter"]
    ENT --> REN["RenamerEngine Tokens"]
```

---

## 3. Detailed Component Design

### 3.1 Value Objects (`libs/MediaCore/MediaValueObjects.{h,cpp}`)
- **`enum class MediaSource : std::uint8_t`** (`Unknown = 0U`, `BluRay`, `UhdBluRay`, `Dvd`, `WebDl`, `WebRip`, `Hdtv`, `Vhs`, `LaserDisc`, `Cam`, `DiscStub`)
  - Zero-heap `noexcept` `mediaSourceSlug(MediaSource)` (`"unknown"`, `"bluray"`, `"uhd-bluray"`, `"dvd"`, `"web-dl"`, `"webrip"`, `"hdtv"`, `"vhs"`, `"laserdisc"`, `"cam"`, `"disc-stub"`).
  - Zero-heap `noexcept` `parseMediaSource(std::string_view)` (case-insensitive ASCII, handles aliases like `"Blu-ray"`, `"BDRip"`, `"WEBDL"`, `"4K Blu-ray"`).
- **`enum class MediaEdition : std::uint8_t`** (`None = 0U`, `DirectorsCut`, `Extended`, `Unrated`, `Theatrical`, `Imax`, `Remastered`, `SpecialEdition`, `UltimateEdition`, `CollectorsEdition`, `Custom`)
  - Zero-heap `noexcept` `mediaEditionSlug(MediaEdition)` & `parseMediaEdition(std::string_view)`.
- **`isValidIsoDate(std::string_view)` (`noexcept`, zero-heap):** Validates `YYYY-MM-DD` (`1888..2150`, `01..12`, `01..31`) without regex.

### 3.2 Entities (`libs/MediaCore/MediaEntities.h`)
- **`Movie` additions** (all value-initialized with `{}` for 100% backward compatibility):
  - `std::string certification{};`
  - `std::vector<std::string> studios{};`
  - `std::vector<std::string> countries{};`
  - `std::vector<std::string> spokenLanguages{};`
  - `std::string premiered{};`
  - `std::string dateAdded{};`
  - `MediaEdition edition{MediaEdition::None};`
  - `std::string customEdition{};`
  - `MediaSource mediaSource{MediaSource::Unknown};`
  - `std::vector<std::string> writers{};`
  - `std::vector<std::string> producers{};`
  - `std::string trailerUrl{};`
  - `std::uint16_t top250{0U};`
  - `std::string note{};`
  - `bool lockData{false};`
  - `bool is3D{false};`
  - `bool isOffline{false};`
- **`TvShow` additions:**
  - `std::string certification{};`, `std::vector<std::string> studios{};`, `std::vector<std::string> countries{};`, `std::vector<std::string> spokenLanguages{};`, `std::string premiered{};`, `std::string dateAdded{};`, `std::string trailerUrl{};`, `std::string note{};`, `bool lockData{false};`.
- **`Episode` additions:**
  - `std::vector<std::string> directors{};`, `std::vector<std::string> writers{};`, `std::string dateAdded{};`, `MediaSource mediaSource{MediaSource::Unknown};`, `bool lockData{false};`.

### 3.3 Offline `*.disc` Stub & Filename Token Detection (`libs/FileCore` + `libs/MediaCore`)
- **`FileClassifier.cpp`:** Recognize `.disc` extension as `MediaFileKind::Video` (or dedicated helper `isDiscStubExtension(std::string_view) noexcept` — zero-heap) so `Avatar (2009).disc` indexes as a Movie with `isOffline = true` and `mediaSource = MediaSource::DiscStub`.
- **`MediaLibraryIndexer.cpp`:** Pure zero-regex ASCII token scan over filename/folder stem detecting:
  - `MediaSource`: `UHD.BluRay` / `2160p.BluRay` -> `UhdBluRay`, `BluRay` / `Blu-ray` / `BDRip` -> `BluRay`, `WEB-DL` / `WEBDL` -> `WebDl`, `WEBRip` -> `WebRip`, `DVDRip` / `DVD` -> `Dvd`, `HDTV` -> `Hdtv`, `.disc` -> `DiscStub`.
  - `MediaEdition`: `Director's Cut` / `Directors.Cut` -> `DirectorsCut`, `Extended` -> `Extended`, `Unrated` -> `Unrated`, `IMAX` -> `Imax`, `Remastered` -> `Remastered`, `Special.Edition` -> `SpecialEdition`, `Ultimate.Edition` -> `UltimateEdition`, `Theatrical` -> `Theatrical`.
  - `is3D`: `3D`, `HSBS`, `SBS`, `HOU`, `HTAB`, `MVC` (also set `true` when probed `TechInfo::stereo3D != Stereo3DFormat::None`).

### 3.4 NFO Codec & Schema Sync (`libs/MediaCore/NfoCodec.{h,cpp}` + `docs/protocols/nfo_schema.md`)
- **Write support across all 5 dialects (`Kodi`, `KodiLegacy`, `Jellyfin`, `Plex`, `MediaPortal`):**
  - `<mpaa>` (`certification`), repeatable `<studio>`, repeatable `<country>`, `<languages>` (comma-joined `spokenLanguages`), `<premiered>`, `<dateadded>`, `<edition>` (when `edition != None`), `<source>` (when `mediaSource != Unknown`), repeatable `<credits>` (`writers`), repeatable `<producer><name>...</name></producer>`, `<trailer>`, `<top250>` (when `1..250`), `<lockdata>true|false</lockdata>` (emitted whenever `movie.lockData || opts.lockData`), `<is3d>true</is3d>` (when `is3D`), `<note>`, `<offline>true</offline>` (when `isOffline`).
- **Parse support (dialect-agnostic):**
  - Parse all 16 tags cleanly (including `<certification>` alias for `<mpaa>`, `<network>` alias for `<studio>` on TV shows, `<writer>` alias for `<credits>`, `<producer>` flat text or nested `<name>`, `<top250>` clamped to `[0, 250]`, `<lockdata>` / `<is3d>` / `<offline>` boolean parsing).
- **Schema Spec Sync:** Update `docs/protocols/nfo_schema.md` in the same change (required by `AGENTS.md`).

### 3.5 Snapshot Persistence (`libs/MediaCore/CatalogSnapshotCodec.{h,cpp}`)
- Bump `CatalogSnapshotCodec::kFormatVersion` from `2U` to `3U` (retaining backward-compatible v2 decoding so existing snapshots load cleanly with default rich fields).
- Encode/decode all new `Movie`, `TvShow`, and `Episode` fields under bounded string/vector limits (`kMaxStringBytes`, `kMaxEntries`) and preserve trailing SHA-256 verification.
- Preserve rich user fields (`note`, `lockData`, `edition`, `mediaSource`, `certification`, `studios`, etc.) in `mergeMovies()` / `mergeShows()` during incremental rescans.

### 3.6 Scraper Merge & Lock Guard (`libs/ScraperCore/MetadataMerge.{h,cpp}`)
- Add `ScrapeFieldMask` flags: `certification`, `studios`, `countries`, `spokenLanguages`, `premiered`, `writers`, `producers`, `trailerUrl`, `top250`.
- **Lock Guard:** If `target.lockData == true`, `MetadataMerge::mergeMovie()` and `mergeTvShow()` return immediately with `fieldsUpdated = 0U` and `fieldsPreserved = mask.selectedCount()` so locked entities are never overwritten by scraping.
- Update `diffMovie()` and `diffTvShow()` to surface the new fields in both `ScrapeMatchDialog` (`tfm-gui`) and `ScrapePicker` (`tfm-tui`).

### 3.7 Inspector, Filter & Export Integration (`libs/MediaCore`)
- **`MediaInfoFormatter.cpp`:** Display Certification, Studios, Premiered, Edition, Media Source, Writers, Top 250, 3D, Offline, Locked, and Personal Note in the Inspector details pane (automatically reflected in both `tfm-gui` and `tfm-tui`).
- **`CatalogExporter.cpp`:** Include `certification`, `studios`, `edition`, `mediaSource`, `premiered`, `lockData` in JSON/CSV/HTML/Markdown exports (additive columns/keys).
- **`MediaFilter.{h,cpp}`:** Add optional `TriFilter isLocked`, `TriFilter is3D`, `TriFilter isOffline`, `std::string certification`, `std::string studio`, `MediaSource mediaSource`, `MediaEdition edition` + DSL tokens (`locked:yes`, `3d:yes`, `offline:yes`, `cert:pg-13`, `studio:warner`, `source:bluray`, `edition:imax`).

---

## 4. Safety, Compliance & Verification Plan

- **Zero-Qt Tier 1:** All changes live in `FileCore`, `MediaCore`, and `ScraperCore` with zero Qt dependencies.
- **MISRA C++:2023 / SEI CERT C++:** Strict IWYU (`<cstdint>`/`<cstddef>`, `std::` qualification), explicit `static_cast`, zero `std::regex`, zero-heap `noexcept` enum slug parsers/formatters (`ERR55-CPP`), function names `< 30` chars, `{}` on all `if` statements.
- **Edge-Case & MC/DC Unit Tests:**
  - `TestMediaValueObjects.cpp`: Zero-heap `ZeroHeapGuard` on `mediaSourceSlug`/`parseMediaSource`, `mediaEditionSlug`/`parseMediaEdition`, `isValidIsoDate` boundary dates (`1887`, `1888`, `2150`, `2151`, month `00`/`13`, day `00`/`32`, non-digits).
  - `TestNfoCodec.cpp`: Full round-trip of all 16 rich fields across all 5 dialects (`Kodi`, `KodiLegacy`, `Jellyfin`, `Plex`, `MediaPortal`), `<top250>` out-of-range clamp (`0`, `250`, `251`, `99999`), `<certification>`/`<network>`/`<writer>` aliases, and malformed/oversized input rejection.
  - `TestMediaLibraryIndexer.cpp`: `*.disc` offline stub indexing (`isOffline=true`, `mediaSource=DiscStub`), filename token detection (`UHD.BluRay`, `WEB-DL`, `Director's Cut`, `IMAX`, `3D.HSBS`).
  - `TestCatalogSnapshot.cpp`: v3 round-trip of all rich fields + v2 backward-compatible decode + `mergeMovies()` preserving `note`/`lockData`.
  - `TestScrapeMatch.cpp`: `lockData = true` blocks `MetadataMerge::mergeMovie()` / `mergeTvShow()` even under `OverwriteAll`; new fields merge & diff cleanly when unlocked.
  - `TestMediaFilter.cpp`: New DSL tokens (`locked:yes`, `3d:yes`, `offline:yes`, `source:bluray`, `edition:imax`, `cert:pg-13`, `studio:warner`).
  - Full `ctest --test-dir build -C RelWithDebInfo --output-on-failure` + all 4 static compliance scripts.
