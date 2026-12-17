# tinyFileManager

Cross-platform (**Windows + Linux**) C++17 file and media management suite inspired by [tinyMediaManager](https://www.tinymediamanager.org/) and [FreeFileSync](https://freefilesync.org/), built with minimal external dependencies, strict safety compliance (MISRA C++:2023 / SEI CERT C++), and three clients: **CLI** (`tfm-cli`), **TUI** (`tfm-tui`), and **Qt6 GUI** (`tfm-gui`).

---

## Features

- **Unified File & Media Management (`libs/FileCore`, `libs/MediaCore`):**
  - Recursive depth-bounded scanner, zero-heap `noexcept` file classifier, streaming SHA-256 content hasher, and token-based renamer with dry-run preview, sidecar coupling, and rollback.
  - Full domain models for **Generic Files**, **Movies**, **Movie Sets**, **TV Shows / Seasons / Episodes**, and **Music (Artists / Albums / Songs)**.
  - Kodi/Jellyfin/Plex-compatible `.nfo` XML codec (`movie.nfo`, `tvshow.nfo`, `episode.nfo`, `artist.nfo`, `album.nfo`), built-in container header probe (MP4, MKV, FLAC, MP3), and SQLite3/in-memory catalog store.
- **Pluggable Media & Music Scrapers (`libs/ScraperCore`):**
  - 13 built-in providers: **TMDb**, **TVDb**, **OMDb**, **IMDb**, **Rotten Tomatoes**, **Trakt**, **next-episode.net**, **Wikipedia** (movies, TV, music & songs), **Fanart.tv**, **MusicBrainz**, **Discogs**, **Last.fm**, and **TheAudioDB**, unified by a field-level **Universal Meta-Scraper** with rate limiting and response caching.
- **Multi-Transport 3-Way Synchronization (`libs/SyncCore`):**
  - FreeFileSync-inspired 3-way engine (`TwoWay`, `Mirror`, `Update`), SHA-256 move/rename detection, deterministic conflict policies (`ManualQueue`, `KeepBoth`, `LocalWins`, `RemoteWins`, `NewestMtime`), fail-safe SHA-256 verified atomic writes, and `.tfm-versions/` archival.
  - Four pluggable `ISyncChannel` transports: **MQTT v3.1.1** (zero-heap `noexcept` header decode), **Direct Local/USB/SMB/NFS Folder**, **Brokerless P2P TCP** (zero-heap 16-byte frame + CRC32), and **HTTP/1.1 REST / WebDAV**.
- **Three Clients:**
  - **`tfm-cli`** (`apps/cli`, zero Qt): headless automation with table & `--json` output and deterministic exit codes (`0` OK, `1` error, `2` usage, `3` sync conflict).
  - **`tfm-tui`** (`apps/tui`, zero Qt): cross-platform VT100/ANSI split-pane terminal UI (`Files`, `Movies`, `TV Shows`, `Music`, `Sync`, `Tasks`) with `/` live filter and interactive modals.
  - **`tfm-gui`** (`apps/gui-qt` via `libs/FileManagerQt`, optional Qt6): 3-pane desktop application gated behind `-DTFM_ENABLE_QT=ON`.

---

## Architecture

### ASCII Diagram

```text
+-------------------------------------------------------------------------------+
|                       TINYFILEMANAGER LAYER BOUNDARIES                        |
|                                                                               |
|   [Tier 3: Clients]                                                           |
|       ├── apps/cli (tfm-cli)          [Zero Qt; links Tier 1 Core only]       |
|       ├── apps/tui (tfm-tui)          [Zero Qt; links Tier 1 Core only]       |
|       └── apps/gui-qt (tfm-gui)       [Qt6 Widgets; links Tier 2 Qt Adapter]  |
|                 │                                                             |
|                 ▼                                                             |
|   [Tier 2: Qt6 Adapter Layer (Optional, TFM_ENABLE_QT=ON)]                    |
|       └── libs/FileManagerQt          [QObject facade, Qt Models, LRU Cache]  |
|                 │                                                             |
|                 ▼                                                             |
|   [Tier 1: Core C++17 Libraries — STRICTLY ZERO QT]                           |
|       ├── libs/FileCore               [Scanner, Classifier, Hash, Renamer]    |
|       ├── libs/MediaCore              [Entities, NFO XML, Probe, Catalog]     |
|       ├── libs/ScraperCore            [SPI, 13 Providers, MetaScraper]        |
|       └── libs/SyncCore               [ISyncChannel: MQTT/Folder/TCP/HTTP]    |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    CLI["apps/cli (tfm-cli, zero Qt)"] --> FC & MC & SC & SY
    TUI["apps/tui (tfm-tui, zero Qt)"] --> FC & MC & SC & SY
    GUI["apps/gui-qt (tfm-gui, Qt6)"] --> QT["libs/FileManagerQt"]
    QT --> FC & MC & SC & SY
    MC["libs/MediaCore"] --> FC["libs/FileCore"]
    SC["libs/ScraperCore"] --> MC
    SY["libs/SyncCore"] --> FC
```

---

## Building & Testing

### Windows (MSVC 2022)

```powershell
# Zero-Qt build (Core + tfm-cli + tfm-tui + Tests)
cmake -B build -DTFM_ENABLE_QT=OFF -DTFM_BUILD_TESTS=ON -DWARNINGS_AS_ERRORS=ON
cmake --build build --config RelWithDebInfo --parallel
ctest --test-dir build -C RelWithDebInfo --output-on-failure --parallel

# With Qt6 GUI (optional)
cmake -B build -DTFM_ENABLE_QT=ON -DCMAKE_PREFIX_PATH="C:/Qt/6.6.1/msvc2019_64"
cmake --build build --config RelWithDebInfo --parallel
cpack --config build/CPackConfig.cmake -C RelWithDebInfo -G ZIP -B build/packages
```

### Linux (GCC 13+ / Clang 17+)

```bash
cmake -B build -G Ninja -DTFM_ENABLE_QT=OFF -DTFM_BUILD_TESTS=ON -DWARNINGS_AS_ERRORS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure --parallel

# Sanitizers (ASan / UBSan / TSan)
./scripts/ci_sanitize_runner.sh all
```

### CMake Presets

Preconfigured toolchains, build types, build presets, and test presets are defined in [CMakePresets.json](CMakePresets.json) (all inherit `WARNINGS_AS_ERRORS=ON`, `ENABLE_HARDENING=ON`, `TFM_BUILD_TESTS=ON`, `TFM_ENABLE_QT=OFF`, output to `build/<presetName>`, and filter by host OS):

```bash
# List available configure/build/test presets for your OS
cmake --list-presets=all

# Configure, build, and test using matching presets
cmake --preset linux-gcc-relwithdebinfo
cmake --build --preset linux-gcc-relwithdebinfo --parallel
ctest --preset linux-gcc-relwithdebinfo --parallel

# Override preset options on the command line
cmake --preset linux-clang-release -DTFM_ENABLE_QT=ON
```

```powershell
# Windows MSVC preset (multi-config handled automatically by build/test presets)
cmake --preset windows-msvc-relwithdebinfo
cmake --build --preset windows-msvc-relwithdebinfo --parallel
ctest --preset windows-msvc-relwithdebinfo --parallel
```

| Preset | Platform / Compiler | Build Type / Flags |
| :--- | :--- | :--- |
| `linux-debug`, `linux-release` | Linux / default compiler (Ninja) | `Debug`, `Release` |
| `linux-gcc-debug`, `linux-gcc-release`, `linux-gcc-relwithdebinfo` | Linux / GCC (`gcc`/`g++`, Ninja) | `Debug`, `Release`, `RelWithDebInfo` |
| `linux-gcc-qt-relwithdebinfo` | Linux / GCC (Ninja) | `RelWithDebInfo` + `TFM_ENABLE_QT=ON` |
| `linux-gcc-coverage` | Linux / GCC (Ninja) | `Debug` + `ENABLE_COVERAGE=ON` |
| `linux-gcc-ffmpeg`, `linux-gcc-gstreamer`, `linux-gcc-whisper` | Linux / GCC (Ninja) | `RelWithDebInfo` + FFmpeg, GStreamer, or Whisper ASR |
| `linux-clang-debug`, `linux-clang-release`, `linux-clang-relwithdebinfo` | Linux / Clang (`clang`/`clang++`, Ninja) | `Debug`, `Release`, `RelWithDebInfo` |
| `linux-clang-qt-relwithdebinfo` | Linux / Clang (Ninja) | `RelWithDebInfo` + `TFM_ENABLE_QT=ON` |
| `linux-clang-coverage` | Linux / Clang (Ninja) | `Debug` + `ENABLE_COVERAGE=ON` |
| `linux-clang-fuzz` | Linux / Clang (Ninja) | `RelWithDebInfo` + `TFM_ENABLE_FUZZING=ON` (`TFM_BUILD_APPS=OFF`) |
| `linux-asan-ubsan`, `linux-tsan` | Linux / Clang (Ninja) | `RelWithDebInfo` + ASan/UBSan or TSan |
| `windows-msvc-debug`, `windows-msvc-release`, `windows-msvc-relwithdebinfo` | Windows / MSVC 2022 (`x64`) | `Debug`, `Release`, `RelWithDebInfo` |
| `windows-msvc-qt-relwithdebinfo` | Windows / MSVC 2022 (`x64`) | `RelWithDebInfo` + `TFM_ENABLE_QT=ON` |

### CLI Quick Usage

```bash
tfm-cli init /path/to/library --type movies --json
tfm-cli scan /path/to/library --hash --probe --json
tfm-cli nfo validate /path/to/movie.nfo --kind movie
tfm-cli rename /path/to/library --template "${title} (${year})" --dry-run
tfm-cli sync once --local /libA --target /libB --transport folder --variant twoway --conflict keepboth
```

---

## Documentation & Specifications

- Roadmap & Architecture: [docs/implementation_plan.md](docs/implementation_plan.md)
- Phase Plans: [Phase 0](docs/phase0_implementation_plan.md) | [Phase 1](docs/phase1_implementation_plan.md) | [Phase 2](docs/phase2_implementation_plan.md) | [Phase 3](docs/phase3_implementation_plan.md) | [Phase 4](docs/phase4_implementation_plan.md) | [Phase 5](docs/phase5_implementation_plan.md) | [Phase 6](docs/phase6_implementation_plan.md) | [Phase 7](docs/phase7_implementation_plan.md)
- Wire & Schema Specs: [docs/protocols/nfo_schema.md](docs/protocols/nfo_schema.md) | [docs/protocols/mqtt_sync_v1.md](docs/protocols/mqtt_sync_v1.md) | [docs/protocols/sync_transports_v1.md](docs/protocols/sync_transports_v1.md)
- Security Hardening Audit: [docs/security_audit.md](docs/security_audit.md)
- Planned Enhancements: [docs/future_features.md](docs/future_features.md)

## License

MIT — see [LICENSE](LICENSE).
