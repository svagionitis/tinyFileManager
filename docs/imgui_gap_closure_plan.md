# Implementation Plan: Closing Missing & Unwired `tfm-scraper-gui` Features (*Implemented*)

> Parent audit: [scraper_ui_parity_and_gaps.md](scraper_ui_parity_and_gaps.md) (Section 1) | Related: [imgui_capability_tabs_plan.md](imgui_capability_tabs_plan.md) | [imgui_theme_dpi_images_plan.md](imgui_theme_dpi_images_plan.md) | [imgui_pins_retry_tab_plan.md](imgui_pins_retry_tab_plan.md)

Phased implementation plan to close every gap listed in Section 1 of [scraper_ui_parity_and_gaps.md](scraper_ui_parity_and_gaps.md), keeping headless formatting/validation in `ScraperUiCore` (zero Qt / zero ImGui) and UI wiring in `tfm-scraper-gui` (ImGui 1.86 compatible).

---

## 1. Phased Scope Overview

| Phase | Items Closed | Risk / Deps |
| :--- | :--- | :--- |
| **Phase A** (Quick win) | Wire `MetaEpisodeGroups`, `MetaMovieSet`, `MusicFetch` (already rendered buttons) | Low; pure `ScraperCore` SPI calls |
| **Phase B** (Save fidelity) | `ArtworkDownloader::downloadArtwork()` + collision policy; `SubtitleDownloader::saveSidecar()` with `SubtitleEncoding` transcoding, video stem, `SubtitleCollisionPolicy`, `HiSuffixPolicy` | Low; reuses tested `ScraperCore` helpers |
| **Phase C** (Live previews) | Bounded HTTP preview download + optional RGBA decode into `TextureCache` (`TFM_HAS_IMGUI_IMAGES=ON`) | Medium; optional decoder dependency (`stb_image`) |
| **Phase D** (Live retry) | Replace stub `BatchRetryRunner` handler in **Retry Due** with online `IMetadataScraper` dispatch | Low-Medium; reuses `ScraperRegistry` |
| **Phase E** (Optional parity) | Trakt OAuth device-code modal (`TraktAuthClient` / `TraktAuthStore`); `ActorThumbCache` button; read-only field provenance note | Low; opt-in standalone tools |

---

## 2. Detailed Design per Phase

### ASCII Diagram: Phase A–D Data Flow in `apps/scraper-imgui/`

```
+-------------------------------------------------------------------------------+
|  [CapTabsModel.{h,cpp}] (ScraperUiCore, headless)                             |
|    • formatEpisodeGroups(groups)   -> readable detail text                    |
|    • formatMovieSetResult(res)     -> collection header + member list         |
|    • formatArtist/Album/Song(...)  -> bio + numbered tracklist text           |
|    • mapSubEncodingIdx(idx)        -> SubtitleEncoding enum                   |
|    • mapCollisionPolicyIdx(idx)    -> ArtworkCollisionPolicy / SubCollision   |
|         │                                                                     |
|         ▼                                                                     |
|  [CapTabsView.{h,cpp}] + [main.cpp] (tfm-scraper-gui)                         |
|    • Phase A: MetaEpisodeGroups, MetaMovieSet, MusicFetch -> ScraperUiWorker  |
|    • Phase B: Artwork Save -> ArtworkDownloader::downloadArtwork()            |
|               Subtitle Save -> SubtitleDownloader::saveSidecar() (+transcode) |
|    • Phase C: Artwork Preview -> HTTP GET (<=4 MiB) -> TextureCache           |
|    • Phase D: Retry Due -> live IMetadataScraper probe/fetch when Online      |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Dependency Order

```mermaid
flowchart LR
    PA["Phase A: Wire 3 Existing Buttons<br/>(EpisodeGroups, MovieSet, MusicFetch)"] --> PB["Phase B: Artwork Download &<br/>Subtitle Transcode/Sidecar Save"]
    PB --> PC["Phase C: Live Artwork Previews<br/>(TextureCache + decoder)"]
    PB --> PD["Phase D: Live BatchRetryRunner<br/>Provider Dispatch"]
    PD --> PE["Phase E: Trakt OAuth &<br/>ActorThumbCache Extras"]
