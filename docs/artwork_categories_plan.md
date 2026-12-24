# Implementation Plan: Extended Artwork Categories

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [implementation_plan.md](implementation_plan.md) | [client_feature_parity.md](client_feature_parity.md)

## 1. Problem Statement

Section **2.3 (Metadata Schema & NFO Compatibility — Artwork Categories)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) notes that `ArtworkKind` in [MediaValueObjects.h](../libs/MediaCore/MediaValueObjects.h#L34-L43) only defines 6 categories (`Poster`, `Fanart`, `Banner`, `ClearLogo`, `Thumb`, `DiscArt`), leaving tinyMediaManager / Kodi / Jellyfin / Fanart.tv artwork categories unsupported across scraping, local indexing, naming templates, CLI, and GUI:

- Missing movie/show categories: `ClearArt`, `KeyArt`, `CharacterArt`, `ExtraFanart`, `ExtraThumbs`.
- Missing TV season-level categories: `SeasonPoster`, `SeasonFanart`, `SeasonBanner`, `SeasonThumb`.

---

## 2. Target Architecture

### ASCII Diagram: Artwork Categories Pipeline

```
+-------------------------------------------------------------------------------+
|                    EXTENDED ARTWORK CATEGORIES PIPELINE                       |
|                                                                               |
|  [Sources]                                                                    |
|   • FanartScraper (movie/tv JSON)  ──┐                                        |
|   • Local disk (MediaLibraryIndexer) ┼─► tfm::media::ArtworkKind (15 values)  |
|   • CLI --art-kind <slug>          ──┘    0..5: existing (unchanged)          |
|                                           6..14: ClearArt, KeyArt,            |
|                                                  CharacterArt, ExtraFanart,   |
|                                                  ExtraThumbs, SeasonPoster,   |
|                                                  SeasonFanart, SeasonBanner,  |
|                                                  SeasonThumb                  |
|                                                                               |
|  [Templates & Storage]  (ArtworkDownloader)                                   |
|   • clearart.${ext}  | keyart.${ext}  | characterart.${ext}                   |
|   • extrafanart/fanart${index}.${ext} | extrathumbs/thumb${index}.${ext}      |
|   • season${index}-poster.${ext} / fanart / banner / thumb                    |
|                                                                               |
|  [Clients]                                                                    |
|   • GUI: ArtworkChooserDialog combo stores ArtworkKind in QVariant itemData   |
|   • CLI: tfm-cli artwork save --art-kind <slug> (auto-parsed)                 |
|   • TUI: ArtworkPicker renders artworkKindSlug() automatically                |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Category Classification & Saving Flow

```mermaid
flowchart TD
    SRC1["FanartScraper JSON"] --> MAP["ArtworkKind (0..14)"]
    SRC2["MediaLibraryIndexer Local Sidecar"] --> MAP
    SRC3["CLI --art-kind Slug"] --> MAP

    MAP --> DL["ArtworkDownloader"]
    DL --> SLUG["artworkKindSlug() / parseArtworkKind()"]
    DL --> TMPL["selectTemplate() / renderName()"]
    DL --> RANK["artworkScore() (Fanart.tv bonus for logo/disc/clearart/charart)"]

    MAP --> GUI["ArtworkChooserDialog (data-driven combo)"]
    MAP --> TUI["TuiActions ArtworkPicker"]
```

---

## 3. Detailed Component Design

### 3.1 `ArtworkKind` Enum (`libs/MediaCore/MediaValueObjects.h`)

Append the 9 new enumerators after `DiscArt` (preserving `0..5` numeric values):

```cpp
enum class ArtworkKind : std::uint8_t {
    Poster = 0U,   ///< Vertical cover poster.
    Fanart,        ///< Widescreen backdrop/fanart.
    Banner,        ///< Wide banner strip.
    ClearLogo,     ///< Transparent title logo.
    Thumb,         ///< Landscape episode, scene, or movie thumb.
    DiscArt,       ///< Optical disc artwork.
    ClearArt,      ///< Transparent character/scene artwork with logo.
    KeyArt,        ///< Textless vertical key art poster.
    CharacterArt,  ///< Transparent character cutout artwork.
    ExtraFanart,   ///< Additional backdrop image (`extrafanart/`).
    ExtraThumbs,   ///< Additional scene thumbnail (`extrathumbs/`).
    SeasonPoster,  ///< Season-level vertical poster.
    SeasonFanart,  ///< Season-level backdrop/fanart.
    SeasonBanner,  ///< Season-level wide banner.
    SeasonThumb    ///< Season-level landscape thumbnail.
};
```

### 3.2 `ArtworkDownloader` (`libs/ScraperCore/ArtworkDownloader.{h,cpp}`)

1. **`ArtworkNamingConfig` new fields (backward-compatible defaults):**
   - `std::string clearArtTemplate{"clearart.${ext}"};`
   - `std::string keyArtTemplate{"keyart.${ext}"};`
   - `std::string characterArtTemplate{"characterart.${ext}"};`
   - `std::string extraFanartTemplate{"extrafanart/fanart${index}.${ext}"};`
   - `std::string extraThumbsTemplate{"extrathumbs/thumb${index}.${ext}"};`
   - `std::string seasonPosterTemplate{"season${index}-poster.${ext}"};`
   - `std::string seasonFanartTemplate{"season${index}-fanart.${ext}"};`
   - `std::string seasonBannerTemplate{"season${index}-banner.${ext}"};`
   - `std::string seasonThumbTemplate{"season${index}-thumb.${ext}"};`
2. **`artworkKindSlug()` & `parseArtworkKind()` (zero-heap, `noexcept`):**
   - Canonical slugs: `clearart`, `keyart`, `characterart`, `extrafanart`, `extrathumbs`, `seasonposter`, `seasonfanart`, `seasonbanner`, `seasonthumb`.
   - Accepted aliases in `parseArtworkKind()`:
     - `"landscape"` -> `Thumb`
     - `"hdclearart"` / `"art"` -> `ClearArt`
     - `"character"` -> `CharacterArt`
     - `"season-poster"` -> `SeasonPoster`
     - `"season-fanart"` -> `SeasonFanart`
     - `"season-banner"` -> `SeasonBanner`
     - `"season-thumb"` -> `SeasonThumb`
3. **`selectTemplate()`:**
   - Map all 9 new `ArtworkKind` values to their corresponding `ArtworkNamingConfig` fields.
   - When `cfg.useStemPrefix == true`, keep `${stem}-${kind}.${ext}` only for single-item movie/TV kinds; keep subfolder/season templates for `ExtraFanart`, `ExtraThumbs`, and `Season*` so Kodi folder layouts remain intact.
4. **`artworkScore()`:**
   - Extend the existing Fanart.tv provider bonus (`+2000000ULL`) to `ClearArt` and `CharacterArt` (alongside `ClearLogo` and `DiscArt`).

### 3.3 `FanartScraper` (`libs/ScraperCore/FanartScraper.cpp`)

Extend `fetchArtworkCandidates()` mapping:
- **Movies:**
  - `hdmovieclearart`, `movieart` -> `ArtworkKind::ClearArt`
  - `moviethumb` -> `ArtworkKind::Thumb`
  - `moviebackground` (keep existing `Fanart`)
- **TV Shows:**
  - `hdclearart`, `clearart` -> `ArtworkKind::ClearArt`
  - `characterart` -> `ArtworkKind::CharacterArt`
  - `tvthumb` -> `ArtworkKind::Thumb`
  - `seasonposter` -> `ArtworkKind::SeasonPoster`
  - `seasonbanner` -> `ArtworkKind::SeasonBanner`
  - `seasonthumb` -> `ArtworkKind::SeasonThumb`
- **No network/API schema changes:** Fanart.tv already returns these keys in the same JSON response.

### 3.4 `MediaLibraryIndexer` (`libs/MediaCore/MediaLibraryIndexer.cpp`)

Update `classifyArtworkKind()` (keeping it `noexcept` and zero-heap, inspecting full relative path or parent folder name when available):
- Add helper overload `classifyArtworkPath(std::string_view relPath) noexcept`:
  - If parent folder segment equals `"extrafanart"` (ASCII case-insensitive) -> `ExtraFanart`.
  - If parent folder segment equals `"extrathumbs"` -> `ExtraThumbs`.
  - If stem starts with `"season"` (case-insensitive, followed by digits or `"-all"`):
    - ending with `"poster"` -> `SeasonPoster`
    - ending with `"fanart"` -> `SeasonFanart`
    - ending with `"banner"` -> `SeasonBanner`
    - ending with `"thumb"` -> `SeasonThumb`
  - Otherwise delegate to `classifyArtworkKind(fileName)`:
    - ends with `"clearart"` -> `ClearArt`
    - ends with `"keyart"` -> `KeyArt`
    - ends with `"characterart"` -> `CharacterArt`
    - ends with `"landscape"` -> `Thumb`
    - existing checks for `fanart`/`backdrop`, `banner`, `clearlogo`/`logo`, `thumb`, `disc`/`cdart`, fallback `Poster`.
- Update the 3 call sites in `MediaLibraryIndexer.cpp` (lines ~533, ~649, ~960) to pass `e->path.str()` to `classifyArtworkPath()`.

### 3.5 GUI & CLI (`apps/gui-qt/ArtworkChooserDialog.cpp`, `apps/cli/CliParser.cpp`)

1. **`ArtworkChooserDialog`:**
   - Replace hardcoded `addItems(...)` + index `switch` with explicit `(label, QVariant)` entries storing `static_cast<int>(ArtworkKind)` (or `-1` for `"All"`).
   - Expose all 15 categories cleanly in `kindFilterCombo_` so selecting any category filters `ArtworkChooserModel::setKindFilter()`.
2. **`CliParser.cpp`:**
   - Update `--art-kind` usage string to document the new slugs (parsing already delegates to `ArtworkDownloader::parseArtworkKind()`).

---

## 4. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Extend `ArtworkKind` (`MediaValueObjects.h`) + `ArtworkDownloader.{h,cpp}` + `FanartScraper.cpp` | `TestScraperCore` compiles cleanly with 0 warnings and passes new slug/alias/template/Fanart tests |
| **2** | Add `classifyArtworkPath()` and update call sites in `MediaLibraryIndexer.cpp` | `TestMediaCore` compiles cleanly with 0 warnings and passes local sidecar classification tests |
| **3** | Update `ArtworkChooserDialog.cpp` (data-driven combo) and `CliParser.cpp` usage text | `TestCliTui`, `TestFileManagerQt`, and `tfm-gui` compile with 0 warnings |
| **4** | Full CTest regression suite, all 4 static compliance checks, and update [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | Full CTest + compliance scripts pass |

---

## 5. Edge-Case & Characterization Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `tests/ScraperCoreTests/TestArtworkDownloader.cpp` | 1. Round-trip `artworkKindSlug()` <-> `parseArtworkKind()` for all 15 `ArtworkKind` values.<br>2. Aliases (`landscape`, `hdclearart`, `character`, `season-poster`, etc.) case-insensitive parsing and unknown slug rejection.<br>3. `selectTemplate()` for every new kind (including `useStemPrefix = true` keeping `extrafanart/`, `extrathumbs/`, and `season*` paths).<br>4. `renderName()` with `extrafanart/fanart${index}.${ext}` and `season${index}-poster.${ext}`.<br>5. `FanartScraper` parses `hdmovieclearart`, `hdclearart`, `characterart`, `moviethumb`, `tvthumb`, `seasonposter`, `seasonbanner`, `seasonthumb`. |
| `tests/MediaCoreTests/TestMediaLibraryIndexer.cpp` | 1. Local sidecar discovery classifies `clearart.png`, `keyart.jpg`, `characterart.png`, `landscape.jpg`, `extrafanart/fanart1.jpg`, `extrathumbs/thumb1.jpg`, `season01-poster.jpg`, `season-all-banner.jpg`, `season02-fanart.jpg`, `season03-thumb.jpg`.<br>2. Case-insensitive matching and fallback to `Poster` for unknown image stems. |
| `tests/CliTuiTests/TestCliParser.cpp` | `--art-kind clearart`, `keyart`, `characterart`, `extrafanart`, `seasonposter` accepted; invalid slug rejected with `UsageError`. |
| `tests/FileManagerQtTests/TestFileManagerQt.cpp` | `ArtworkChooserDialog` combo filters newly added kinds accurately via `ArtworkChooserModel`. |
