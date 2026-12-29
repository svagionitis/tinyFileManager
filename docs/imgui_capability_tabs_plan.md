# Implementation Plan: `tfm-scraper-gui` Capability-Driven Tabs (*Implemented*)

> Parent plan: [imgui_scraper_features_plan.md](imgui_scraper_features_plan.md) (Section 3.3) | Related: [imgui_schema_widgets_plan.md](imgui_schema_widgets_plan.md) | [imgui_http_log_cache_doctor_plan.md](imgui_http_log_cache_doctor_plan.md) | [subtitle_encoding_and_archives_plan.md](subtitle_encoding_and_archives_plan.md)

Focused implementation plan for Section 3.3 of [imgui_scraper_features_plan.md](imgui_scraper_features_plan.md): replace the single static `Details` panel in [apps/scraper-imgui/main.cpp](../apps/scraper-imgui/main.cpp) with a capability-driven `ImGui::BeginTabBar` driven by `activeProv->capabilities()` (`ScraperCaps`).

Tabs are always present for **Config** and **Doctor**; the five capability tabs render **only** when the active provider advertises them:

| Tab | Gate (`ScraperCaps`) | Core SPI Interface |
| :--- | :--- | :--- |
| **Config** | always | `IScraperProvider` (already implemented) |
| **Metadata** | `caps.metadata` | `IMetadataScraper` + `MatchPinStore` |
| **Music** | `caps.music` | `IMusicScraper` |
| **Artwork** | `caps.artwork` | `IArtworkScraper` |
| **Subtitles** | `caps.subtitles` | `ISubtitleScraper` + `SubtitleArchive` |
| **Trailers** | `caps.trailers` | `ITrailerScraper` |
| **Doctor** | always | `ScraperDoctor` (already implemented) |

---

## 1. Architecture & Threading Model

### ASCII Diagram: Capability Tab Dispatch

```
+-------------------------------------------------------------------------------+
|  [main.cpp]                                                                   |
|    ImGui::BeginTabBar("ProviderTabs")                                         |
|      ├── Config        (always -> SchemaWidgets)                              |
|      ├── Metadata      (if caps.metadata  -> CapTabsView::drawMetadataTab)    |
|      ├── Music         (if caps.music     -> CapTabsView::drawMusicTab)       |
|      ├── Artwork       (if caps.artwork   -> CapTabsView::drawArtworkTab)     |
|      ├── Subtitles     (if caps.subtitles -> CapTabsView::drawSubtitlesTab)   |
|      ├── Trailers      (if caps.trailers  -> CapTabsView::drawTrailersTab)    |
|      └── Doctor        (always -> DoctorView)                                 |
|                                                                               |
|  All network / hash / archive I/O runs on ScraperUiWorker                     |
|    ──► CapTaskPayload (typed variant/optional on WorkerTaskResult)            |
|    ──► drained once per UI frame into CapTabsState (never blocks UI)          |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Asynchronous Tab Result Flow

```mermaid
flowchart TD
    TAB["Active Capability Tab"] -->|"Build Query Value"| SUB["ScraperUiWorker::submit()"]
    SUB --> CALL{"SPI dynamic_cast"}
    CALL -->|IMetadataScraper| META["search / fetchMovie / fetchTvShow /<br/>fetchEpisodeGroups / fetchMovieSet"]
    CALL -->|IMusicScraper| MUS["searchMusic / fetchArtist /<br/>fetchAlbum / fetchSong"]
    CALL -->|IArtworkScraper| ART["fetchArtworkCandidates"]
    CALL -->|ISubtitleScraper| SUBT["searchByQuery / downloadSubtitle /<br/>listZipEntries + extractZipEntry"]
    CALL -->|ITrailerScraper| TRL["fetchTrailersForKind"]
    META & MUS & ART & SUBT & TRL --> RES["WorkerTaskResult{tabResult}"]
    RES -->|"drainResults() on UI thread"| STATE["CapTabsState"]
    STATE --> TBL["ImGui::BeginTable / Detail Pane"]