```

---

### Phase A: Wire 3 Already-Rendered Buttons

Add pure formatters in [apps/scraper-imgui/CapTabsModel.h](../apps/scraper-imgui/CapTabsModel.h) / [CapTabsModel.cpp](../apps/scraper-imgui/CapTabsModel.cpp):
- `[[nodiscard]] std::string formatEpisodeGroups(const std::vector<tfm::media::EpisodeGroup>& groups);`
- `[[nodiscard]] std::string formatMovieSetResult(const tfm::scraper::MovieSetResult& res);`
- `[[nodiscard]] std::string formatArtistDetail(const tfm::media::Artist& artist);`
- `[[nodiscard]] std::string formatAlbumDetail(const tfm::media::Album& album);`
- `[[nodiscard]] std::string formatSongDetail(const tfm::media::Song& song);`

Handle in [apps/scraper-imgui/main.cpp](../apps/scraper-imgui/main.cpp) on `ScraperUiWorker`:
- `CapActionKind::MetaEpisodeGroups` -> `IMetadataScraper::fetchEpisodeGroups(ext, opts, groups)` -> `CapResultKind::MetaDetail`.
- `CapActionKind::MetaMovieSet` -> `IMetadataScraper::fetchMovieSet(ext, opts, setRes)` -> `CapResultKind::MetaDetail`.
- `CapActionKind::MusicFetch` -> `IMusicScraper::fetchArtist` / `fetchAlbum` / `fetchSong` based on `act.mediaKind` -> `CapResultKind::MusicDetail`.

All three validate non-empty `act.extId`, guard `dynamic_cast`, tag `payload.providerId` (stale-result safe), and log `ScraperError` status cleanly.

---

### Phase B: Artwork Download & Subtitle Transcoding / Sidecar Save

1. **Artwork tab** ([apps/scraper-imgui/CapTabsView.h](../apps/scraper-imgui/CapTabsView.h) / [CapTabsView.cpp](../apps/scraper-imgui/CapTabsView.cpp)):
   - Add `int artCollisionIdx{0};` (`SkipExisting`, `Overwrite`, `AppendIndex`) and `Save Dir` input (`artSaveDir`, already declared in `CapTabsState`).
   - Add `CapActionKind::ArtworkSave` and **Save** button per candidate row.
   - Worker handler in `main.cpp` validates `isSafeOutputDir(dir)` and calls `ArtworkDownloader::downloadArtwork(*http, fs, cand, dir, kind, namingCfg, collision, savedPath, cancel)`.
2. **Subtitles tab**:
   - Add `int subCollisionIdx{0};` (`SkipExisting`, `Overwrite`, `AppendIndex`) and `bool subAppendHi{false};` (`HiSuffixPolicy`).
   - Store the selected `SubtitleResult` metadata (`subSelected`) when downloading so `buildSidecarPath()` preserves `language`, `hearingImpaired`, and `format`.
   - In `SubSavePlain` handler: call the `SubtitleDownloader::saveSidecar()` overload taking `SubtitleEncoding` (mapped from `subEncodingIdx`: `Auto`, `Utf8`, `Utf16Le`, `Windows1253`, `Windows1251`, `Windows1250`, `Windows1256`, `Windows1252`), `SubtitleCollisionPolicy`, and `HiSuffixPolicy`.
   - Use `subVideoPath` when non-empty, else `<dir>/<sanitizedStem>.<ext>`.

Add headless enum-mapping helpers in `CapTabsModel.{h,cpp}` so they are unit-tested without ImGui.

---

### Phase C: Live Artwork Previews (`TextureCache`)

- Keep `TextureCache` gated behind `TFM_HAS_IMGUI_IMAGES` (`TFM_IMGUI_ENABLE_IMAGES=AUTO`).
- Optional decoder seam: check for system `stb/stb_image.h` in `cmake/Dependencies.cmake` (`TFM_HAS_STB_IMAGE`). When absent, previews gracefully stay disabled (no build failure, no vendored bloat).
- When present:
  - Worker downloads `previewUrl` (or `url`) with `kMaxImageBytes` (4 MiB) cap, validates `sniffImageMagic()`, decodes RGBA (`<= kMaxImageDim` 4096x4096), returns pixels in a bounded `CapTaskPayload`.
  - UI thread calls `textureCache.uploadRgba(...)` and renders `ImGui::Image(...)` inside a hover tooltip or small preview box on the **Artwork** tab.

---

### Phase D: Live `BatchRetryRunner` Execution

- In `main.cpp`, replace the stub `Retry Due` lambda when `!uiArgs.offline`:
  - Look up `registry.findById(item.providerId)`.
  - If missing or unconfigured -> `RetryDisposition::PermanentFail` or `RetryableFail` with `ScraperError::InvalidConfig`.
  - Otherwise build a `ScraperQuery` from `item.itemKey` and dispatch `IMetadataScraper::search()` (respecting `CancelToken`).
  - Map `ScraperError::Ok` -> `Succeeded`; `RateLimited` / `NetworkError` -> `RetryableFail`; `Unauthorized` / `InvalidConfig` -> `RetryableFail`; `Canceled` -> `Canceled`.
  - Keep offline mode returning `RetryableFail` (`InvalidConfig`) safely without network calls.

---

### Phase E: Optional Standalone Parity Extras

- **Trakt OAuth device-code modal:** Only shown when active provider is `"trakt"` — calls `TraktAuthClient::requestDeviceCode()` / `pollDeviceToken()` on `ScraperUiWorker`, saves redacted token state via `TraktAuthStore`, and displays only redacted token status.
- **`ActorThumbCache` button:** Optional action on **Metadata** tab after `fetchMovie()` when a safe output dir is set.
- **Field Provenance:** Deferred from standalone `tfm-scraper-gui` (belongs to the SQLite catalog managed by `tfm-gui` and `tfm-cli scraper prov`).

---

## 3. Verifiable Implementation Steps

Each step follows `Step -> verify: [check]`:

1. **Phase A (Formatters + 3 unwired handlers):**
   - Add formatters in `CapTabsModel.{h,cpp}`, handle `MetaEpisodeGroups`, `MetaMovieSet`, `MusicFetch` in `main.cpp`.
   - Verify: unit tests for all 5 formatters (empty & populated entities) + `tfm-scraper-gui` compiles cleanly.
2. **Phase B (Artwork save + Subtitle transcode/collision/HI-suffix save):**
   - Add enum mappers in `CapTabsModel.{h,cpp}`, add collision/HI controls in `CapTabsView.{h,cpp}`, wire `ArtworkDownloader::downloadArtwork()` and `SubtitleDownloader::saveSidecar()` in `main.cpp`.
   - Verify: unit tests for enum mappers & safe path handling + full `ctest` passes.
3. **Phase C (Optional live previews via `TextureCache`):**
   - Detect `stb_image.h` in `cmake/Dependencies.cmake`; guard preview decode cleanly when absent.
   - Verify: both with and without preview decoder compile with zero warnings.
4. **Phase D (Live `BatchRetryRunner` dispatch):**
   - Replace stub handler for online mode while preserving safe offline behavior.
   - Verify: unit test for retry-disposition mapping + full `ctest` passes.
5. **Phase E (Optional Trakt OAuth / `ActorThumbCache`):**
   - Implement only if standalone Trakt auth or actor thumb caching is requested.
6. **Compliance gate:**
   - Run `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.
