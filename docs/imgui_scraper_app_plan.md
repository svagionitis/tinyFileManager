# Implementation Plan: Standalone Dear ImGui Scraper App (`apps/scraper-imgui`)

> Parent roadmap: [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md) (Section 2.8) | Prerequisite: [http_client_driver_plan.md](http_client_driver_plan.md) | Follow-up features: [imgui_scraper_features_plan.md](imgui_scraper_features_plan.md) | Related: [scraper_interface_options_plan.md](scraper_interface_options_plan.md) | [scraper_security_hardening_plan.md](scraper_security_hardening_plan.md) | [scraper_diagnostics_provenance_plan.md](scraper_diagnostics_provenance_plan.md)

Detailed plan for a **default-on, zero-Qt standalone desktop GUI** (`tfm-scraper-gui`) built with **Dear ImGui** on top of existing `libs/ScraperCore`, `libs/MediaCore`, and `libs/FileCore`.

Instead of building 32 separate binaries (one per provider), this plan builds **one provider-agnostic executable** that discovers all providers via `ScraperRegistry`, renders per-provider configuration dynamically from `IScraperProvider::configSchema()`, and exposes capability-driven tabs (`Metadata`, `Music`, `Artwork`, `Subtitles`, `Trailers`, `Doctor`, `Diff/Pins`). Per-provider launch is supported via `--provider <slug>` (or thin OS launcher scripts).

---

## 1. Prerequisites & Blocker

1. **Production `IHttpClient` driver (*Implemented* — see [http_client_driver_plan.md](http_client_driver_plan.md)):**
   - `makeHttpClient()` (`CurlHttpClient` via `TFM_ENABLE_CURL=AUTO` / `WinHttpClient` via `TFM_ENABLE_WINHTTP`) is implemented with TLS verification, `maxBodyBytes`, `Retry-After`, DNS rebinding IP pinning, and redacted logging.
   - `tfm-scraper-gui` uses `makeHttpClient()` in online mode and `NullHttpClient` when launched with `--offline` (or when no HTTP backend is compiled in).

---

## 2. Target Architecture

### ASCII Diagram: Layering & Module Boundaries

```
+-------------------------------------------------------------------------------+
|                   apps/scraper-imgui (Tier 3, Zero Qt)                        |
|                                                                               |
|  [tfm-scraper-gui executable] (main.cpp)                                      |
|    • Window + Event Loop (SDL2/SDL3 or GLFW) + Renderer (OpenGL3 / DX11)      |
|    • Dear ImGui context (isolated SYSTEM target, no project -Werror)          |
|    • Texture loader for artwork previews (optional stb_image / WebP)          |
|         │                                                                     |
|         ▼                                                                     |
|  [ScraperUiCore static lib] (pure C++17, zero Qt, zero GPU/window deps)       |
|    • ScraperUiArgs        (--provider, --data-dir, --offline)                 |
|    • ScraperUiState       (selected provider, config draft, active tab, logs) |
|    • ScraperUiWorker      (bounded background task runner + CancelToken)      |
|    • SchemaFormModel      (ScraperOptionDef -> editable UI rows + validation) |
|    • ResultViewModels     (Search/Music/Artwork/Subtitle/Trailer/Diff rows)   |
|    • ImGuiRenderer        (thin view layer reading ScraperUiState)            |
+-------------------------------------------------------------------------------+
          │                         │                         │
          ▼                         ▼                         ▼
   [libs/ScraperCore]        [libs/MediaCore]          [libs/FileCore]
   • ScraperRegistry (32)    • MediaEntities           • LocalFileSystem
   • IScraperProvider        • FieldProvenance         • CancelToken
   • ScraperConfigStore      • NfoCodec                • TaskTracker
   • MatchPinStore           • BuiltinMediaProbe       • LogEngine / Redactor
   • BatchRetryQueue         • JsonLite                • PlatformPaths
   • ScraperDoctor
```

