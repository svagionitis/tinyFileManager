# tinyFileManager — Detailed Implementation Plan

## 1. Vision & Scope

**tinyFileManager** (`tfm`) is a cross-platform, modular C++17 file and media management suite inspired by [tinyMediaManager](https://www.tinymediamanager.org/) (`gitlab.com/tinyMediaManager/tinyMediaManager`).

Unlike tinyMediaManager (Java/Swing, media-only, single-node), `tinyFileManager` provides:
1. **Pure C++17 Core Libraries** (`libs/*`) with **zero Qt dependencies** and minimal external dependencies.
2. **Unified File + Media Management**: manages general files alongside rich media libraries (Movies, Movie Sets, TV Shows, Seasons, Episodes, Music/Artists/Albums/Songs, sidecars, artwork, subtitles, and Kodi/Plex/Jellyfin/Emby-compatible `.nfo` XML files).
3. **Pluggable Media Scrapers**: tinyMediaManager-style SPI (`IMetadataScraper`, `IMusicScraper`, `IArtworkScraper`, `ISubtitleScraper`, `ITrailerScraper`) with built-in video providers (**TMDb**, **TVDb**, **OMDb**, **IMDb**, **Rotten Tomatoes**, **Trakt.tv**, **next-episode.net**, **Wikipedia**, **Fanart.tv**), music/song providers (**MusicBrainz**, **Wikipedia**, **Discogs**, **Last.fm**, **TheAudioDB**), and a **Universal Meta-Scraper** that merges fields across providers.
4. **Multi-Transport Synchronization**: FreeFileSync-inspired 3-way catalog, metadata, sidecar, and file synchronization over pluggable `ISyncChannel` transports — **MQTT v3.1.1**, **Direct Local/USB/SMB/NFS Folder**, **Brokerless P2P TCP**, and **HTTP/WebDAV** — with deterministic conflict detection and non-destructive conflict resolution.
5. **Three Clients**:
   - **CLI (`tfm-cli`)**: headless automation, scripting, cron/daemon watch mode (zero Qt).
   - **TUI (`tfm-tui`)**: interactive terminal UI for SSH/headless servers and keyboard-driven workflows (zero Qt, cross-platform Windows + Linux).
   - **Qt6 Desktop GUI (`tfm-gui`)**: rich desktop interface modeled after tinyMediaManager's multi-tab workspace.

### tinyMediaManager Feature Mapping

| tinyMediaManager (Java) | tinyFileManager (C++17) | Notes |
| :--- | :--- | :--- |
| `org.tinymediamanager.core` (Data sources, Scanner, Renamer, Tasks) | `libs/FileCore` | Adds generic file management, SHA-256 hashing, `IFileSystem` mock seam |
| `org.tinymediamanager.core.movie` / `tvshow` / NFO / H2 DB | `libs/MediaCore` | Kodi/Jellyfin/Plex NFO XML, lightweight container probe, SQLite3 catalog |
| `org.tinymediamanager.scraper` + SPI Add-ons + Universal Scraper | `libs/ScraperCore` | C++17 SPI interfaces, TMDb/TVDb/OMDb/IMDb/RottenTomatoes/Trakt/next-episode.net/Fanart.tv, `MetaScraper`, rate limiter |
| *(Not in tMM)* | `libs/SyncCore` | Pluggable `ISyncChannel` (MQTT v3.1.1, Local/SMB folder, Direct P2P TCP, HTTP/WebDAV), FreeFileSync-inspired 3-way engine, conflicts |
| `org.tinymediamanager.ui` (Java Swing) | `libs/FileManagerQt` + `apps/gui-qt` | Qt6 Widgets + Model/View adapters strictly isolated from Core |
| *(Not in tMM)* | `apps/tui` (`tfm-tui`) | Interactive keyboard-driven Terminal UI (zero Qt, Linux + Windows) |
| `tinyMediaManagerCMD` / HTTP API | `apps/cli` (`tfm-cli`) | Headless CLI + watch/sync mode |

---

## 2. System Architecture

### ASCII Diagram: Tiered Modular Architecture

```
+-------------------------------------------------------------------------------+
|                       TINYFILEMANAGER LAYER BOUNDARIES                        |
|                                                                               |
|   [Tier 3: Clients]                                                           |
|       ├── apps/cli (tfm-cli)          [Zero Qt; links Tier 1 Core only]       |
|       ├── apps/tui (tfm-tui)          [Zero Qt; links Tier 1 Core only]       |
|       └── apps/gui-qt (tfm-gui)       [Qt6 Widgets; links Tier 2 Qt Adapter]  |
|                 │                                                             |
|                 ▼                                                             |
|   [Tier 2: Qt6 Adapter Layer]                                                 |
|       └── libs/FileManagerQt          [QObject facades, QAbstractItemModels]  |
|                 │                                                             |
|                 ▼                                                             |
|   [Tier 1: Core C++17 Libraries — STRICTLY ZERO QT]                           |
|       ├── libs/FileCore               [Scanner, Classifier, Hash, Renamer]    |
|       ├── libs/MediaCore              [Entities, NFO XML, Probe, SQLite3]     |
|       ├── libs/ScraperCore            [SPI, TMDb/TVDb/OMDb/Fanart, Meta]      |
|       └── libs/SyncCore               [ISyncChannel: MQTT/Folder/TCP/HTTP]    |
|                 │                                                             |
|                 ▼                                                             |
|   [Platform & Seam Layer]                                                     |
|       ├── IFileSystem  (std::filesystem POSIX / Win32)                        |
|       ├── ITransport   (POSIX Sockets / Winsock2 + TLS)                       |
|       ├── IHttpClient  (HTTPS over ITransport / OS TLS)                       |
|       └── ICatalogStore (Vendored SQLite3 Amalgamation)                       |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Dependency Graph

```mermaid
flowchart TD
    subgraph Tier3["Tier 3: Applications"]
        CLI["apps/cli (tfm-cli)"]
        TUI["apps/tui (tfm-tui)"]
        GUI["apps/gui-qt (tfm-gui Qt6)"]
    end

    subgraph Tier2["Tier 2: Qt6 Adapters"]
        QT["libs/FileManagerQt"]
    end

    subgraph Tier1["Tier 1: Core Libraries (Zero Qt, Pure C++17)"]
        FC["libs/FileCore"]
        MC["libs/MediaCore"]
        SC["libs/ScraperCore"]
        SY["libs/SyncCore"]
    end

    subgraph Platform["OS & Minimal Dependencies"]
        FS["std::filesystem (Linux/Win32)"]
        NET["POSIX Sockets / Winsock2 + OpenSSL/Schannel"]
        SQL["Vendored SQLite3 Amalgamation"]
    end

    CLI --> FC & MC & SC & SY
    TUI --> FC & MC & SC & SY
    GUI --> QT
    QT --> FC & MC & SC & SY

    MC --> FC
    SC --> MC
    SY --> FC & MC

    FC --> FS
    MC --> SQL
    SC --> NET
    SY --> NET
```

---

## 3. Minimal External Dependency Policy

Every external dependency is hidden behind a pure C++17 interface in `.cpp` translation units so public Core headers expose **zero third-party types**.

| Capability | Choice | Rationale |
| :--- | :--- | :--- |
| **Filesystem, Threading, Time** | C++17 STL (`<filesystem>`, `<thread>`, `<chrono>`) | Zero external dependencies; portable Linux + Windows. |
| **Local Catalog DB** | SQLite3 amalgamation (`third_party/sqlite3/`) | Single `.c`/`.h` public-domain file, zero external link deps, ACID transactions, FTS5 search. |
| **Hashing (SHA-256)** | Built-in C++17 SHA-256 in `libs/FileCore` | ~200 LOC, zero dependency, deterministic, fuzzable. |
| **XML (Kodi `.nfo`)** | Built-in bounded-depth XML reader/writer (or vendored `pugixml`) | Zero external deps if built-in; strict recursion depth limit, zero `std::regex`. |
| **JSON (Scrapers & Sync)** | Built-in bounded-depth JSON parser/writer (or `nlohmann/json` single-header) | Strict depth/size caps on untrusted scraper/MQTT payloads. |
| **MQTT v3.1.1** | Built-in `MqttCodec` + `MqttClient` in `libs/SyncCore` | Zero external MQTT dependency; `noexcept` zero-heap framing; byte-exact `MockTransport` testing & libFuzzer support. |
| **TLS / HTTPS** | OpenSSL (`libssl`/`libcrypto`) on Linux; Schannel or OpenSSL on Windows | Required for HTTPS scraper APIs (TMDb, TVDb) and `mqtts://`. Abstracted behind `ITransport` and `IHttpClient`. |
| **Media Probing** | Built-in lightweight MKV/MP4/AVI header probe + optional `ffprobe`/`libmediainfo` adapter | Core builds with zero FFmpeg/MediaInfo dependency; optional adapter unlocks deep codec metadata. |
| **Testing** | GoogleTest (`GTest`) | Standard CTest integration; disabled when `TFM_BUILD_TESTS=OFF`. |
| **TUI** | Built-in VT100/ANSI renderer (or optional `FTXUI`, MIT, pure C++17) | Strictly isolated to `apps/tui`; zero Qt/ncurses deps; works over SSH and Windows Terminal (`-DTFM_BUILD_TUI=ON/OFF`). |
| **GUI** | Qt6 (`Core`, `Gui`, `Widgets`) | Strictly isolated to `libs/FileManagerQt` and `apps/gui-qt`; disabled via `-DTFM_ENABLE_QT=OFF`. |

---

## 4. Cross-Platform Support Matrix (Windows & Linux)

All Core libraries (`libs/*`), CLI (`tfm-cli`), and Qt6 GUI (`tfm-gui`) target **Windows 10/11 (x64)** and **Linux (x64/arm64)** as first-class platforms. Platform-specific code is strictly isolated behind seam interfaces (`IFileSystem`, `ITransport`, `IHttpClient`).

| Concern | Linux (POSIX) | Windows (Win32 / MSVC) | Core Abstraction / Mitigation |
| :--- | :--- | :--- | :--- |
| **Compilers & Flags** | GCC 13+, Clang 17+ (`-Wall -Wextra -pedantic -Werror -Wconversion`) | MSVC 2022 (`/W4 /WX /we4365 /utf-8 /permissive-`) | `cmake/CompilerFlags.cmake` |
| **Filesystem & UTF-8** | Native UTF-8 paths; case-sensitive | UTF-16 Win32 APIs (`wchar_t`); case-preserving/insensitive; `MAX_PATH` | `LocalFileSystem` normalizes UTF-8 (`std::filesystem::u8path`), strips/checks case collisions, uses Win32 extended-length prefix when needed |
| **Atomic File Replace** | `rename(tmp, dst)` (atomic on same mount) | `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING \| MOVEFILE_WRITE_THROUGH)` | `IFileSystem::writeAtomic` / `renameFile` |
| **Filename Sanitization** | Reject `/` and NUL | Reject `<>:"/\|?*`, trailing dots/spaces, reserved names (`CON`, `NUL`, `PRN`, `AUX`, `COM1`–`COM9`, `LPT1`–`LPT9`) | `RenamerEngine` sanitizes for lowest-common-denominator portability across synced Windows/Linux peers |
| **TCP Sockets** | POSIX BSD sockets (`<sys/socket.h>`, `poll`) | Winsock2 (`<winsock2.h>`, `WSAPoll`, RAII `WSAStartup`) | `PosixTcpTransport` / `Win32TcpTransport` behind `ITransport` |
| **TLS / HTTPS** | OpenSSL (`libssl`, `libcrypto`) | OpenSSL (via `vcpkg.json`) or Win32 Schannel | `TlsTransport` / `IHttpClient` |
| **Terminal I/O (TUI)** | POSIX `termios` + `SIGWINCH` + ANSI/VT100 | Win32 Console API (`ENABLE_VIRTUAL_TERMINAL_PROCESSING`) | `ITerminal` seam in `apps/tui` (or FTXUI) |
| **Config & Cache Paths** | XDG (`$XDG_CONFIG_HOME/tfm`, `$XDG_CACHE_HOME/tfm`) | `%APPDATA%/tfm`, `%LOCALAPPDATA%/tfm` | `PlatformPaths` helper in `libs/FileCore` |
| **CI & Packaging** | `ci-verification.yml` (GCC, Clang, ASan/UBSan/TSan); `.deb` / `.tar.gz` | `windows-msvc.yml` (MSVC Debug/Release + Qt6); `.zip` / NSIS installer | CMake + CPack |

---

## 5. Repository Layout

Per `.agents/rules/architecture.md`, headers (`.h`) and implementations (`.cpp`) are strictly **co-located** in each library directory.

```text
tinyFileManager/
├── CMakeLists.txt                  # Root CMake, options (TFM_ENABLE_QT, TFM_BUILD_CLI, TFM_BUILD_TESTS, TFM_ENABLE_FUZZING)
├── cmake/
│   ├── CompilerFlags.cmake         # -Wall -Wextra -pedantic -Werror, /W4 /WX, hardening, ASan/UBSan/TSan
│   └── Dependencies.cmake          # SQLite3, OpenSSL/TLS, optional Qt6, GTest
├── third_party/
│   └── sqlite3/                    # Vendored SQLite3 amalgamation (sqlite3.c, sqlite3.h)
├── libs/
│   ├── FileCore/                   # Tier 1: Scanner, Classifier, Hash, Renamer, TaskScheduler, IFileSystem
│   ├── MediaCore/                  # Tier 1: Entities, NfoCodec, IMediaProbe, SqliteCatalogStore
│   ├── ScraperCore/                # Tier 1: Scraper SPI, IHttpClient, TMDb, TVDb, OMDb, Fanart, MetaScraper
│   ├── SyncCore/                   # Tier 1: ISyncChannel (MQTT/Folder/TCP/HTTP), SyncEngine, ConflictResolver
│   └── FileManagerQt/              # Tier 2: Qt6 QObject facades & QAbstractTableModel adapters
├── apps/
│   ├── cli/                        # Tier 3: tfm-cli (zero Qt)
│   ├── tui/                        # Tier 3: tfm-tui (interactive Terminal UI, zero Qt)
│   └── gui-qt/                     # Tier 3: tfm-gui (Qt6 desktop application)
├── tests/
│   ├── TestSupport/                # MockFileSystem, MockHttpClient, MockTransport, fixture loaders
│   ├── FileCoreTests/
│   ├── MediaCoreTests/
│   ├── ScraperCoreTests/
│   ├── SyncCoreTests/
│   ├── FileManagerQtTests/
│   └── fuzzing/                    # libFuzzer harnesses + seed corpora + dictionaries
├── scripts/                        # Build.ps1, build.sh, ci_sanitize_runner.sh, verification scripts
├── docs/
│   ├── implementation_plan.md      # This document
│   └── protocols/
│       ├── mqtt_sync_v1.md         # MQTT topic & payload wire specification
│       ├── sync_transports_v1.md   # LocalFolder, DirectTcp (PeerFrameCodec) & HTTP/WebDAV sync spec
│       └── nfo_schema.md           # Supported Kodi/Jellyfin/Plex NFO XML subset
└── .github/workflows/
    ├── ci-verification.yml         # Static audit, GCC, Clang, ASan/UBSan, TSan
    ├── windows-msvc.yml            # MSVC 2022 Debug/Release + Qt6
    └── fuzzing.yml                 # libFuzzer continuous regression
```

---

## 6. Detailed Subsystem Specifications

### 6.1 `libs/FileCore` (Namespace: `tfm::file`)

**Responsibilities:** Cross-platform filesystem abstraction, recursive data-source scanning, media/generic file classification, SHA-256 content hashing, token-based renaming/organization, and bounded background task execution.

**Core Value Objects (`FileValueObjects.h`):**
- `RelativePath`: normalized POSIX-separator path relative to a data source root; rejects `..` traversal, null bytes, and leading root slashes on construction.
- `ContentHash`: 32-byte `std::array<std::uint8_t, 32>` SHA-256 digest with hex formatting and `isZero()` check.
- `FileSize`: explicit `std::uint64_t` byte count.
- `FileTimestamp`: explicit `std::int64_t` UTC epoch milliseconds.
- `MediaFileKind` (`enum class : std::uint8_t`): `Video`, `Audio`, `Subtitle`, `Artwork`, `Nfo`, `Trailer`, `Sample`, `Document`, `Archive`, `Other`.

**Key Components:**
- `IFileSystem`: abstract seam (`exists`, `listDir`, `stat`, `readBytes`, `writeAtomic`, `renameFile`, `removeFile`, `createDirs`) with `LocalFileSystem` (C++17 `<filesystem>`) and `MockFileSystem` (in-memory tree for tests).
- `FileClassifier`: `noexcept` zero-heap extension and filename heuristic classifier (e.g., `-trailer`, `-sample`, `poster.jpg`, `fanart.jpg`, `.en.srt`, `movie.nfo`, `S01E02` detection).
- `FileScanner`: traverses configured data sources, respects ignore globs (`.tfmignore`, hidden folders), groups primary media files with sidecars, and detects added/modified/deleted entries.
- `ContentHasher`: incremental streaming SHA-256 (fixed 64 KiB stack/reused buffer, cancelable).
- `RenamerEngine`:
  - Token grammar (e.g., `${title}`, `${year}`, `${resolution}`, `${codec}`, `${season:02}`, `${episode:02}`, `${ext}`) parsed via a hand-written state machine (no `std::regex`).
  - **Dry-run preview**: produces an immutable `RenamePlan` listing every primary file + coupled sidecar move before touching disk.
  - **Path safety**: sanitizes OS-illegal characters (`<>:"/\|?*` on Windows, NUL/control chars), prevents overwrites/collisions, and performs rollback on partial failure.
- `TaskScheduler`: bounded worker thread pool with priority queue, cooperative `CancelToken`, and progress callbacks (`TaskProgress`).

---

### 6.2 `libs/MediaCore` (Namespace: `tfm::media`)

**Responsibilities:** Rich media domain models, Kodi/Plex/Jellyfin/Emby `.nfo` XML serialization, technical media info probing, and SQLite3 catalog persistence.

**Domain Entities (`MediaEntities.h`):**
- `DataSource`: root directory, `DataSourceKind` (`GenericFiles`, `Movies`, `TvShows`, `Music`), scan/sync policy.
- `MediaFile`: `RelativePath`, `MediaFileKind`, `FileSize`, `FileTimestamp`, `ContentHash`, `TechInfo` (container, video codec, width, height, fps, audio codec, audio channels, sample rate Hz, bitrate kbps, duration ms).
- `Movie`: `MediaId`, `title`, `originalTitle`, `sortTitle`, `ReleaseYear`, `tagline`, `plot`, `runtimeMin`, `RatingScore` map (IMDb, TMDb, user), `genres`, `tags`, `ExternalId` map, `cast` (`Person`), `directors`, `movieSetId`, primary + sidecar `MediaFile` list, `artwork` map, `watched` flag.
- `MovieSet`: `MediaId`, `name`, `overview`, `ExternalId`, `artwork` map, ordered `Movie` IDs.
- `TvShow` -> `Season` -> `Episode`: hierarchical TV library with `seasonNumber`, `episodeNumber`, `airedDate`, multi-episode file support, per-show/season/episode `.nfo` and artwork.
- `Artist` -> `Album` -> `Song`: hierarchical music library with `trackNumber`, `discNumber`, `durationSec`, `albumArtist`, `genres`, `ReleaseYear`, `ExternalId` (MusicBrainz/Discogs), embedded tag/probe metadata (FLAC/MP3/ID3v2/Ogg), cover art, and Kodi `artist.nfo` / `album.nfo` support.
- `GenericFileEntry`: non-media file record with custom tags, notes, `ContentHash`, and sync metadata.

**Key Components:**
- `NfoCodec`: reads/writes Kodi-compatible `movie.nfo`, `tvshow.nfo`, `season.nfo`, `<episode>.nfo`, `artist.nfo`, and `album.nfo` XML files. Enforces explicit recursion depth bound (max depth 32) and payload size cap (max 4 MiB). Preserves unknown XML tags on round-trip where practical.
- `IMediaProbe`: extracts `TechInfo` from binary media files.
  - `BuiltinMediaProbe`: zero-dependency container header reader for Matroska/EBML (`.mkv`), ISO BMFF (`.mp4`/`.m4v`), and audio headers (FLAC `STREAMINFO`/Vorbis comments, MP3 ID3v2/frame header) for resolution/duration/sample rate/codec.
  - `ExternalProbeAdapter` (optional): invokes `ffprobe` or `libmediainfo` if enabled.
- `ICatalogStore` & `SqliteCatalogStore`:
  - Uses vendored SQLite3 in WAL mode with foreign keys enabled and parameterized prepared statements only.
  - Versioned schema migrations (`schema_version` table).
  - Full-text search (FTS5) over titles, plots, actors, tags, and filenames.

---

### 6.3 `libs/ScraperCore` (Namespace: `tfm::scraper`)

**Responsibilities:** Pluggable metadata, artwork, subtitle, and trailer scrapers modeled directly after tinyMediaManager's SPI and Universal Meta-Scraper.

### ASCII Diagram: Scraper SPI & Universal Meta-Scraper

```
+-------------------------------------------------------------------------------+
|                       SCRAPER SPI & META-SCRAPER PIPELINE                     |
|                                                                               |
|   ScraperQuery (title, year, ExternalId, LanguageCode, MediaKind)             |
|         │                                                                     |
|         ▼                                                                     |
|   [MetaScraper] (Field-level provider priority: e.g., TMDb -> IMDb -> RT)     |
|         ├──► [TmdbScraper]            (IMetadataScraper + IArtworkScraper)    |
|         ├──► [TvdbScraper]            (IMetadataScraper + IArtworkScraper)    |
|         ├──► [OmdbScraper]            (IMetadataScraper: IMDb/RT ratings)     |
|         ├──► [ImdbScraper]            (IMetadataScraper: JSON-LD / ratings)   |
|         ├──► [RottenTomatoesScraper]  (IMetadataScraper: critic/audience)     |
|         ├──► [TraktScraper]           (IMetadataScraper: Trakt v2 API)        |
|         ├──► [NextEpisodeScraper]     (IMetadataScraper: TV air-date/status)  |
|         ├──► [WikipediaScraper]       (IMetadataScraper + IMusicScraper)      |
|         ├──► [MusicBrainzScraper]     (IMusicScraper: WS/2 + CoverArtArchive) |
|         ├──► [DiscogsScraper]         (IMusicScraper: releases & tracklists)  |
|         ├──► [LastFmScraper]          (IMusicScraper: bios, tags, track info) |
|         ├──► [TheAudioDbScraper]      (IMusicScraper + IArtworkScraper)       |
|         └──► [FanartScraper]          (IArtworkScraper: clearlogo, banner)    |
|                 │                                                             |
|                 ▼                                                             |
|   [RateLimiter] ──► [ResponseCache] ──► [IHttpClient] (TLS / MockHttpClient)  |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Scraper Request Flow

```mermaid
sequenceDiagram
    participant App as CLI / GUI
    participant Meta as MetaScraper
    participant Prov as Provider (TMDb/TVDb/OMDb)
    participant RL as RateLimiter
    participant Cache as ResponseCache
    participant HTTP as IHttpClient

    App->>Meta: search(ScraperQuery)
    Meta->>Prov: search(query)
    Prov->>Cache: lookup(cacheKey)
    alt Cache Hit
        Cache-->>Prov: cached JSON
    else Cache Miss
        Prov->>RL: acquireSlot(scraperId)
        RL-->>Prov: granted
        Prov->>HTTP: get(url, headers)
        HTTP-->>Prov: HttpResponse (bounded body)
        Prov->>Cache: store(cacheKey, body, ttl)
    end
    Prov-->>Meta: vector<SearchResult> (ranked by MatchScore)
    Meta-->>App: merged results
```

**Interfaces (SPI):**
- `IScraperProvider`: `id()`, `displayName()`, `capabilities()`, `configure(ScraperConfig)`.
- `IMetadataScraper`: `search(ScraperQuery)`, `fetchDetails(ExternalId, LanguageCode)`.
- `IArtworkScraper`: `fetchArtwork(ExternalId, ArtworkKind, LanguageCode)`.
- `ISubtitleScraper`: `searchSubtitles(SubtitleQuery)`, `downloadSubtitle(...)`.
- `ITrailerScraper`: `fetchTrailers(ExternalId, LanguageCode)`.
- `ScraperRegistry`: registers built-in scrapers and optional dynamic plugins (future phase).
- `MetaScraper`: lets users map fields independently (e.g., plot/cast from TMDb, ratings from OMDb, clearlogo/fanart from Fanart.tv), mirroring tinyMediaManager's Universal Scraper.
- `IHttpClient`: HTTPS GET/POST abstraction with strict response body cap (e.g., 16 MiB for JSON, configurable for artwork downloads), timeout enforcement, and `MockHttpClient` for deterministic offline tests. API keys are never written to logs.

---

### 6.4 `libs/SyncCore` (Namespace: `tfm::sync`)

**Responsibilities:** Cross-node and folder-to-folder file, catalog, and sidecar synchronization using a FreeFileSync-inspired 3-way engine (`SyncStateDb`, `SyncPlanner`, `ConflictResolver`, `SyncEngine`) decoupled from the wire via a pluggable `ISyncChannel` seam.

**Supported Transports (`ISyncChannel`):**
- **`MqttSyncChannel` (MQTT v3.1.1 Broker):** Event-driven multi-node pub/sub over `ITransport` (TCP / `mqtts://`). Best for real-time catalog deltas, `.nfo`, subtitles, artwork, and small files (`<= maxInlineFileBytes`, default `64 MiB`). See [mqtt_sync_v1.md](protocols/mqtt_sync_v1.md).
- **`LocalFolderSyncChannel` (Direct Filesystem / USB / Mounted SMB & NFS):** Classic FreeFileSync folder-to-folder sync over `FileCore::IFileSystem` with zero broker/server and native multi-GB media support + zero-copy `renameFile` moves.
- **`DirectTcpSyncChannel` (Brokerless LAN Peer-to-Peer TCP):** Direct peer-to-peer sync over `ITransport` using a zero-heap `noexcept` 16-byte framed binary protocol (`PeerFrameCodec` with CRC32) for arbitrary-size files without running a broker.
- **`HttpSyncChannel` (HTTP/1.1 REST / WebDAV-lite):** Firewall-friendly `GET`/`PUT`/`MOVE`/`DELETE` sync over `ITransport` against a NAS WebDAV or HTTP sync endpoint. See [sync_transports_v1.md](protocols/sync_transports_v1.md).

### ASCII Diagram: MQTT Synchronization Protocol

```
+-------------------------------------------------------------------------------+
|                       MQTT SYNCHRONIZATION ARCHITECTURE                       |
|                                                                               |
|   Node A (Desktop / NAS)                   Node B (Laptop / HTPC)             |
|   ┌─────────────────────┐                 ┌─────────────────────┐             |
|   │ FileScanner + DB    │                 │ FileScanner + DB    │             |
|   │   ↓ local change    │                 │   ↑ apply delta     │             |
|   │ SyncEngine          │                 │ SyncEngine          │             |
|   │   ↓ publish QoS 1   │                 │   ↑ subscribe QoS 1 │             |
|   │ MqttClient + Codec  │                 │ MqttClient + Codec  │             |
|   └──────────┬──────────┘                 └──────────▲──────────┘             |
|              │                                       │                        |
|              └────────► [ MQTT Broker (TLS) ] ───────┘                        |
|                         Topics:                                               |
|                         • tfm/v1/<lib>/presence/<nodeId>  (LWT, Retained)     |
|                         • tfm/v1/<lib>/manifest/<nodeId>  (Catalog snapshot)  |
|                         • tfm/v1/<lib>/delta/<nodeId>     (Create/Mod/Del)    |
|                         • tfm/v1/<lib>/chunk/<sha256>/<n> (Chunked transfer)  |
|                         • tfm/v1/<lib>/ack/<nodeId>       (Transfer ACKs)     |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Sync & Conflict Resolution State Machine

```mermaid
stateDiagram-v2
    [*] --> Disconnected
    Disconnected --> Connecting: connect(brokerCfg)
    Connecting --> Subscribing: CONNACK (0x00)
    Connecting --> Disconnected: Error / Backoff
    Subscribing --> Reconciling: SUBACK
    Reconciling --> Synced: Manifests Match
    Reconciling --> Transferring: Missing Chunks / Deltas
    Transferring --> Synced: All Hashes Verified
    Reconciling --> Conflict: Divergent Revision & Hash
    Conflict --> Synced: Policy Applied (KeepBoth / LocalWins / RemoteWins)
    Synced --> Transferring: Local or Remote Delta
    Synced --> Disconnected: Disconnect / KeepAlive Timeout
```

**Key Components:**
- `ITransport`: cross-platform byte stream (`PosixTcpTransport`, `Win32TcpTransport`, `TlsTransport`, `MockTransport`).
- `MqttCodec`: pure C++17 MQTT v3.1.1 packet encoder/decoder (`CONNECT`, `CONNACK`, `PUBLISH` QoS 0/1, `PUBACK`, `SUBSCRIBE`, `SUBACK`, `UNSUBSCRIBE`, `PINGREQ`, `PINGRESP`, `DISCONNECT`).
  - Header & variable-length remaining-length decoder is `noexcept` with **zero heap allocations** (CERT ERR55-CPP) and strict overflow checks (MISRA 7.0.6 / INT31-C).
- `MqttClient`: session management, keep-alive pings, Last Will and Testament (LWT) presence, exponential reconnect backoff, bounded outbound QoS 1 inflight queue.
- `SyncEngine`:
  - Computes catalog diff by comparing `(RelativePath, SyncRevision, ContentHash)`.
  - Validates every incoming `RelativePath` to block path traversal (`..` / absolute paths).
  - Writes received files to `.tfm-tmp-<hash>` and atomically renames only after full SHA-256 verification.
- `ConflictResolver`: deterministic policies (`KeepBoth` default — saves `<name>.conflict-<nodeId>.<ext>`, `LocalWins`, `RemoteWins`, `NewestMtime`, `ManualQueue`).

---

### 6.5 `libs/FileManagerQt` (Tier 2 — Qt6 Adapter)

- Strictly isolates all Qt6 headers (`<QObject>`, `<QAbstractTableModel>`, `<QSortFilterProxyModel>`, `<QPixmap>`).
- `FileManagerController` (`QObject`): owns Tier 1 services, dispatches background tasks to `FileCore::TaskScheduler`, marshals progress/completion events onto the Qt GUI thread via `QMetaObject::invokeMethod`.
- Table/Tree Models: `FileTableModel`, `MovieTableModel`, `TvShowTreeModel`, `TaskListModel`, `SyncConflictModel`.
- `ArtworkCache`: async disk/memory thumbnail loader for smooth scrolling.

---

### 6.6 `apps/cli` (`tfm-cli` — Tier 3, Zero Qt)

Headless command-line client linking only Tier 1 Core libraries:
- `tfm-cli init <dir> [--type files|movies|tvshows]`
- `tfm-cli scan [<source>] [--hash] [--probe]`
- `tfm-cli scrape [--provider tmdb|tvdb|omdb|meta] [--lang en] [--interactive|--auto]`
- `tfm-cli nfo <read|write|validate> [<path>]`
- `tfm-cli rename [--template "..."] [--dry-run|--apply]`
- `tfm-cli sync <once|watch|status|conflicts> [--transport mqtt|folder|tcp|http] [--target <uri-or-path>]`
- Supports `--json` output for scripting and deterministic exit codes (`0` OK, `1` error, `2` usage, `3` sync conflict).

---

### 6.7 `apps/tui` (`tfm-tui` — Tier 3, Interactive Terminal UI, Zero Qt)

Keyboard-driven terminal workspace linking only Tier 1 Core libraries (ideal for NAS/headless Linux servers over SSH and Windows Terminal):
- **Pane Layout**:
  - Top tab bar: `Files`, `Movies`, `TV Shows`, `Music`, `Sync`, `Tasks`.
  - Split view: filterable/sortable item list on the left; metadata/NFO/tech-info inspector on the right.
  - Bottom status bar: active background task progress, MQTT connection indicator, keybinding hints (`/` filter, `s` scrape, `r` rename preview, `y` sync, `q` quit).
- **Interactive Modals**:
  - *Scrape Candidate Picker*: rank-ordered results with `MatchScore` and year.
  - *Renamer Dry-Run Diff*: old vs. new paths before applying.
  - *Sync Conflict Resolver*: pick `KeepBoth`, `LocalWins`, or `RemoteWins` per conflict.
- **Testability**: UI state machine and layout rendering decoupled from raw terminal I/O via `ITerminal` / virtual screen buffer for deterministic unit tests.

---

### 6.8 `apps/gui-qt` (`tfm-gui` — Tier 3, Qt6 Desktop GUI)

Inspired by tinyMediaManager's layout:
- **Left Navigation Rail**: Files, Movies, Movie Sets, TV Shows, Music, Sync Status, Settings.
- **Center Table / Tree View**: sortable, filterable list (search bar, missing metadata/artwork filter, watched/unwatched filter, genre/year facets).
- **Right Inspector Panel**: tabs for Overview/Details, Cast & Crew, Media Files & Technical Info, Artwork Gallery (Poster/Fanart/Banner/Clearlogo), and Raw NFO Preview.
- **Dialogs**:
  - *Scrape Search & Match Chooser* (shows candidates with `MatchScore`, year, poster thumbnail).
  - *Renamer Preview Dialog* (side-by-side old vs. new paths, collision warnings, dry-run diff).
  - *Multi-Transport Sync & Conflict Resolver* (Local Folder / MQTT / Direct TCP / HTTP transports, pending transfers, conflict diff actions).
- **Bottom Status Bar**: live background task progress, cancel button, MQTT connection indicator.

---

## 7. Phased Implementation Roadmap (Verifiable Goals)

### Phase 0 — Build System, Hardening & Test Infrastructure ([phase0_implementation_plan.md](phase0_implementation_plan.md)) — *Done*
- **Deliverables:**
  - Root `CMakeLists.txt`, `cmake/CompilerFlags.cmake`, `cmake/Dependencies.cmake`.
  - Vendored `third_party/sqlite3/`.
  - `tests/TestSupport/` (`MockFileSystem`, `MockHttpClient`, `MockTransport`).
  - Helper scripts in `scripts/` (`Build.ps1`, `build.sh`, `ci_sanitize_runner.sh`).
- **Verify:**
  - `cmake -B build -DTFM_ENABLE_QT=OFF -DTFM_BUILD_TESTS=ON -DWARNINGS_AS_ERRORS=ON` configures cleanly on Linux and Windows.
  - `ctest --test-dir build --output-on-failure` passes with 0 warnings.

### Phase 1 — `libs/FileCore` (Core File Engine & Renamer) ([phase1_implementation_plan.md](phase1_implementation_plan.md)) — *Done*
- **Deliverables:**
  - Value objects (`RelativePath`, `ContentHash`, `FileSize`, `MediaFileKind`).
  - `IFileSystem` + `LocalFileSystem`, `FileClassifier`, `FileScanner`, `ContentHasher` (SHA-256).
  - `RenamerEngine` (template parser, dry-run `RenamePlan`, sidecar coupling, rollback).
  - `TaskScheduler` (bounded worker pool + cancellation).
  - `tests/FileCoreTests/` (unit, boundary, path-traversal, concurrency tests).
- **Verify:**
  - `ctest --test-dir build -R FileCore --output-on-failure` passes 100%.
  - `TestFileClassifierZeroHeap` confirms 0 heap allocations in `noexcept` classification path.
  - ASan, UBSan, TSan, and `verify_iwyu_cstdint.py --strict libs/FileCore` pass with 0 findings.

### Phase 2 — `libs/MediaCore` (Entities, Kodi NFO, Probe & SQLite Catalog) ([phase2_implementation_plan.md](phase2_implementation_plan.md)) — *Done*
- **Deliverables:**
  - Domain entities (`Movie`, `MovieSet`, `TvShow`, `Season`, `Episode`, `Artist`, `Album`, `Song`, `MediaFile`, `Person`).
  - `NfoCodec` (bounded-depth Kodi XML parser/writer for Movie, TvShow, Episode, Artist, Album) + `docs/protocols/nfo_schema.md`.
  - `IMediaProbe` + `BuiltinMediaProbe` (MKV/MP4 video + FLAC/MP3 audio header parser).
  - `SqliteCatalogStore` (WAL mode, migrations, FTS5 search across movies and songs).
  - `tests/MediaCoreTests/` (NFO round-trip, malformed XML depth/size limits, in-memory SQLite CRUD/FTS tests).
- **Verify:**
  - `ctest --test-dir build -R MediaCore --output-on-failure` passes 100%.
  - ASan/UBSan and IWYU checks pass with 0 findings.

### Phase 3 — `libs/ScraperCore` (Scraper SPI, Providers & Meta-Scraper) ([phase3_implementation_plan.md](phase3_implementation_plan.md)) — *Done*
- **Deliverables:**
  - SPI interfaces (`IMetadataScraper`, `IMusicScraper`, `IArtworkScraper`, `ISubtitleScraper`, `ITrailerScraper`).
  - `IHttpClient` + cross-platform HTTPS client (OpenSSL/Schannel) + `RateLimiter` + `ResponseCache`.
  - Bounded-depth JSON parser.
  - Built-in video providers: `TmdbScraper`, `TvdbScraper`, `OmdbScraper`, `ImdbScraper`, `RottenTomatoesScraper`, `TraktScraper`, `NextEpisodeScraper`, `WikipediaScraper`, `FanartScraper`.
  - Built-in music/song providers (Phase 3B): `WikipediaScraper` (artist/album/song), `MusicBrainzScraper`, `DiscogsScraper`, `LastFmScraper`, `TheAudioDbScraper`.
  - `MetaScraper` (configurable per-field provider priority for Movies, TV Shows, Artists, Albums, and Songs).
  - `tests/ScraperCoreTests/` using recorded JSON fixtures via `MockHttpClient`.
- **Verify:**
  - `ctest --test-dir build -R ScraperCore --output-on-failure` passes 100% offline.
  - Security audit confirms API keys never appear in logs and malformed JSON is rejected cleanly.

### Phase 4 — `libs/SyncCore` (Multi-Transport & FreeFileSync-Inspired Sync Engine) ([phase4_implementation_plan.md](phase4_implementation_plan.md)) — *Done*
- **Deliverables:**
  - Pluggable `ISyncChannel` seam + `ITransport` (`TcpTransport` POSIX/Winsock2 + `MockTransport`).
  - Four built-in transports: `MqttSyncChannel` (`MqttCodec` zero-heap `noexcept` + `MqttClient`), `LocalFolderSyncChannel` (local/USB/SMB/NFS via `IFileSystem`), `DirectTcpSyncChannel` (`PeerFrameCodec` zero-heap `noexcept` + CRC32), and `HttpSyncChannel` (HTTP/1.1 REST / WebDAV-lite).
  - Specs: [mqtt_sync_v1.md](protocols/mqtt_sync_v1.md) and [sync_transports_v1.md](protocols/sync_transports_v1.md).
  - FreeFileSync-inspired `SyncStateDb` (3-way baseline), `SyncPlanner` (`TwoWay`/`Mirror`/`Update` + SHA-256 move detection), `ConflictResolver`, and transport-agnostic `SyncEngine` (fail-safe atomic copy, `.tfm-versions/` versioning).
  - `tests/SyncCoreTests/` (fragmented packet replay via `MockTransport`, zero-heap codec tests for MQTT & `PeerFrameCodec`, HTTP/WebDAV fault tests, folder-to-folder & two-node simulated sync, move detection & conflict resolution).
- **Verify:**
  - `ctest --test-dir build -R SyncCore --output-on-failure` passes 100%.
  - TSan, ASan, UBSan pass under concurrent publish/receive stress.

### Phase 5 — `apps/cli` (`tfm-cli`) & `apps/tui` (`tfm-tui`) ([phase5_implementation_plan.md](phase5_implementation_plan.md)) — *Done*
- **Deliverables:**
  - `apps/cli` (`CliCore` + `tfm-cli`): Subcommand parser (`init`, `scan`, `scrape`, `nfo`, `rename`, `sync`, `help`, `version`), config loader (`tfm.json`), table & `--json` output, deterministic exit codes (`0`/`1`/`2`/`3`), CLI integration tests.
  - `apps/tui` (`TuiCore` + `tfm-tui`): Interactive split-pane Terminal UI (`Files`, `Movies`, `TV Shows`, `Music`, `Sync`, `Tasks` views), keyboard navigation, `/` filter, scrape picker, renamer dry-run preview, sync conflict resolver, cross-platform POSIX `termios` + Win32 VT100 `NativeTerminal`, and `VirtualScreen` state-machine tests.
- **Verify:**
  - Both `tfm-cli` and `tfm-tui` build with `-DTFM_ENABLE_QT=OFF` on Linux and Windows and pass all CLI/TUI tests.

### Phase 6 — `libs/FileManagerQt` & `apps/gui-qt` (`tfm-gui`) ([phase6_implementation_plan.md](phase6_implementation_plan.md)) — *Done*
- **Deliverables:**
  - `libs/FileManagerQt`: `FileManagerController`, table/tree models (`Files`, `Movies`, `TV Shows`, `Music`, `Tasks`, `Sync Conflicts`), bounded LRU `ArtworkCache`.
  - `apps/gui-qt`: Main window, Files/Movies/MovieSets/TVShows/Music views, Metadata Inspector, Artwork Gallery, Renamer Preview Dialog, Scraper Search Dialog, Multi-Transport Sync & Conflict Dialog.
  - `tests/FileManagerQtTests/` (headless Qt Test with `QT_QPA_PLATFORM=offscreen`).
- **Verify:**
  - Builds cleanly on Linux and Windows MSVC with Qt6 (`-DTFM_ENABLE_QT=ON`).
  - Offscreen Qt model/controller tests pass under CTest.

### Phase 7 — Fuzzing, Security Hardening & Packaging ([phase7_implementation_plan.md](phase7_implementation_plan.md)) — *Done*
- **Deliverables:**
  - libFuzzer harnesses in `tests/fuzzing/`: `fuzz_nfo_parser`, `fuzz_mqtt_codec`, `fuzz_scraper_json`, `fuzz_renamer_template`, `fuzz_peer_frame`, seed corpora/dictionaries, and cross-platform `TestFuzzRegression`.
  - Full security audit ([security_audit.md](security_audit.md)) per `.agents/skills/security-audit/SKILL.md`.
  - CMake install rules & CPack packaging (`cmake/Packaging.cmake`: Windows ZIP/NSIS, Linux TGZ/DEB).
- **Verify:**
  - All CI workflows (`.github/workflows/ci-verification.yml`, `.github/workflows/windows-msvc.yml`, `.github/workflows/fuzzing.yml`) are 100% green.

---

## 8. Compliance, Security & Verification Matrix

| Gate | Requirement | Verification Command |
| :--- | :--- | :--- |
| **Core Zero-Qt Isolation** | Zero `#include <Q...>` in `libs/FileCore`, `libs/MediaCore`, `libs/ScraperCore`, `libs/SyncCore`, `apps/cli`, `apps/tui` | Build with `-DTFM_ENABLE_QT=OFF` |
| **MISRA C++:2023 & CERT** | Explicit `static_cast`, `<cstdint>` + `std::`, zero-heap `noexcept` fast paths, bounded recursion, zero `std::regex` on untrusted input | `python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --strict libs` |
| **Relative Doc Paths** | Zero absolute paths or root-leading slashes in `docs/` and `.agents/` | `python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict` |
| **Memory & Race Safety** | Zero leaks, UB, or data races | `./scripts/ci_sanitize_runner.sh all` |
| **Fuzzing Resilience** | Zero crashes/timeouts on malformed NFO, MQTT, JSON, templates | `ctest --test-dir build -R TestFuzzRegression --output-on-failure` |
| **Regression Guard** | Full CTest suite green before any merge | `ctest --test-dir build --output-on-failure` |

---

## 9. Open Decisions to Clarify Before Phase 0

1. **MQTT Large-File Transfer Strategy:** Should large media files (multi-GB videos) be excluded from raw MQTT transfer (syncing only catalog + `.nfo` + artwork + small files over MQTT, with an optional direct peer transfer / external sync for large binaries), or do you want chunked transfer of arbitrary-size files over MQTT?
2. **MQTT Client Implementation:** Prefer a zero-dependency built-in MQTT v3.1.1 codec in `libs/SyncCore` (fits minimal-dep goal + full fuzzing), or linking an external library (`eclipse-paho/paho.mqtt.c` or `libmosquitto`)?
3. **JSON / XML Parsing:** Prefer hand-written bounded parsers (zero extra deps) or vendored single-header/tiny libraries (`nlohmann/json` + `pugixml`) hidden behind `.cpp` files?
4. **TLS Backend on Windows:** Prefer OpenSSL everywhere (via vcpkg on Windows, system pkg on Linux) or native Win32 Schannel on Windows + OpenSSL on Linux?
5. **Initial Scraper Priority:** Which scrapers are required in MVP (e.g., TMDb + OMDb first, then TVDb + Fanart.tv)?
6. **File Scope:** Beyond Movies/TV Shows, what specific generic file features do you want first (e.g., custom tags, duplicate finder by SHA-256, rule-based folder organizer, Music/Books)?
