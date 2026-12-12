# Detailed Implementation Plan: Artwork & Trailer Chooser / Downloader

> Parent roadmap: [future_features.md](future_features.md) | Scraper SPI: [../libs/ScraperCore/IScraper.h](../libs/ScraperCore/IScraper.h)

## 1. Objective & Architectural Constraints

Provide an end-to-end **Artwork & Trailer Chooser / Downloader** allowing users to search, preview, rank, and download posters, fanart, clearlogos, banners, discart, album covers, and trailers from **TMDb**, **Fanart.tv**, and **TheAudioDB**, saving assets atomically via configurable Kodi/Jellyfin/tinyMediaManager naming templates across `tfm-gui`, `tfm-cli`, and `tfm-tui`.

### Non-Negotiable Invariants
- **Tier 1 Zero-Qt Isolation (`libs/ScraperCore`):** All provider queries, candidate ranking, naming template rendering, magic-byte validation, and atomic downloads live in pure C++17 with zero Qt dependencies and injectable `IHttpClient` + `IFileSystem` seams.
- **Backward Compatibility:**
  - Keep existing `IArtworkScraper::fetchArtwork()` intact; add `fetchArtworkCandidates()` with a default adapter implementation.
  - Append new fields to `TrailerResult` at the end of the struct to preserve aggregate-initializer compatibility.
  - Default collision policy is `SkipExisting` (safe, non-destructive).
- **Security & Untrusted-Input Safety:**
  - Validate remote URLs strictly (`https://` or `http://` only; reject `file://`, control characters, whitespace, and leading `-` for subprocess arguments).
  - Enforce hard payload caps (`kMaxArtworkBytes = 16 MiB`, `kMaxTrailerBytes = 64 MiB`), sniff image magic bytes (`JPEG`, `PNG`, `WebP`) before saving, and validate all rendered target paths with `RelativePath::create()` + `RenamerEngine::sanitizeSegment()` (preventing path traversal and Windows reserved names).
  - Never echo API keys in CLI output, logs, or UI error messages.
  - Zero `std::regex` on untrusted network payloads; strict `static_cast` (MISRA Rule 7.0.6 / CERT INT31-C); locale-independent ASCII helpers (CERT STR37-C).

---

## 2. System Architecture

### ASCII Diagram: Artwork & Trailer Chooser Pipeline

```
+-------------------------------------------------------------------------------+
|                 ARTWORK & TRAILER CHOOSER / DOWNLOADER                        |
|                                                                               |
|  [Providers (libs/ScraperCore, behind IHttpClient + RateLimiter + Cache)]     |
|   • TmdbScraper       -> IArtworkScraper (Poster/Fanart/ClearLogo + dims)     |
|                       -> ITrailerScraper (/movie/{id}/videos, /tv/{id}/videos)|
|   • FanartScraper     -> Movie/TV/Artist/Album (Poster/Fanart/Logo/Banner/CD) |
|   • TheAudioDbScraper -> Artist/Album (Cover/Fanart/Banner/Logo/CDArt)        |
|       │                                                                       |
|       ▼  ArtworkCandidate[] & TrailerResult[]                                 |
|  [ArtworkDownloader (libs/ScraperCore, pure C++17)]                           |
|   • Deterministic ranking (lang -> textless -> resolution -> likes -> source) |
|   • Naming templates (${stem}, ${kind}, ${lang}, ${index}, ${ext})            |
|   • Magic-byte sniff (JPEG/PNG/WebP), RelativePath validation, writeAtomic()  |
|   • Trailer save: direct HTTP(S) stream OR Kodi `.strm` OR optional `yt-dlp`  |
|       │                                                                       |
|       ├───────────────────────┬────────────────────────┐                      |
|       ▼                       ▼                        ▼                      |
|  [tfm-cli]               [tfm-tui]                [FileManagerQt + tfm-gui]   |
|  • `artwork search|dl`   • `ArtworkPicker` modal  • ArtworkChooserModel +     |
|  • `trailer search|save`   ('a' shortcut)           ArtworkCache LRU thumbs   |
|                                                   • TrailerTableModel         |
|                                                   • ArtworkChooserDialog      |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Component Flow

```mermaid
flowchart TD
    UI["tfm-gui ArtworkChooserDialog / tfm-cli / tfm-tui"] --> CTRL["FileManagerController / CliApp"]
    CTRL --> TMDB["TmdbScraper (Artwork + Trailers)"]
    CTRL --> FANART["FanartScraper (Movie/TV/Music Artwork)"]
    CTRL --> TADB["TheAudioDbScraper (Artist/Album Artwork)"]
    TMDB & FANART & TADB --> DL["ArtworkDownloader (Rank + Template + Magic Sniff + Atomic Save)"]
    DL --> FS["IFileSystem::writeAtomic()"]
    UI --> CACHE["ArtworkCache (Bounded LRU QPixmap)"]