### Mermaid Diagram: Runtime Data Flow

```mermaid
flowchart TD
    ARGS["CLI Args<br/>--provider, --data-dir, --offline"] --> STATE["ScraperUiState<br/>(ScraperUiCore)"]
    REG["ScraperRegistry<br/>(32 built-in providers)"] --> STATE
    STORE["ScraperConfigStore + ISecretStore<br/>MatchPinStore + BatchRetryQueue"] <--> STATE

    STATE --> UI["Dear ImGui View<br/>Sidebar | Config Form | Capability Tabs | Inspector"]
    UI -->|"User action"| WORK["ScraperUiWorker<br/>(1 bounded worker thread + CancelToken)"]
    WORK -->|"IHttpClient + RateLimiter + ResponseCache"| PROV["IScraperProvider<br/>(Meta/Music/Art/Sub/Trailer)"]
    PROV -->|"Thread-safe result queue"| STATE
    STATE --> DIFF["MetadataMerge::diffMovieProv()<br/>Dry-Run Diff &amp; Provenance"]
```

---

## 3. Build & Dependency Strategy

Add CMake options in root [CMakeLists.txt](../CMakeLists.txt) and [Dependencies.cmake](../cmake/Dependencies.cmake), leaving existing `tfm-cli`, `tfm-tui`, and `tfm-gui` builds untouched when disabled or when no window/GPU backend is present:

| Option | Default | Values & Behavior |
| :--- | :--- | :--- |
| `TFM_BUILD_SCRAPER_IMGUI` | `ON` | Builds headless `ScraperUiCore` (always when `ON`) and `tfm-scraper-gui` when Dear ImGui + SDL2/GLFW + OpenGL3 are available. |
| `TFM_FETCH_IMGUI` | `AUTO` | `AUTO`: use vendored/system ImGui if found, else fetch pinned Dear ImGui via `FetchContent` (fail-soft if offline/no window backend). `ON`: require ImGui (`FATAL_ERROR` if missing). `OFF`: never fetch; use local/system ImGui only. |
| `TFM_IMGUI_ENABLE_IMAGES` | `OFF` | Enables optional JPEG/PNG/WebP preview decoding into GPU textures (e.g., `stb_image` + optional `libwebp`). |

### Resolution Order for `TFM_FETCH_IMGUI=AUTO`

1. Prefer local/vendored `third_party/imgui` or system `find_package(imgui)` if present.
2. Otherwise check for a window/GL backend (`SDL2` or `glfw3` + `OpenGL`).
3. If a backend is found and `TFM_FETCH_IMGUI` is `AUTO` or `ON`, fetch pinned Dear ImGui via `FetchContent`.
4. If no backend is found or fetch fails:
   - `AUTO`: emit a status message, keep building headless `ScraperUiCore` + tests, and skip only the `tfm-scraper-gui` executable.
   - `ON`: fail configure with `FATAL_ERROR`.

### Compiler Warning & Compliance Isolation

- [CompilerFlags.cmake](../cmake/CompilerFlags.cmake) applies `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Wold-style-cast -Werror` (and `/W4 /WX`).
- **Rule:** Never call `apply_compiler_flags()` on third-party Dear ImGui / SDL / GLFW / `stb_image` sources.
  - Wrap third-party sources in a separate static target (`imgui_vendor`) without project `-Werror`.
  - Expose third-party headers via `target_include_directories(... SYSTEM PUBLIC ...)` so project code in `ScraperUiCore` still compiles cleanly with full `apply_compiler_flags()` and `enforce_zero_qt()`.

### Cross-Platform Support

- **Linux:** SDL2 (or GLFW) + OpenGL 3.3 Core.
- **Windows:** Same SDL2/OpenGL3 backend (or DX11 backend) compiling cleanly under MSVC `/W4 /WX`.
- Link targets:
  - `ScraperUiCore`: `PUBLIC ScraperCore MediaCore FileCore` (strictly zero Qt, zero ImGui/SDL headers in `ScraperUiCore` model files so unit tests run headless).
  - `tfm-scraper-gui`: `PRIVATE ScraperUiCore imgui_vendor` (+ platform graphics/window libs).

