# Scraper Feature Parity Matrix & Remaining `tfm-scraper-gui` Gaps

> Related: [qt_gui_parity_plan.md](qt_gui_parity_plan.md) | [imgui_gap_closure_plan.md](imgui_gap_closure_plan.md) | [imgui_scraper_features_plan.md](imgui_scraper_features_plan.md) | [imgui_capability_tabs_plan.md](imgui_capability_tabs_plan.md) | [imgui_http_log_cache_doctor_plan.md](imgui_http_log_cache_doctor_plan.md) | [imgui_pins_retry_tab_plan.md](imgui_pins_retry_tab_plan.md) | [imgui_theme_dpi_images_plan.md](imgui_theme_dpi_images_plan.md)

Status audit comparing the standalone Dear ImGui scraper app (`tfm-scraper-gui`) against the Qt6 desktop GUI (`tfm-gui`), terminal UI (`tfm-tui`), and CLI (`tfm-cli`).

---

## 1. Missing / Unwired Items in `tfm-scraper-gui`

### 1.1 Already Shown in UI, Not Yet Handled in [apps/scraper-imgui/main.cpp](../apps/scraper-imgui/main.cpp)

| Action Enum | Core SPI Method | Tab |
| :--- | :--- | :--- |
| `CapActionKind::MetaEpisodeGroups` | `IMetadataScraper::fetchEpisodeGroups()` | **Metadata** |
| `CapActionKind::MetaMovieSet` | `IMetadataScraper::fetchMovieSet()` | **Metadata** |
| `CapActionKind::MusicFetch` | `IMusicScraper::fetchArtist()` / `fetchAlbum()` / `fetchSong()` | **Music** |

### 1.2 Not Yet Implemented in `tfm-scraper-gui`

| Gap | Current State | Relevant `ScraperCore` / Local API |
| :--- | :--- | :--- |
| **Artwork download to disk** | **Artwork** tab has filters and **Copy URL** only. | `ArtworkDownloader::downloadArtwork()` + `ArtworkCollisionPolicy` |
| **Image decode & preview thumbnails** | `TextureCache` compiles when `TFM_IMGUI_ENABLE_IMAGES=AUTO` (`TFM_HAS_IMGUI_IMAGES=ON`), but nothing fetches/decodes image bytes or renders `ImGui::Image(...)`. | `TextureCache` + `ThemeImagePolicy` + HTTP download |
| **Subtitle encoding conversion** | **Encoding** combo is rendered, but `SubSavePlain` writes raw bytes. | `SubtitleDownloader::transcodeToUtf8()` (or encoding helper) |
| **Subtitle filename & collision policy** | `SubSavePlain` writes `<dir>/subtitle.srt` directly. | `SubtitleCollisionPolicy`, `HiSuffixPolicy`, video stem |
| **Live retry execution** | **Retry Due** runs `BatchRetryRunner::runOnce()` in safe offline/stub mode (`InvalidConfig` / `NotSupported`). | Live `IMetadataScraper` dispatch handler |
| **Trakt OAuth device-code flow** | Not present in ImGui UI. | `TraktAuthClient`, `TraktAuthStore` |
| **Actor thumbnail caching** | Not present in ImGui UI. | `ActorThumbCache` |
| **Field provenance (`lock`/`unlock`)** | Not present in ImGui UI. | `SqliteCatalogStore` / `FieldProvenanceMap` |

---

## 2. Cross-App Parity Matrix

| Feature | `tfm-scraper-gui` (ImGui) | `tfm-gui` (Qt6) | `tfm-tui` (TUI) | `tfm-cli` (CLI) |
| :--- | :---: | :---: | :---: | :---: |
| **All 7 `configSchema()` widgets** | Yes | Yes (incl. `allowPrivateBaseUrl`) | Summary / policy cycle | Yes (`scraper config`) |
| **Default Base URL display** | Yes | Yes | No | Yes (`scraper show`) |
| **Redacted HTTP live log pane** | Yes | Yes (`HTTP Log` tab) | No | No |
| **HTTP Cache count/bytes + Prune/Clear** | Yes | Yes (settings dialog) | Attached (no actions) | Yes (`scraper cache`) |
| **Doctor (multi-provider table)** | Yes (sortable, 32) | Yes (`Doctor` tab) | Modal (`Doctor`) | Yes (`scraper doctor`) |
| **Metadata search / fetch** | Yes | Yes (incl. `EpisodeGroups` / `MovieSet`) | Yes | Yes |
| **Music search / fetch** | Yes | Partial (local catalog only) | No | Yes |
| **Artwork filter / preview / save** | Yes | Yes (`ArtworkCache`) | Yes (download) | Yes (download) |
| **Subtitles hash / search / ZIP / save** | Yes | Yes | Yes | Yes |
| **Trailers `.strm` / `yt-dlp`** | `.strm` + `Copy URL` | Yes | `.strm` | `.strm` + `yt-dlp` |
| **Match Pins & Rejections UI** | Yes (table + unpin / clear) | Yes (`Pins & Retry` tab) | No | Yes (`scraper pin`/`unpin`) |
| **Batch Retry Queue + Runner** | Yes | Yes (`Pins & Retry` tab) | No | Yes (`scraper retry`) |
| **Field provenance (`lock` / `unlock`)** | No | Yes (controller) | No | Yes (`scraper prov`) |
| **Trakt OAuth device flow** | Yes (inline + Poll Token) | Yes (`TraktSyncDialog`) | No | Yes (`scraper trakt`) |
| **Actor thumb caching** | Yes (`Cache Actors`) | Yes (controller + context menu) | Yes | Yes |
| **Dark/Light theme + DPI + Unicode TTF** | Yes | Qt theme | Terminal | N/A |
| **Full media library / SQLite / MQTT sync** | Out of scope | Yes | Yes | Yes |

---

## 3. Recommended Follow-Up Sequence

1. **Wire the 3 existing tab buttons:** `MetaEpisodeGroups`, `MetaMovieSet`, and `MusicFetch` in [apps/scraper-imgui/main.cpp](../apps/scraper-imgui/main.cpp) with headless formatting helpers in [apps/scraper-imgui/CapTabsModel.h](../apps/scraper-imgui/CapTabsModel.h) / [CapTabsModel.cpp](../apps/scraper-imgui/CapTabsModel.cpp).
2. **Complete Artwork & Subtitle saving:** Wire `ArtworkDownloader::downloadArtwork()` (with collision policy) and subtitle transcoding + video-stem / collision / HI-suffix sidecar naming.
3. **Optional live preview decoding:** Add bounded HTTP image fetch + decoder feeding `TextureCache` behind `TFM_IMGUI_ENABLE_IMAGES`.
4. **Live retry execution:** Replace the offline/stub handler in **Retry Due** with real provider dispatch when online.
5. **Optional parity extras:** Trakt OAuth device-code modal and `ActorThumbCache` action if needed in the standalone scraper tool.
