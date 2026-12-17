# Implementation Plan: Trailer Providers & Direct Download (TMDb, HD-Trailers.net, yt-dlp)

> Related docs: [artwork_trailer_chooser_plan.md](artwork_trailer_chooser_plan.md) | [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [ArtworkDownloader.h](../libs/ScraperCore/ArtworkDownloader.h) | [ProcessPipe.h](../libs/MediaCore/ProcessPipe.h)

## 1. Objective & Scope

Complete end-to-end trailer discovery, multi-provider aggregation, and local persistence across `ScraperCore`, `MediaCore`, `tfm-cli`, `FileManagerQt`, and `tfm-gui`:

1. **TMDb Trailers (`TmdbScraper`):** Retain and verify `/movie/{id}/videos` and `/tv/{id}/videos` (YouTube/Vimeo) integration with multi-provider aggregation.
2. **HD-Trailers.net Provider (`HdTrailersScraper`, slug `"hdtrailers"`):** Add a pure C++17 `ITrailerScraper` that extracts direct `.mp4`/`.mov` trailer URLs and resolution labels (`1080p`, `720p`, `480p`) from HD-Trailers.net movie pages using a bounded, zero-`std::regex` HTML scanner over `IHttpClient` + `RateLimiter` + `ResponseCache`.
3. **Multi-Provider Aggregation (`ArtworkDownloader::aggregateTrailers`):** Query multiple `ITrailerScraper*` providers (`TmdbScraper` + `HdTrailersScraper`), deduplicate by normalized URL, and rank deterministically via `rankTrailers()`.
4. **External `yt-dlp` Direct Download (`ArtworkDownloader::downloadTrailerYtDlp`):** Implement `TrailerSaveMode::ExternalYtDlp` using `tfm::media::runProcessPipe()` (zero shell invocation, explicit `argv`, `--` URL delimiter, strict `isSafeHttpUrl()` validation, cooperative `CancelToken`, wall-clock timeout, and atomic `.part` -> final rename).
5. **Config, Doctor, CLI & Qt Wiring:** Persist optional `AppConfig::ytDlpPath` in `config.json`, detect `yt-dlp` in `tfm-cli doctor`, expose `--mode strm|direct|yt-dlp` in `tfm-cli trailer save`, and wire `TrailerSaveMode::ExternalYtDlp` in `FileManagerController` & `ArtworkChooserDialog`.

---

## 2. Architecture & Security Boundaries

```text
+-------------------------------------------------------------------------------+
|               TRAILER PROVIDERS & YT-DLP DOWNLOAD PIPELINE                    |
|                                                                               |
|  [Discovery: ITrailerScraper Providers]                                       |
|    ├── TmdbScraper       (/movie/{id}/videos, /tv/{id}/videos -> YT / Vimeo)  |
|    └── HdTrailersScraper (/movie/<slug>/ -> direct .mp4 / .mov 1080p/720p)    |
|         │                                                                     |
|         ▼                                                                     |
|  [ArtworkDownloader::aggregateTrailers() + rankTrailers()]                    |
|    • Deduplicates by URL; sorts official -> lang -> resolution -> Direct/YT   |
|         │                                                                     |
|         ├── TrailerSaveMode::StrmLink       -> atomic `<stem>-trailer.strm`   |
|         ├── TrailerSaveMode::DirectDownload -> IHttpClient GET (<= 64 MiB)    |
|         └── TrailerSaveMode::ExternalYtDlp  -> ProcessPipe (zero shell):      |
|               1. Validate URL via isSafeHttpUrl() (no '-', no NUL, http(s))   |
|               2. Resolve yt-dlp binary (explicit AppConfig::ytDlpPath / PATH) |
|               3. Spawn argv-only: yt-dlp --no-playlist --no-exec              |
|                  -f "bestvideo[height<=H]..." --merge-output-format mp4       |
|                  -o <tmp.part.mp4> -- <url>                                   |
|               4. Verify size cap + atomic rename -> `<stem>-trailer.mp4`      |
+-------------------------------------------------------------------------------+
```

```mermaid
flowchart TD
    REQ["User / CLI / GUI Trailer Action"] --> AGG["ArtworkDownloader::aggregateTrailers"]
    AGG --> TMDB["TmdbScraper (YouTube / Vimeo)"]
    AGG --> HDT["HdTrailersScraper (Direct MP4 / MOV)"]
    TMDB --> RANK["Deduplicate + rankTrailers()"]
    HDT --> RANK
    RANK --> MODE{"TrailerSaveMode"}
    MODE -->|StrmLink| STRM["saveTrailerStrm() -> .strm"]
    MODE -->|DirectDownload| DIR["downloadTrailerDirect() (IHttpClient <= 64 MiB)"]
    MODE -->|ExternalYtDlp| YTDLP["downloadTrailerYtDlp() (ProcessPipe argv-only)"]
    YTDLP --> ATOMIC["Verify Cap + IFileSystem::renameAtomic()"]
```

---

## 3. Detailed Implementation Steps

### Step 1 — `HdTrailersScraper` Provider (`libs/ScraperCore/HdTrailersScraper.{h,cpp}`)
- Implement `HdTrailersScraper final : public ITrailerScraper` with slug `"hdtrailers"` and `ScraperCaps{metadata=false, artwork=false, trailers=true}`.
- Pure helper `[[nodiscard]] static std::string toMovieSlug(std::string_view title);` (locale-independent ASCII lowercase, alphanumeric runs joined by `-`, zero `<cctype>`, zero `std::regex`).
- `fetchTrailers(extId, lang, outTrailers)`:
  - Builds `<base>/movie/<slug>/` (default `https://www.hd-trailers.net`, overridable via `ScraperConfig::baseUrl`).
  - Fetches via `fetchCachedGet()` with `RateLimiter` and `ResponseCache`.
  - Hand-written bounded HTML scanner (`parseMoviePageHtml()`) finds `<tr itemprop="trailer">` / `<a href="...">` entries ending in `.mp4` or `.mov` (or Apple/Yahoo/HD-Trailers direct streams), extracts quality (`1080p`, `720p`, `480p`), trailer title, `site = "HD-Trailers"`, `language = "en"`, and `official = true` when title contains `"trailer"` or `"teaser"`.
  - Validates every extracted URL with `ArtworkDownloader::isSafeHttpUrl()` before appending.
- Register `HdTrailersScraper` in `ScraperRegistry::registerBuiltins()` (25 built-in providers) and `libs/ScraperCore/CMakeLists.txt`.
- Verify: deterministic offline `StubHttp` tests parse multi-resolution HD-Trailers HTML and reject malformed/non-HTTP URLs.

### Step 2 — Multi-Provider Trailer Aggregation & `yt-dlp` Downloader (`libs/ScraperCore/ArtworkDownloader.{h,cpp}`)
- Add `ArtworkError::ToolUnavailable` and `ArtworkError::Canceled` to `ArtworkError` (appended after existing enumerators).
- Add `struct YtDlpOptions final`:
  - `std::string binaryPath{};` (optional explicit `yt-dlp` / `yt-dlp.exe` path; falls back to `findExecutableInPath("yt-dlp")`).
  - `std::uint32_t maxHeight{1080U};` (clamped `[240..2160]`).
  - `std::uint32_t timeoutMs{180000U};` (hard wall-clock timeout).
  - `std::uint64_t maxFileBytes{256ULL * 1024ULL * 1024ULL};` (safety cap on downloaded file).
- Add `ArtworkDownloader::aggregateTrailers(providers, extId, kind, lang, outTrailers)`:
  - Iterates non-null `ITrailerScraper*` providers, merges results, deduplicates by exact `url`, and sorts via `rankTrailers()`.
- Add `ArtworkDownloader::buildYtDlpArgv(exePath, url, outTmpPath, opts)`:
  - Pure, testable argv builder emitting:
    `[exePath, "--no-playlist", "--no-exec", "--no-warnings", "--restrict-filenames", "-f", fmtExpr, "--merge-output-format", "mp4", "-o", outTmpPath, "--", url]`.
  - Guarantees zero shell parsing and `--` argument-injection defense.
- Add `ArtworkDownloader::downloadTrailerYtDlp(fs, targetDir, stem, trailer, cfg, policy, ytOpts, cancel, outSavedPath)`:
  - Validates `isSafeHttpUrl(trailer.url)` -> `ArtworkError::InvalidUrl` on failure.
  - Resolves target path via `renderName(cfg.trailerTemplate, ..., "mp4", ...)` + collision policy (`SkipExisting` / `Overwrite` / `AppendIndex`).
  - Resolves `yt-dlp` executable via explicit `ytOpts.binaryPath` or `findExecutableInPath("yt-dlp")` -> `ArtworkError::ToolUnavailable` if missing.
  - Runs `tfm::media::runProcessPipe(argv, pipeOpts, cancel, capturedOut)` writing to `<finalPath>.tfm.part.mp4`.
  - On `DecodeError::Canceled` -> removes temp file and returns `ArtworkError::Canceled`.
  - On success: verifies temp file exists via `fs.stat()`, size `> 0` and `<= ytOpts.maxFileBytes`, and calls `fs.renameAtomic(tmpPath, finalPath)`. Cleans up temp file on any error.
- Verify: unit tests verify `buildYtDlpArgv()`, unsafe URL rejection, missing-binary `ToolUnavailable`, pre-canceled `CancelToken` -> `Canceled`, and `SkipExisting` collision short-circuit.

### Step 3 — `AppConfig`, `tfm-cli`, and `FileManagerQt` / `tfm-gui` Wiring
- **`libs/MediaCore/AppConfig.{h,cpp}`:**
  - Add `std::string ytDlpPath{};` serialized/deserialized in `config.json`.
- **`apps/cli/Cli{Types.h,Parser.cpp,App.cpp}`:**
  - Add `--mode strm|direct|yt-dlp` and `--yt-dlp <path>` to `tfm-cli trailer save <dir> --url <url>`.
  - Add `yt-dlp` probe row to `tfm-cli doctor` (alongside `ffmpeg`, `ffprobe`, `gst-launch-1.0`, `whisper-cli`).
- **`libs/FileManagerQt/FileManagerController.{h,cpp}` & `apps/gui-qt/ArtworkChooserDialog.{h,cpp}`:**
  - Wire `TrailerSaveMode::ExternalYtDlp` into `FileManagerController::downloadTrailer()` (forwarding `moduleConfigs_.app.ytDlpPath` and `CancelToken`).
  - Expose `"Download via yt-dlp (.mp4)"` option in `ArtworkChooserDialog` trailer save controls.

### Step 4 — Documentation Sync
- Update [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) Section 2.4 (`Trailer Providers & Direct Download`) and [artwork_trailer_chooser_plan.md](artwork_trailer_chooser_plan.md) to reflect `HdTrailersScraper` and `TrailerSaveMode::ExternalYtDlp`.

---

## 4. Edge-Case, Security & Regression Test Matrix

| Test Suite | Coverage |
| :--- | :--- |
| [TestArtworkDownloader.cpp](../tests/ScraperCoreTests/TestArtworkDownloader.cpp) | `HdTrailersScraper::toMovieSlug()` ASCII normalization; `HdTrailersScraper` multi-resolution HTML parsing (`1080p`/`720p`/`480p`), malformed/empty HTML -> `NotFound`, non-HTTP `javascript:`/`file://` links skipped; `aggregateTrailers()` deduplication + ranking across `TmdbScraper` + `HdTrailersScraper`; `buildYtDlpArgv()` exact flags & `--` delimiter; `downloadTrailerYtDlp()` unsafe URL -> `InvalidUrl`, missing binary -> `ToolUnavailable`, pre-canceled token -> `Canceled`, `SkipExisting` -> `AlreadyExists`. |
| [TestAppConfigAndSqliteScan.cpp](../tests/MediaCoreTests/TestAppConfigAndSqliteScan.cpp) | `AppConfig::ytDlpPath` JSON round-trip in `config.json`. |
| [TestCliParser.cpp](../tests/CliTuiTests/TestCliParser.cpp) & [TestCliApp.cpp](../tests/CliTuiTests/TestCliApp.cpp) | `tfm-cli trailer save --mode yt-dlp --yt-dlp tfm_missing_ytdlp` returns `RuntimeError` cleanly; `--mode direct` / `--mode strm` parsing; invalid `--mode` -> `UsageError`; `tfm-cli doctor --json` includes `yt-dlp`. |
| [TestFileManagerQt.cpp](../tests/FileManagerQtTests/TestFileManagerQt.cpp) | `FileManagerController` trailer download with `TrailerSaveMode::ExternalYtDlp` and missing binary reports failure status cleanly without crashing. |
| **Full Verification Gate** | Zero-warning RelWithDebInfo build, full CTest suite (`243+` tests, 100% pass), `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`. |