---

## 4. Proposed File Layout (`apps/scraper-imgui/`)

Co-located `.h`/`.cpp` files following repository layout rules (`#pragma once`, `< 30`-char function names, strict IWYU):

```
apps/scraper-imgui/
├── CMakeLists.txt
├── main.cpp                    # SDL/GLFW + OpenGL3 init, frame loop, shutdown
├── ScraperUiTypes.h            # Enums, tab IDs, worker job descriptors, result payloads
├── ScraperUiArgs.h/.cpp        # Parse --provider, --data-dir, --offline, --help
├── SchemaFormModel.h/.cpp      # ScraperOptionDef -> validated editable form rows
├── ScraperUiWorker.h/.cpp      # Single bounded worker thread + CancelToken + result queue
├── ScraperUiState.h/.cpp       # Pure C++17 state/controller (no ImGui dependency)
├── ImGuiTheme.h/.cpp           # Clean dark/light palette, DPI scaling, Unicode font setup
├── ImGuiViews.h/.cpp           # Sidebar, Config, Capability tabs, Diff, Doctor, Log pane
└── TextureCache.h/.cpp         # Optional bounded LRU GPU texture cache (behind macro)
```

---

## 5. UI Layout & Feature Mapping

### Single Window (Docking-Optional, 3-Pane + Bottom Log)

```
+-------------------------------------------------------------------------------+
| [Provider: tmdb v]  [Mode: Online/Offline]  [Doctor]  [Save Config]  [Cancel] |
+-----------------+-------------------------------------------------------------+
| Providers (32)  | Tabs (shown dynamically from ScraperCaps):                  |
| [filter box...] |  [Config] [Metadata] [Music] [Artwork] [Subtitles]          |
|                 |  [Trailers] [Pins & Retry] [Doctor]                         |
| > tmdb     [M]  | ----------------------------------------------------------- |
|   tvdb     [M]  |  Dynamic form / search inputs                               |
|   imdb     [M]  |  (rendered from configSchema() or query struct)             |
|   fanart   [A]  | ----------------------------------------------------------- |
|   opensub  [S]  |  Results table  |  Preview / Diff / Provenance pane         |
|   ...           |                 |  (optional poster texture when enabled)   |
+-----------------+-------------------------------------------------------------+
| Status: Idle | Queue: 0 | HTTP Log (redacted: status, latency, bytes, errors) |
+-------------------------------------------------------------------------------+
```

### Capability-to-UI Mapping