```

---

## 2. File Layout & Minimal Seams

Keep pure data/query builders and validation inside `ScraperUiCore` (headless, unit-testable, zero Qt/ImGui) and ImGui widgets in `tfm-scraper-gui`:

```
apps/scraper-imgui/
├── CapTabsModel.h/.cpp      # NEW (ScraperUiCore): state structs, query builders,
│                            #   artwork filter, trailer .strm formatter, pin/reject helpers
├── ScraperUiTypes.h         # + std::optional<CapTaskPayload> capResult{} on WorkerTaskResult
├── CapTabsView.h/.cpp       # NEW (tfm-scraper-gui): 5 ImGui 1.86 tab renderers
├── CMakeLists.txt           # + CapTabsModel.{h,cpp} in ScraperUiCore; CapTabsView.{h,cpp} in tfm-scraper-gui
└── main.cpp                 # Replace Details block with BeginTabBar + dispatch lambdas
tests/ScraperImGuiTests/
└── TestScraperImGui.cpp     # Headless unit + boundary + mock-provider tests for CapTabsModel
```

**Note on `ScraperUiWorker` & `IScraperProvider` lifetime:**
- Each worker lambda captures `std::shared_ptr<tfm::scraper::IScraperProvider>` plus a **copy** of the query struct and current `ScraperConfig` (re-applied only on `Config` save or passed into the provider carefully — never reading `form` buffers from the worker thread).
- Every async result carries `providerId` so stale results arriving after the user switches providers are **discarded** (or logged without overwriting the newly selected provider's tables).
- Cooperative cancellation: all buttons respect `worker.cancelAll()` and ignore results where `res.canceled` is `true`.

---

## 3. Headless Model (`apps/scraper-imgui/CapTabsModel.{h,cpp}`)

- **`struct CapTaskPayload final`** (tagged by `CapResultKind` enum):
  - `MetaSearch` -> `std::vector<tfm::scraper::SearchResult>`
  - `MetaDetail` -> formatted summary string + JSON-like field preview (no raw secrets)
  - `MusicSearch` -> `std::vector<tfm::scraper::SearchResult>`
  - `MusicDetail` -> formatted artist/album/song + tracklist rows
  - `ArtworkList` -> `std::vector<tfm::scraper::ArtworkCandidate>`
  - `SubtitleList` -> `std::vector<tfm::scraper::SubtitleResult>`
  - `SubtitleArchive` -> `std::vector<tfm::scraper::ArchiveEntry>` + raw archive bytes + optional quota (`SubtitleQuotaInfo`)
  - `TrailerList` -> `std::vector<tfm::scraper::TrailerResult>`
- **Pure query-building & safety helpers (unit-tested headless):**
  - `[[nodiscard]] bool buildScraperQuery(const MetaQueryInput&, tfm::scraper::ScraperQuery&, std::string& err)`: validates optional year (4-digit range via `ReleaseYear::create`), optional `ExternalId`, `LanguageCode`, and `ScraperMediaKind`.
  - `[[nodiscard]] bool buildSubtitleQuery(const SubQueryInput&, tfm::scraper::SubtitleQuery&, std::string& err)`: parses comma-separated ISO-639-1 language codes, validates optional year/S/E, `SubtitleSearchMode`, and `HearingImpairedPolicy`.
  - `[[nodiscard]] std::vector<tfm::scraper::ArtworkCandidate> filterArtwork(const std::vector<ArtworkCandidate>&, const ArtworkFilter&)`: filters by `ArtworkKind`, optional language (or textless-only), `minWidth`, `minHeight`, and sorts textless/likes when `preferTextless` is set.
  - `[[nodiscard]] std::string formatStrmContent(std::string_view url)`: validates `http://` or `https://` scheme (rejects control chars / `file://` / empty) and returns single-line `.strm` payload.
  - `[[nodiscard]] bool isSafeOutputDir(std::string_view dir)`: rejects empty, NUL bytes, and `..` path traversal segments.

---

## 4. Per-Tab UI Specification (`apps/scraper-imgui/CapTabsView.{h,cpp}`)

All tables use ImGui 1.86-compatible `ImGui::BeginTable` with `RowBg | Borders | ScrollY | Resizable`.

### 4.1 `Metadata` (`caps.metadata`)
- **Inputs:** `MediaKind` combo (`Movie` / `TvShow`), `Title`, `Year` (optional), `External ID` (optional), `Language` (default `"en"`), `Cert Country` (default `"US"`).
- **Actions:** **Search**, **Fetch Movie** / **Fetch TV Show** (by External ID), **Episode Groups**, **Movie Set**.
- **Results Table:** `Title`, `Year`, `External ID`, `Score`, `Actions` (**Fetch**, **Pin**, **Reject**).
  - **Pin** / **Reject** write through `MatchPinStore` (`dataDir/match_pins.json`) using `MatchPinStore::makeKey()` and `makeRejectKey()`, with atomic `save(fs, ...)`.
- **Detail Preview:** scrollable read-only pane displaying fetched metadata fields (title, year, overview, genres, runtime, ratings, episode groups, or movie-set members).

### 4.2 `Music` (`caps.music`)
- **Inputs:** `Kind` combo (`Artist` / `Album` / `Song`), `Query`, `External ID`, `Language`.
- **Actions:** **Search**, **Fetch Selected**.
- **Results Table:** `Title`, `Year`, `External ID`, `Score`, `Action` (**Fetch**).
- **Detail / Tracklist Pane:** shows artist bio/genres, album release & numbered tracklist table (`#`, `Title`, `Duration`), or song summary.

