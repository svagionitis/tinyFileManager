# Implementation Plan: `tfm-scraper-gui` Interactive Widgets & Missing Features

> Parent plan: [imgui_scraper_app_plan.md](imgui_scraper_app_plan.md) | Roadmap: [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md) | Related: [scraper_default_base_url_plan.md](scraper_default_base_url_plan.md) | Parity: [scraper_ui_parity_and_gaps.md](scraper_ui_parity_and_gaps.md)

Detailed plan covering everything currently missing or stubbed in the working [apps/scraper-imgui/main.cpp](../apps/scraper-imgui/main.cpp) shell — starting with the **stubbed `configSchema()` option rows** (e.g. TMDb's alternate server toggle) through full capability tabs, cache/retry/pin management, redacted HTTP logging, theming, and optional image previews.

---

## 1. Current State vs. Missing Features

| Feature Area | Current State (`apps/scraper-imgui/main.cpp`) | Missing |
| :--- | :--- | :--- |
| **Provider options (`configSchema()`)** | Only prints `row.def.label` via `ImGui::TextUnformatted(...)`. | Real widgets for all 7 `ScraperOptionType` variants (`Bool`, `Text`, `Secret`, `Int`, `Select`, `MultiSelect`, `SectionLabel`), `description` tooltips, and hiding `visible == false` rows. |
| **Core config fields** | Has masked `API Key` and pre-filled `Base URL` (`effectiveBaseUrl()`). | `Timeout (ms)` input (`[500, 120000]`), `Allow Private Base URL` checkbox (with SSRF warning badge), dirty-state indicator (`*`), and unsaved-changes guard on provider switch. |
| **Capability tabs** | Not rendered. | Dynamic tab bar driven by `ScraperCaps`: `Metadata`, `Music`, `Artwork`, `Subtitles`, `Trailers`. |
| **Pins & Retry tab** | Not rendered. | `MatchPinStore` viewer/unpin/unreject; `BatchRetryQueue` viewer + **Prune Exhausted** + **Retry Due** (`BatchRetryRunner::runOnce()`). |
| **HTTP Cache & Doctor** | Shows cache entry count and single-provider `Run Doctor` button. | Cache byte readout + **Prune Expired** / **Clear Cache**; **Check All Providers** doctor table (`status`, `httpStatus`, `latencyMs`, `quota`); redacted `HttpLogEvent` callback wired into log pane. |
| **Theme / DPI / Unicode** | Default `ImGui::StyleColorsDark()`, default bitmap font. | `ImGuiTheme` (Dark/Light toggle, DPI scale, UTF-8 font covering Latin/Greek/Cyrillic). |
| **Artwork previews** | Not rendered (`TFM_IMGUI_ENABLE_IMAGES=OFF`). | Optional `TextureCache` (bounded LRU, magic-byte check, `<= 4096 x 4096`). |
| **Code organization** | All UI code inside `main.cpp`. | Split into thin `main.cpp` + `ImGuiViews.{h,cpp}` + `ImGuiTheme.{h,cpp}` + optional `TextureCache.{h,cpp}`. |

---

## 2. Target Architecture

### ASCII Diagram: Modular `apps/scraper-imgui` Layout

```
+-------------------------------------------------------------------------------+
|                         apps/scraper-imgui/ (Zero Qt)                         |
|                                                                               |
|  [main.cpp]             SDL2 + OpenGL3 init, event loop, RAII shutdown        |
|  [ImGuiTheme.{h,cpp}]   Dark/Light style, DPI scaling, Unicode font atlas     |
|  [ImGuiViews.{h,cpp}]   Pure view functions reading/mutating view state:      |
|    • drawTopBar()       Provider badge, Online/Offline, Dirty*, Doctor, Cancel|
|    • drawSidebar()      Filterable 32-provider list + [M/Mu/A/S/T] badges     |
|    • drawConfigTab()    API Key, Base URL, Timeout, AllowPrivate,             |
|                         ALL 7 ScraperOptionType widgets + hover tooltips      |
|    • drawMetadataTab()  Search, Fetch, EpisodeGroups, MovieSet, Pin/Reject    |
|    • drawMusicTab()     Artist/Album/Song search & tracklist table            |
|    • drawArtworkTab()   Quality filters, candidates table, save, preview      |
|    • drawSubtitlesTab() Hash/title/S/E query, encoding, multi-ZIP, save       |
|    • drawTrailersTab()  Trailers table, save .strm / copy URL                 |
|    • drawPinsRetryTab() MatchPinStore + BatchRetryQueue / BatchRetryRunner    |
|    • drawDoctorTab()    Single/All provider health table + HTTP Cache actions |
|    • drawLogPane()      Bounded ring buffer (LogRedactor + HttpLogEvent)      |
|  [TextureCache.{h,cpp}] Optional (#ifdef TFM_IMGUI_ENABLE_IMAGES) LRU GL tex  |
|         │                                                                     |
|         ▼                                                                     |
|  [ScraperUiCore]        Headless, unit-testable (zero ImGui/SDL/GL deps):     |
|    ScraperUiArgs | SchemaFormModel | ScraperUiWorker | ScraperUiTypes         |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Config Schema Widget Dispatch

```mermaid
flowchart TD
    ROW["SchemaFormRow (def, value)"] --> VIS{"def.visible?"}
    VIS -->|No| SKIP["Skip row"]
    VIS -->|Yes| TYPE{"def.type"}
    TYPE -->|SectionLabel| HDR["Separator() + Header Text"]
    TYPE -->|Bool| CHK["Checkbox(label, &amp;val)"]
    TYPE -->|Text| TXT["InputText(label, buf)"]
    TYPE -->|Secret| SEC["InputText(Password, zeroized buf)"]
    TYPE -->|Int| NUM["InputInt(label, clamped min..max)"]
    TYPE -->|Select| CMB["Combo(label, choices[])"]
    TYPE -->|MultiSelect| MS["Selectable/Checkbox list (choices[])"]
    HDR & CHK & TXT & SEC & NUM & CMB & MS --> TIP{"def.description<br/>non-empty?"}
    TIP -->|Yes| HOV["IsItemHovered() -> SetTooltip()"]
    TIP -->|No| MUT["On change -> form.setRowValue()"]
    HOV --> MUT
```

---

## 3. Detailed Feature Specs

### 3.1 Interactive `configSchema()` Widgets (Priority 1 — Fixes Alternate Server Issue)

> Detailed plan: [imgui_schema_widgets_plan.md](imgui_schema_widgets_plan.md)

- Render inside `drawConfigTab()` using `ImGui::PushID(row.def.key.c_str())` / `PopID()` to prevent ImGui ID collisions across providers.
- Maintain per-provider widget string buffers (using `std::map<std::string, std::array<char, 512U>>`) cleared and **`secureZero()`'d** on provider switch, **Reset Defaults**, and shutdown for `Secret` rows.
- Widget mapping:
  - `SectionLabel`: `ImGui::Spacing(); ImGui::Separator(); ImGui::TextDisabled(...)`.
  - `Bool`: `ImGui::Checkbox(...)` → `ScraperOptionValue::makeBool(b)`.
  - `Text`: `ImGui::InputText(...)` → `ScraperOptionValue::makeText(...)`.
  - `Secret`: `ImGui::InputText(..., ImGuiInputTextFlags_Password)` → `ScraperOptionValue::makeSecret(...)`.
  - `Int`: `ImGui::InputInt(...)` displaying `[minInt, maxInt]` when `minInt < maxInt` → `ScraperOptionValue::makeInt(...)`.
  - `Select`: `ImGui::Combo(...)` over `def.choices` → `ScraperOptionValue::makeSelect(...)`.
  - `MultiSelect`: collapsible/indented checkbox per `def.choices` entry → `ScraperOptionValue::makeList(...)`.
- Show `row.def.description` in `ImGui::SetTooltip(...)` on hover (and optional `(?)` muted marker).
- Add core config controls alongside `API Key` and `Base URL`:
  - `Timeout (ms)` (`ImGui::InputInt`, clamped `[500, 120000]`) — add `setTimeoutMs()` / `timeoutMs()` to `SchemaFormModel`.
  - `Allow Private / Local Base URL` (`ImGui::Checkbox`) with amber warning text when enabled (`SSRF guard relaxed`).
  - Dirty indicator (`*` on tab/title) and warning notice when switching providers with unsaved changes.

### 3.2 Redacted HTTP Logging & Cache Controls (Priority 2)

> Detailed plan: [imgui_http_log_cache_doctor_plan.md](imgui_http_log_cache_doctor_plan.md)

- Wire `HttpClientConfig::onLog` to push redacted lines (`GET api.themoviedb.org -> 200 (142 ms, 1234 B)`) into a mutex-protected ring buffer drained on the UI thread (never logs query strings, headers, or API keys).
- Add `Cache: X entries (Y bytes)` readout with **Prune Expired** and **Clear Cache** buttons.
- Expand **Doctor** into a sortable `ImGui::BeginTable` with **Check Active** and **Check All (32)** buttons showing `Provider`, `Status` (color-coded), `HTTP`, `Latency (ms)`, `Quota`, and `Detail`.

### 3.3 Capability-Driven Tabs (Priority 3)

> Detailed plan: [imgui_capability_tabs_plan.md](imgui_capability_tabs_plan.md)

Only render each tab when `activeProv->capabilities()` supports it (all network calls dispatched via `ScraperUiWorker` — zero UI blocking):

- **`Metadata` (`caps.metadata`):** Title, Year, External ID, Language, Cert/Release Country inputs; **Search**, **Fetch Movie**, **Fetch TV Show**, **Episode Groups**, **Movie Set** actions; ranked results table; **Pin** / **Reject** buttons (`MatchPinStore`); detail/JSON preview pane.
- **`Music` (`caps.music`):** Kind combo (`Artist` / `Album` / `Song`), query, results table, tracklist view.
- **`Artwork` (`caps.artwork`):** Kind/language/`minWidth`/`minHeight`/`preferTextless` filters (`ArtworkQualityPolicy`), candidate table, optional preview image, save-to-folder with collision policy.
- **`Subtitles` (`caps.subtitles`):** Video file path + **Compute Hash** (`OpenSubtitlesHash`), title/year/S/E/languages/HI policy/FPS, encoding dropdown (`Auto`, `UTF-8`, `UTF-16`, `CP1253`, `CP1251`, `CP1250`, `CP1256`, `CP1252`), multi-entry ZIP picker (`SubtitleArchive`), atomic save sidecar.
- **`Trailers` (`caps.trailers`):** Results table (name, site, quality, official), **Copy URL** (`ImGui::SetClipboardText`), **Save `.strm`**.

### 3.4 Pins & Retry Queue Tab (Priority 4)

> Detailed plan: [imgui_pins_retry_tab_plan.md](imgui_pins_retry_tab_plan.md)

- **`MatchPinStore` panel:** Table of persisted pinned IDs & rejections (`match_pins.json`) with **Unpin** / **Remove** buttons.
- **`BatchRetryQueue` panel:** Table of queued items (`itemKey`, `provider`, `attempts`, `nextRetryAt`, `lastError`) with **Prune Exhausted** and **Retry Due** (`BatchRetryRunner::runOnce()`).

### 3.5 Theme, DPI Scaling & Optional Image Previews (Priority 5)

> Detailed plan: [imgui_theme_dpi_images_plan.md](imgui_theme_dpi_images_plan.md)

- **`ImGuiTheme.{h,cpp}`:** Dark/Light palette toggle, `SDL_GetDisplayDPI` scale factor, optional system TTF font loading (Latin/Greek/Cyrillic glyph ranges, graceful fallback to default ImGui font).
- **`TextureCache.{h,cpp}` (guarded by `TFM_IMGUI_ENABLE_IMAGES=AUTO` / `TFM_HAS_IMGUI_IMAGES`):** Bounded LRU OpenGL texture cache (`<= 32` textures, `<= 4 MiB` download cap, magic-byte validation, `<= 4096 x 4096` pixel cap).

---

## 4. Verifiable Implementation Steps

Each step follows `Step -> verify: [check]`:

1. **Extend `SchemaFormModel` (`timeoutMs()`, `allowPrivate()`, `setTimeoutMs()`):**
   - Add accessors and bounds clamping `[500, 120000]`.
   - Verify: `TestScraperImGui` asserts round-trip and clamping.
2. **Extract `ImGuiViews.{h,cpp}` and render ALL 7 `ScraperOptionType` widgets + tooltips:**
   - Fix the alternate-server stub in `drawConfigTab()` with `PushID`/`PopID`, `Secret` buffer zeroization, `Timeout`, `Allow Private Base URL`, and dirty-state indicator.
   - Verify: `tfm-scraper-gui` compiles with `-Werror`; launching `--provider tmdb` shows interactive alternate-server checkbox and tooltips.
3. **Wire `HttpLogEvent` ring buffer, cache buttons, and multi-provider `Doctor` table:**
   - Verify: `Doctor` checks all 32 providers asynchronously without freezing UI; redacted log never emits query secrets.
4. **Add `Pins & Retry` tab (`MatchPinStore` + `BatchRetryQueue` / `BatchRetryRunner`):**
   - Verify: headless unit test for view-state helpers + manual smoke test.
5. **Add capability tabs (`Metadata`, `Music`, `Artwork`, `Subtitles`, `Trailers`):**
   - Dispatch all calls through `ScraperUiWorker` with cooperative `Cancel`.
   - Verify: offline/mock tests + live manual smoke test against TMDb/MusicBrainz/OpenSubtitles.
6. **Add `ImGuiTheme.{h,cpp}` and optional `TextureCache.{h,cpp}`:**
   - Verify: default build (`TFM_IMGUI_ENABLE_IMAGES=OFF`) unchanged; image cap guards reject malformed/oversized payloads.
7. **Full compliance & regression gate:**
   - Verify: full `ctest`, `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.

---

## 5. Edge-Case & Security Test Matrix

| Area | Case | Expected Result |
| :--- | :--- | :--- |
| **`Bool` / `Select` / `MultiSelect`** | Toggle TMDb alternate server checkbox & save | Persists in `scrapers/tmdb.json` and re-loads checked |
| **`Secret` option** | Switch providers or click **Reset Defaults** | ImGui buffer scrubbed with `secureZero()` |
| **`visible == false`** | Provider option marked hidden | Not rendered in `drawConfigTab()` |
| **`Int` bounds** | Enter value outside `[minInt, maxInt]` | Clamped cleanly by `SchemaFormModel` |
| **Dirty switch** | Edit option, switch provider without saving | Warns user / marks unsaved state clearly |
| **Doctor all** | Click **Check All** with `--offline` | All 32 rows show redacted status asynchronously; UI stays responsive |
| **HTTP log redaction** | Request URL contains `?api_key=SECRET` | Log shows host/status/latency only; no secret |
| **Cancel mid-job** | Click **Cancel** during slow worker task | Task canceled cleanly; no crash or stale state overwrite |
| **Image safety** | Corrupted or `> 4 MiB` / `> 4096px` payload | Rejected cleanly before GL upload |

---

## 6. Out of Scope / Deferred

- **Full media library browser, SQLite catalog grid, or MQTT sync UI:** Owned by `tfm-gui` (Qt6) and `tfm-tui`.
- **Built-in video/trailer playback:** Trailers save `.strm` or copy URL only.
- **ImGui Docking branch requirement:** Targets standard Dear ImGui 1.86+ (compatible with Ubuntu `libimgui-dev`).