| Tab / Panel | Backing `ScraperCore` API | Key Controls |
| :--- | :--- | :--- |
| **Provider Sidebar** | `ScraperRegistry::listAll()` | Search filter, capability badges (`M`/`Mu`/`A`/`S`/`T`), pinned startup via `--provider <slug>`. |
| **Config** | `IScraperProvider::configSchema()`, `ScraperConfigStore`, `ISecretStore` | Auto-generated widgets per `ScraperOptionType`: `Text` -> InputText, `Secret` -> masked InputText (zeroized on close), `Bool` -> Checkbox, `Int` -> bounded InputInt, `Select` -> Combo, `MultiSelect` -> checkbox list, `SectionLabel` -> separator header. Save/Revert/Reset defaults + `allowPrivateBaseUrl` warning badge. |
| **Metadata** | `IMetadataScraper` (`search`, `fetchMovie`, `fetchTvShow`, `fetchEpisodeGroups`, `fetchMovieSet`) | Query title/year/extId/language/country, ranked results table, Pin/Reject (`MatchPinStore`), dry-run diff (`MetadataMerge::diffMovieProv()`), optional NFO export preview (`NfoCodec`). |
| **Music** | `IMusicScraper` (`searchMusic`, `fetchArtist`, `fetchAlbum`, `fetchSong`) | Media kind selector (`Artist`/`Album`/`Song`), tracklist view, external IDs. |
| **Artwork** | `IArtworkScraper::fetchArtworkCandidates()`, `ArtworkDownloader` | Kind/language/min-width/min-height/textless filters (`ArtworkQualityPolicy`), candidate table, optional preview texture, download/save with collision policy. |
| **Subtitles** | `ISubtitleScraper`, `OpenSubtitlesHash`, `SubtitleDownloader` | Hash-from-file / title / S/E / languages / HI policy / FPS input, `EncodingPolicy::NormalizeToUtf8` + encoding dropdown (`Auto`, `CP1253`, `CP1251`, `CP1250`, `CP1252`, `UTF-16`), save sidecar. |
| **Trailers** | `ITrailerScraper::fetchTrailersForKind()` | Quality/official/site table, save `.strm` link or copy URL. |
| **Pins & Retry** | `MatchPinStore`, `BatchRetryQueue` | Inspect/remove pinned IDs & rejections; list due/exhausted retry items, prune exhausted, trigger manual retry. |
| **Doctor & Logs** | `ScraperDoctor`, `LogRedactor` | Run single-provider or all-provider probe (status, latency, quota); bounded ring buffer showing redacted HTTP activity only. |

---

## 6. Threading, Safety & Non-Negotiable Invariants

1. **Non-blocking UI thread:** All network, hashing, file I/O, and `ScraperDoctor` calls execute on `ScraperUiWorker` (single background thread with cooperative `CancelToken`). The ImGui render loop only drains a mutex-guarded completion queue once per frame.
2. **Zero secrets in UI memory longer than needed:**
   - `Secret` inputs use stack/zeroized buffers scrubbed with `secureZero()` on submit, provider switch, and window close.
   - HTTP/doctor log buffers pass every line through `LogRedactor` (never display raw API keys, Bearer tokens, or cookies).
3. **No Qt, no `std::regex`, no raw `new`/`delete`:** All app code stays pure C++17 RAII with explicit `std::uint8_t`/`std::int64_t`/`std::size_t` (`<cstdint>`/`<cstddef>`).
4. **Unicode & DPI handling:** Load a UTF-8 font covering Latin, Greek, and Cyrillic (or system fallback font) and scale ImGui style/fonts by window DPI scale.
5. **Untrusted image safety (when `TFM_IMGUI_ENABLE_IMAGES=ON`):** Validate magic bytes and enforce maximum download bytes and pixel dimensions (e.g., `<= 4096 x 4096`) before decoding to prevent decompression bombs.
6. **Clean shutdown:** Signal `CancelToken`, join `ScraperUiWorker`, destroy GPU textures, shut down ImGui/backend, and zeroize `ScraperUiState` secret buffers.

---

## 7. Per-Provider Launch Without 32 Binaries

Support per-provider workflows with zero duplicated builds:

- **CLI flag:** `tfm-scraper-gui --provider tmdb` locks or pre-selects `tmdb` (optional `--single-provider` hides the sidebar).
- **Wrapper scripts (optional):** Generate tiny `.desktop` entries (Linux) or `.cmd`/`.lnk` shortcuts (Windows) passing `--provider <slug> --single-provider` to the single installed `tfm-scraper-gui` binary.

---

## 8. Verifiable Implementation Steps

Each step follows `Step -> verify: [check]`:

1. **Production `IHttpClient` driver + DNS rebinding guard** (*Implemented* — [http_client_driver_plan.md](http_client_driver_plan.md)):
   - `CurlHttpClient` (`TFM_ENABLE_CURL=AUTO`), `WinHttpClient` (`TFM_ENABLE_WINHTTP`), `NullHttpClient`, and `makeHttpClient()` are implemented and tested.