### 4.3 `Artwork` (`caps.artwork`)
- **Inputs:** `MediaKind` (`Movie` / `TvShow` / `Artist` / `Album`), `External ID`, `Language`.
- **Filter Row:** `ArtworkKind` combo (`Any` / `Poster` / `Fanart` / `Banner` / `ClearLogo` / `DiscArt`), `Lang filter`, `Min W`, `Min H`, `Prefer Textless` checkbox.
- **Candidate Table:** `Kind`, `Lang`, `Size (WxH)`, `Likes`, `Score`, `URL`, `Actions` (**Copy URL**, **Save**).
- **Save Control:** target directory input (validated with `isSafeOutputDir()`) + collision policy combo (`SkipExisting`, `Overwrite`, `AppendIndex`), reusing `ArtworkDownloader`.

### 4.4 `Subtitles` (`caps.subtitles`)
- **Inputs:** `Video Path` + **Compute Hash** (dispatches `computeOpenSubtitlesHash` on worker thread, fills hash & byte size), `Title`, `Year`, `Season`, `Episode`, `External ID`, `Languages` (comma-separated, e.g. `"en,el"`), `Search Mode` (`HashThenName`, `HashOnly`, `NameOnly`), `HI Policy` (`Include`, `Exclude`, `Only`).
- **Results Table:** `Release`, `Lang`, `Format`, `Hash`, `HI`, `Downloads`, `Rating`, `Action` (**Download**).
- **Encoding & Multi-Entry Archive Picker:**
  - Encoding combo: `Auto`, `UTF-8`, `UTF-16`, `CP1253`, `CP1251`, `CP1250`, `CP1256`, `CP1252`.
  - When downloaded payload is a multi-entry PKZIP (`sniffArchiveKind() == ArchiveKind::Zip`), populate an entry picker combo from `listZipEntries()` and extract the chosen entry safely via `extractZipEntry()`.
  - Atomic save sidecar next to video path (or chosen safe directory) using `SubtitleCollisionPolicy` and `HiSuffixPolicy`.
  - Show provider quota (`SubtitleQuotaInfo::remaining`) when reported.

### 4.5 `Trailers` (`caps.trailers`)
- **Inputs:** `MediaKind` (`Movie` / `TvShow`), `External ID`, `Language`.
- **Results Table:** `Name`, `Site`, `Quality`, `Official`, `Actions` (**Copy URL** via `ImGui::SetClipboardText()`, **Save `.strm`**).
- **`.strm` Save:** validates output dir (`isSafeOutputDir()`) and URL scheme (`formatStrmContent()`) before writing `<stem>-trailer.strm` atomically via `IFileSystem`.

---

## 5. Edge-Case & Security Invariants

- **Stale async results:** worker results carry `providerId`; results whose `providerId != activeProv->id().str()` are ignored for UI tables (summary still logged).
- **Traversal & scheme safety:** reject `..`, NUL bytes, and empty paths on save; `.strm` allows only `http://` / `https://`.
- **Zero secret leaks:** never display `ScraperConfig::apiKey` or query strings in preview panes, logs, or clipboard helpers.
- **No UI blocking:** search, fetch, hash computation, subtitle download, and `.strm`/artwork saves run off the UI thread via `ScraperUiWorker` (or fast local atomic writes).
- **Zero Qt / IWYU / `-Werror` / ImGui 1.86:** `CapTabsModel` lives in `ScraperUiCore` with zero ImGui/Qt deps.

---

## 6. Verifiable Implementation Steps

Each step follows `Step -> verify: [check]`:

1. **Add `CapTabsModel.{h,cpp}` and `WorkerTaskResult::capResult`:**
   - Implement query builders, artwork filter, `.strm` formatter, safe path check, and `CapTaskPayload`.
   - Verify: `ScraperUiCore` compiles cleanly with zero Qt/ImGui deps.
2. **Add `CapTabsView.{h,cpp}` (all 5 ImGui 1.86 tab renderers):**
   - Wire `ImGui::BeginTabBar` in `apps/scraper-imgui/main.cpp` alongside existing `Config` and `Doctor` tabs, keeping stale-result dropping and `Cancel` support.
   - Verify: `tfm-scraper-gui` compiles and links cleanly; `--help` exits `0`.
3. **Add unit, boundary, and negative tests in `TestScraperImGui.cpp`:**
   - Test `buildScraperQuery()` / `buildSubtitleQuery()` (valid, bad year, bad lang, empty inputs).
   - Test `filterArtwork()` (kind, language, textless, dimensions, empty list).
   - Test `formatStrmContent()` (http/https accepted; `file://`, `javascript:`, control chars, empty rejected).
   - Test `isSafeOutputDir()` (valid path vs `..`, NUL, empty).
   - Test `CapTaskPayload` stale-provider filtering and `MatchPinStore` round-trip.
   - Verify: full `ctest` passes (`100%`) with zero warnings.
4. **Run static compliance checks & update doc status:**
   - Run `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.
   - Mark this plan `(*Implemented*)`.