```

---

## 3. Data Model & API Design (Tier 1 — `libs/ScraperCore`)

### 3.1 `ScraperTypes.h` & `IScraper.h`

Add rich candidate metadata while preserving legacy structs:

```cpp
enum class ArtworkCollisionPolicy : std::uint8_t {
    SkipExisting = 0U, ///< Do not overwrite existing artwork file (default).
    Overwrite,         ///< Atomically replace existing file.
    AppendIndex        ///< Save as poster-1.jpg, poster-2.jpg, etc.
};

enum class TrailerSaveMode : std::uint8_t {
    StrmLink = 0U,     ///< Save Kodi-compatible `<stem>-trailer.strm` (zero deps).
    DirectDownload,    ///< Download direct HTTP(S) video payload (<= 64 MiB).
    ExternalYtDlp      ///< Invoke `yt-dlp` via ProcessPipe (argv-only, no shell).
};

struct ArtworkCandidate final {
    std::string url{};                       ///< Full-resolution image URL.
    std::string previewUrl{};                ///< Thumbnail preview URL (empty -> use url).
    tfm::media::ArtworkKind kind{tfm::media::ArtworkKind::Poster};
    std::string language{};                  ///< Lowercase ISO-639-1 (empty = textless).
    std::uint32_t width{0U};                 ///< Width in pixels (0 if unknown).
    std::uint32_t height{0U};                ///< Height in pixels (0 if unknown).
    std::uint32_t likes{0U};                 ///< Provider likes/vote count.
    float voteAverage{0.0F};                 ///< Provider score [0.0, 10.0].
    std::optional<ScraperId> providerId{};   ///< Originating scraper slug.
};
```

Extend `TrailerResult` additively (appended after existing `name`, `url`, `quality`):
- `std::string site{};` (`"YouTube"`, `"Vimeo"`, `"Direct"`)
- `std::string language{};` (e.g. `"en"`)
- `bool official{false};`
- `std::optional<ScraperId> providerId{};`

Extend `IArtworkScraper` with a backward-compatible virtual method:
```cpp
[[nodiscard]] virtual ScraperError fetchArtworkCandidates(
    const tfm::media::ExternalId& extId,
    ScraperMediaKind kind,
    LanguageCode lang,
    std::vector<ArtworkCandidate>& outCandidates);