2. **CMake wiring & isolated `imgui_vendor` target** (*Implemented*):
   - Added `TFM_BUILD_SCRAPER_IMGUI=ON`, `TFM_FETCH_IMGUI=AUTO` (`AUTO`/`ON`/`OFF`), and `TFM_IMGUI_ENABLE_IMAGES=OFF`.
   - Verified `AUTO` builds headless `ScraperUiCore` + `TestScraperImGui` cleanly when Dear ImGui is not vendored.
3. **Headless `ScraperUiCore` (`ScraperUiArgs`, `SchemaFormModel`, `ScraperUiWorker`)** (*Implemented*):
   - Implemented arg parsing, schema-to-form mapping (including `Secret` zeroization and validation), and bounded worker queue with `CancelToken`.
   - Verified headless GTest suite (`tests/ScraperImGuiTests/`) runs without display/GPU.
4. **Minimal ImGui shell (`main.cpp`)** (*Implemented*):
   - Boots SDL2 + OpenGL3 with system `libimgui-dev` (`libstb` linked when using `libimgui.a`) or fetched ImGui (`TFM_FETCH_IMGUI=AUTO`/`ON`), renders provider filter sidebar, dynamic config editor (`Save Config` / `Reset Defaults`, masked `API Key`), async `Doctor` / `Cancel` controls, and redacted log pane.
   - Verified compile, link (`-Werror`), `--help`, and arg-validation smoke tests cleanly.
5. **Capability tabs (`Metadata`, `Music`, `Artwork`, `Subtitles`, `Trailers`, `Pins & Retry`, `Doctor`):**
   - Wire each tab to `ScraperUiWorker` and existing `ScraperCore` APIs (`SqliteResponseCacheStore`, `BatchRetryRunner`, `SubtitleArchive`, `field_provenance` via `ICatalogStore`); verify cancel responsiveness mid-request.
   - Verify: manual smoke test + headless mock-HTTP integration tests covering every capability tab and error state.
6. **Optional artwork texture previews (`TextureCache` behind `TFM_IMGUI_ENABLE_IMAGES`):**
   - Enforce bounded LRU count, byte cap, magic-byte sniffing, and max dimensions.
   - Verify: oversized/malformed image payloads are rejected cleanly without crash or leak.
7. **Compliance & full regression gate:**
   - Verify: full `ctest --test-dir build --output-on-failure`, `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.

---

## 9. Testing Strategy (`tests/ScraperImGuiTests/`)

Keep UI logic testable **without a window or GPU** by testing `ScraperUiCore` directly against `MockHttpClient` and `MockFileSystem`:

| Test Area | Cases Covered |
| :--- | :--- |
| **`ScraperUiArgs`** | Valid `--provider`, unknown flag rejection, `--single-provider`, `--data-dir`, `--offline`, `--help`. |
| **`SchemaFormModel`** | All 7 `ScraperOptionType` variants across all 32 registered providers; `Int` bounds clamping; `Select`/`MultiSelect` validation; `Secret` zeroization on reset/destroy. |
| **`ScraperUiWorker`** | Async submit + drain, cooperative `CancelToken` abort, exception/error containment, rapid cancel-and-resubmit race test (TSan). |
| **`ScraperUiState`** | Provider switching preserves/warns dirty config; `MatchPinStore` pin/reject updates; `BatchRetryQueue` list/prune; `LogRedactor` strips secrets from log lines. |

---

## 10. Out of Scope / Deferred

- **32 separate per-provider executables:** Replaced by `--provider <slug>` / `--single-provider`.
- **Full media library browser, SQLite catalog grid, or MQTT sync UI:** Those remain owned by `tfm-gui` (`apps/gui-qt`) and `tfm-tui`.
- **Built-in video/trailer playback:** Trailers save `.strm` links or copy URLs only.
- **Native OS accessibility / screen-reader integration:** Dear ImGui trade-off; users requiring full accessibility should use `tfm-gui` (Qt6) or `tfm-cli`.