```
The default implementation delegates to `fetchArtwork()` and wraps each `ArtworkRef` into an `ArtworkCandidate`.

### 3.2 Provider Enhancements

| Provider | Media Kinds | Endpoints | Metadata Extracted |
| :--- | :--- | :--- | :--- |
| **`TmdbScraper`** | `Movie`, `TvShow` | `/movie/{id}/images`, `/tv/{id}/images`, `/movie/{id}/videos`, `/tv/{id}/videos` | Posters, Backdrops (`Fanart`), Logos (`ClearLogo`) with `width`, `height`, `iso_639_1`, `vote_count`, `vote_average`, `w342` preview URL; `ITrailerScraper` (`YouTube`/`Vimeo` trailers & teasers with `size`, `official`, `iso_639_1`). |
| **`FanartScraper`** | `Movie`, `TvShow`, `Artist`, `Album` | `/movies/{id}`, `/tv/{id}`, `/music/{mbid}`, `/music/albums/{mbid}` | Movie/TV posters, fanart, banners, HD clearlogos, discart; Music artist fanart/banner/logo/thumb and album cover/cdart with `lang`, `likes`, and `/preview/` URL. |
| **`TheAudioDbScraper`** | `Artist`, `Album` | `/artist.php`, `/album.php` | Artist thumb, fanart (1-4), banner, clearlogo; Album cover (`strAlbumThumb`), CDArt (`strAlbumCDart`), with `/preview` suffix thumbnail URL. |

### 3.3 `ArtworkDownloader.{h,cpp}` (`libs/ScraperCore`)

- **Configurable Naming Templates (`ArtworkNamingConfig`):**
  - Default Kodi/tinyMediaManager templates:
    - `posterTemplate`: `"poster.${ext}"` (or `"${stem}-poster.${ext}"` when `useStemPrefix = true`)
    - `fanartTemplate`: `"fanart.${ext}"`
    - `bannerTemplate`: `"banner.${ext}"`
    - `clearLogoTemplate`: `"clearlogo.${ext}"`
    - `thumbTemplate`: `"thumb.${ext}"`
    - `discArtTemplate`: `"discart.${ext}"`
    - `albumCoverTemplate`: `"folder.${ext}"`
    - `trailerTemplate`: `"${stem}-trailer.${ext}"`
  - Supported tokens: `${stem}`, `${kind}`, `${lang}`, `${index}`, `${ext}`. Unknown or unclosed tokens return `ArtworkError::InvalidTemplate`.
  - Every rendered path segment is sanitized via `RenamerEngine::sanitizeSegment()` and validated with `RelativePath::create()`.
- **Image Magic-Byte Sniffing (`sniffImageExt` — `noexcept`, zero-heap):**
  - `FF D8 FF` -> `"jpg"`
  - `89 50 4E 47 0D 0A 1A 0A` -> `"png"`
  - `52 49 46 46 .. .. .. .. 57 45 42 50` -> `"webp"`
  - Unrecognized / HTML error pages rejected with `ArtworkError::InvalidImage`.
- **Deterministic Ranking:**
  - `rankArtwork(std::vector<ArtworkCandidate>&, LanguageCode preferredLang)`
  - `rankTrailers(std::vector<TrailerResult>&, LanguageCode preferredLang)`
- **Download & Atomic Save:**
  - `downloadArtwork(IHttpClient&, IFileSystem&, targetDir, stem, candidate, namingCfg, collision, outSavedPath)`
  - `saveTrailerStrm(IFileSystem&, targetDir, stem, trailer, namingCfg, collision, outSavedPath)`
  - `downloadTrailerDirect(IHttpClient&, IFileSystem&, targetDir, stem, trailer, namingCfg, collision, outSavedPath)`
- **Multi-Provider Aggregator:**
  - `aggregateArtwork(providers, extId, kind, lang, outCandidates)` deduplicating by normalized URL and applying deterministic ranking.

---

## 4. Step-by-Step Implementation Plan

### Step 1: Extend `ScraperTypes`, `IScraper`, `TmdbScraper`, `FanartScraper`, and `TheAudioDbScraper`
- **Files:**
  - `libs/ScraperCore/ScraperTypes.h`, `libs/ScraperCore/IScraper.h`
  - `libs/ScraperCore/TmdbScraper.{h,cpp}` (rich `fetchArtworkCandidates` + `ITrailerScraper`)
  - `libs/ScraperCore/FanartScraper.{h,cpp}` (rich `fetchArtworkCandidates` + Artist/Album endpoints)
  - `libs/ScraperCore/TheAudioDbScraper.{h,cpp}` (rich `fetchArtworkCandidates` for Artist/Album)
- **Verify:**
  - Extend `tests/ScraperCoreTests/TestProviders.cpp` and `TestMusicScrapers.cpp` with offline `MockHttpClient` fixtures covering TMDb images+videos, Fanart.tv movie/TV/artist/album with `likes`/`lang`, and TheAudioDB album cover + CDArt.
  - All existing scraper tests pass unchanged.

### Step 2: Implement `ArtworkDownloader` (Ranking, Naming Templates, Magic Sniff, Atomic Save)
- **Files:**
  - `libs/ScraperCore/ArtworkDownloader.h` & `libs/ScraperCore/ArtworkDownloader.cpp` (registered in `libs/ScraperCore/CMakeLists.txt`)
- **Verify:**
  - New `tests/ScraperCoreTests/TestArtworkDownloader.cpp` covering:
    - Zero-heap `ZeroHeapGuard` verification on `sniffImageExt()` and `isSafeHttpUrl()`.
    - Template rendering (`poster.jpg`, `${stem}-clearlogo.png`, `folder.jpg`, `${stem}-trailer.strm`), unknown token rejection, path traversal (`..`) rejection, Windows reserved name sanitization.
    - Image magic-byte detection (`JPEG`, `PNG`, `WebP`) and rejection of HTML/truncated/oversized (> 16 MiB) payloads.
    - Collision policies (`SkipExisting`, `Overwrite`, `AppendIndex`).
    - Deterministic ranking for artwork (language > textless > resolution > likes) and trailers (official > language > quality).
    - Multi-provider aggregation & URL deduplication.
    - Fault injection (`IHttpClient` 404/429/500, `MockFileSystem::setNextError`).

### Step 3: CLI, TUI & Qt6 GUI Integration
- **CLI (`apps/cli`):**
  - `CliTypes.h`, `CliParser.cpp`, `CliApp.{h,cpp}`:
    - Add `tfm-cli artwork <search|download>` and `tfm-cli trailer <search|save>` with `--json`, `--type`, `--template`, `--lang`, `--mode`, `--overwrite`.
- **TUI (`apps/tui`):**
  - `TuiTypes.h`, `TuiRenderer.cpp`, `TuiState.{h,cpp}`:
    - Add `TuiModalKind::ArtworkPicker` (`'a'` keybinding) rendering ranked artwork/trailer candidates.
- **Tier 2 (`libs/FileManagerQt`) & Tier 3 (`apps/gui-qt`):**
  - `libs/FileManagerQt/ArtworkChooserModel.{h,cpp}` (`QAbstractListModel` with `ArtworkCache` LRU thumbnails) and `TrailerTableModel.{h,cpp}` (`QAbstractTableModel`).
  - `libs/FileManagerQt/FileManagerController.{h,cpp}`: expose `artworkModel()`, `trailerModel()`, `setArtworkCandidates()`, `setTrailers()`, and `saveArtworkTemplatePreview()`.
  - `apps/gui-qt/ArtworkChooserDialog.{h,cpp}`: tabbed chooser (`Posters`, `Fanart`, `ClearLogos`, `Banners`, `DiscArt`, `Trailers`) with icon-grid preview, language/provider filter, editable naming template with live filename preview, and Save button.
  - `apps/gui-qt/MainWindow.{h,cpp}`: add `Artwork & Trailers...` toolbar/action opening `ArtworkChooserDialog`.
- **Verify:**
  - Extend `tests/CliTuiTests/TestCliParser.cpp`, `TestCliApp.cpp`, `TestTuiApp.cpp`, and `tests/FileManagerQtTests/TestFileManagerQt.cpp` (offscreen dialog & model tests).

### Step 4: Full Verification, Sanitizer & Compliance Gate
- **Checks:**
  - Full `RelWithDebInfo` build with `/W4` + `/WX` (and `-Wall -Wextra -pedantic -Werror` on Linux).
  - Full CTest suite (100% pass, including `TestFileManagerQt`).
  - All 4 static compliance scripts:
    - `verify_iwyu_cstdint.py --strict`
    - `verify_function_lengths.py libs apps tests`
    - `verify_type_conversions.py libs apps tests`
    - `verify_relative_paths.py --strict`
  - Mark **Artwork & Trailer Chooser / Downloader** as *Done* in [future_features.md](future_features.md).

---

## 5. Risk & Edge-Case Matrix

| Edge Case | Mitigation | Test Coverage |
| :--- | :--- | :--- |
| Provider returns HTML 200 error page for image URL | `sniffImageExt()` verifies JPEG/PNG/WebP magic bytes; rejects non-images | `TestArtworkDownloader` HTML-body rejection test |
| Oversized remote image (> 16 MiB) or trailer (> 64 MiB) | `HttpRequest::maxBodyBytes` + explicit post-read size check | `TestArtworkDownloader` size-cap test |
| Malicious URL (`file:///etc/passwd`, `-o /tmp/x`, CRLF) | `isSafeHttpUrl()` enforces `http://` or `https://` and printable ASCII | `TestArtworkDownloader` URL-validation MC/DC test |
| Path traversal in naming template (`../evil.jpg`) | `RenamerEngine::sanitizeSegment()` + `RelativePath::create()` | `TestArtworkDownloader` traversal rejection test |
| Existing `poster.jpg` on disk | Default `SkipExisting`; opt-in `Overwrite` or `AppendIndex` (`poster-1.jpg`) | `TestArtworkDownloader` collision policy tests |
| Duplicate URLs across TMDb + Fanart.tv | `aggregateArtwork()` deduplicates by URL before ranking | `TestArtworkDownloader` aggregation test |
| High-DPI / large thumbnail memory bloat in GUI | Bounded LRU `ArtworkCache` (`128` entries) scales pixmaps before caching | `TestFileManagerQt` `ArtworkChooserModel` + `ArtworkCache` test |
