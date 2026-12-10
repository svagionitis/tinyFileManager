# Subtitle Downloader (`ISubtitleScraper` & OpenSubtitles) — Implementation Plan

> Parent roadmap: [implementation_plan.md](implementation_plan.md) | Enhancements: [future_features.md](future_features.md)

## 1. Objective & VLsub Design Inspiration

Implement a zero-Qt Tier 1 subtitle hashing, searching, ranking, and atomic sidecar download engine in `libs/ScraperCore` (implementing `ISubtitleScraper` with **OpenSubtitles REST API v1**), integrated across `apps/cli`, `apps/tui`, `libs/FileManagerQt`, and `apps/gui-qt`.

### Lessons Adopted from VLC's `VLsub` Extension

| VLsub Capability | How `tinyFileManager` Adopts & Modernizes It |
| :--- | :--- |
| **64-bit OpenSubtitles File Hash (`moviehash`)** | Pure C++17 `OpenSubtitlesHash` reading only the first `64 KiB` + last `64 KiB` via `IFileSystem::readRange()` (O(1) seeks, zero full-file read even on 50 GB remuxes). |
| **Dual Search Workflow (Hash vs. Name)** | `SubtitleSearchMode` enum (`HashOnly`, `NameOnly`, `HashThenName` auto-fallback) + auto-extracted title/year/season/episode from the video filename stem (zero `std::regex`). |
| **Modern API Transport (REST v1 vs. legacy XML-RPC)** | VLsub originally used OpenSubtitles XML-RPC (`api.opensubtitles.org`, now deprecated/sunset). We target **OpenSubtitles REST API v1** (`https://api.opensubtitles.com/api/v1`) with `Api-Key` + `User-Agent` headers, rate limiting (`RateLimiter`), and `ResponseCache`. REST v1 returns uncompressed UTF-8 `.srt` directly (zero `zlib` dependency!). |
| **VLsub-Style Candidate Badges & Ranking** | Surfaces `Hash Match` (`moviehash_match`), `Hearing Impaired (HI)`, `AI Translated`, `Trusted Uploader`, `FPS`, and `Downloads` so exact-timing matches always sort to the top. |
| **Save Alongside Video** | Saves atomically via `IFileSystem::writeAtomic()` as `<stem>.<lang>.srt` (or `<stem>.<lang>.hi.srt` when configured) with collision protection (`SkipExisting`, `Overwrite`, `AppendIndex`). |
| **Interactive Dialog UX** | Qt6 `SubtitleSearchDialog` mirrors VLsub's focused layout: pre-filled hash + title/S/E fields, language selector, **"Search by Hash"** / **"Search by Name"** buttons, ranked result table, and **"Download Next to Video"**. |

---

## 2. System Architecture

### ASCII Diagram: Subtitle Hashing, Search & Sidecar Save Pipeline

```text
+-------------------------------------------------------------------------------+
|          SUBTITLE DOWNLOADER ARCHITECTURE (ISubtitleScraper SPI)              |
|                                                                               |
|  [Video File on Disk / MockFileSystem]                                        |
|        |                                                                      |
|        +-----------------------------------------+                            |
|        | (128 KiB O(1) readRange)                | (Filename stem / Metadata) |
|        v                                         v                            |
|  [OpenSubtitlesHash (Zero Qt)]             [SubtitleQueryBuilder (0 regex)]   |
|   • 64-bit LE sum of head 64 KiB            • Extracts Title, Year, S/E       |
|     + tail 64 KiB + fileSize                • Merges known IMDb/TMDb IDs      |
|   • 16-char lowercase hex (noexcept)        • Multi-language ISO codes        |
|        |                                         |                            |
|        +--------------------+--------------------+                            |
|                             v                                                 |
|  [ISubtitleScraper SPI — libs/ScraperCore (Zero Qt)]                          |
|   • OpenSubtitlesScraper (REST API v1: /subtitles, /download)                 |
|   • Future providers (SubDL, Podnapisi) plug behind same SPI                  |
|   • Guarded by IHttpClient (GET + POST), RateLimiter, ResponseCache           |
|                             |                                                 |
|                             v                                                 |
|  [SubtitleDownloader (libs/ScraperCore, Zero Qt)]                             |
|   • HashThenName orchestration + deterministic candidate ranking              |
|   • Payload validation (<= 4 MiB, zero NUL bytes, safe path bounds)           |
|   • Atomic write: <dir>/<stem>.<lang>[.hi].srt via IFileSystem::writeAtomic() |
|                             |                                                 |
|   +-------------------------+-------------------------+                       |
|   v                         v                         v                       |
|  [apps/cli]               [apps/tui]               [Tier 2: FileManagerQt]    |
|  • tfm-cli subs hash      • SubtitlePicker modal    • SubtitleTableModel      |
|  • tfm-cli subs search      ([HASH]/[HI] badges)    • FileManagerController   |
|  • tfm-cli subs download                           [Tier 3: apps/gui-qt]      |
|                                                     • SubtitleSearchDialog    |
|                                                       (VLsub-style UI)        |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: VLsub-Style Hash-First Search & Download Flow

```mermaid
flowchart TD
    VID["Selected Video File"] --> HASH["OpenSubtitlesHash::compute(fs, path)"]
    HASH --> MODE{"SubtitleSearchMode"}

    MODE -->|HashOnly or HashThenName| Q1["GET /api/v1/subtitles?moviehash=...&languages=..."]
    Q1 --> HIT{"Results Found?"}
    HIT -->|Yes| RANK["Rank Candidates (HashMatch > Human > Trusted > Downloads)"]
    HIT -->|No & HashThenName| Q2["Fallback: GET /api/v1/subtitles?query=...&season=...&episode=..."]
    HIT -->|No & HashOnly| EMPTY["Return ScraperError::NotFound"]

    MODE -->|NameOnly| Q2
    Q2 --> RANK

    RANK --> PICK["User Picks Candidate (GUI/TUI) or Best Auto-Pick (CLI)"]
    PICK --> DL1["POST /api/v1/download {file_id} -> Signed URL + Quota"]
    DL1 --> DL2["GET Signed URL (max 4 MiB, 0 NUL bytes)"]
    DL2 --> SAVE["Build <stem>.<lang>[.hi].srt -> IFileSystem::writeAtomic()"]
```

---

## 3. Detailed Component Design

### 3.1 Prerequisite: Additive `IHttpClient::post()` Seam (`libs/ScraperCore/IHttpClient.h`)

Currently `IHttpClient` exposes only `get()`. OpenSubtitles REST v1 requires `POST /api/v1/download` with a small JSON body (`{"file_id":12345}`) to mint a temporary download URL.

- **Backward-compatible default virtual method on `IHttpClient`** (all existing mocks continue compiling unchanged):
  ```cpp
  /// @brief Execute an HTTP POST request with a UTF-8 request body.
  /// @param[in] req Request URL, headers, timeout, and max response body cap.
  /// @param[in] body UTF-8 request payload (e.g. JSON).
  /// @param[out] outResp Populated HTTP response.
  /// @return True if an HTTP response was received; false on transport/timeout error.
  [[nodiscard]] virtual bool post(const HttpRequest& req,
                                  std::string_view body,
                                  HttpResponse& outResp) {
      (void)req;
      (void)body;
      outResp = HttpResponse{};
      return false;
  }
  ```

---

### 3.2 `OpenSubtitlesHash` (`libs/ScraperCore/OpenSubtitlesHash.{h,cpp}`)

Implements the exact OpenSubtitles / VLsub / MPC-HC 64-bit hash specification:
- `static constexpr std::uint64_t kChunkBytes{65536U};` *(64 KiB head + 64 KiB tail)*
- `static constexpr std::size_t kHashHexLen{16U};`
- `[[nodiscard]] static tfm::file::FileError compute(const tfm::file::IFileSystem& fs, std::string_view path, std::uint64_t& outHash, std::uint64_t& outFileSize);`
  - Calls `fs.stat(path, st)` -> rejects directories and files with `st.sizeBytes < kChunkBytes` (`FileError::InvalidPath` / `FileError::IoError`).
  - Reads `[0, 65536)` and `[size - 65536, size)` via `fs.readRange()`.
  - Accumulates `hash = st.sizeBytes` + wrapping little-endian `uint64_t` sums across both 64 KiB buffers (explicit unsigned byte shifts — zero unaligned pointer casts, zero endianness bugs, CERT INT31-C compliant).
- `[[nodiscard]] static std::uint64_t sumLe64Block(const std::uint8_t* data, std::size_t len) noexcept;` *(zero-heap, `noexcept`)*
- `static void formatHex(std::uint64_t hash, char (&outBuf)[kHashHexLen]) noexcept;` *(zero-heap, `noexcept`, 16 lowercase hex chars)*
- `[[nodiscard]] static std::string toHex(std::uint64_t hash);`

---

### 3.3 Extended `ISubtitleScraper` SPI (`libs/ScraperCore/ScraperTypes.h`, `IScraper.h`)

All extensions are strictly **additive** with default member initializers so existing callers and tests stay 100% compatible:

- **Enums (replacing booleans):**
  - `enum class SubtitleSearchMode : std::uint8_t { HashThenName = 0U, HashOnly, NameOnly };`
  - `enum class HearingImpairedPolicy : std::uint8_t { Include = 0U, Exclude, Only };`
  - `enum class SubtitleCollisionPolicy : std::uint8_t { SkipExisting = 0U, Overwrite, AppendIndex };`
  - `enum class HiSuffixPolicy : std::uint8_t { OmitHi = 0U, AppendHi };`
- **`SubtitleQuery` (`ScraperTypes.h`):**
  - `std::string movieHash{};` *(optional 16-char OpenSubtitles hash)*
  - `std::uint64_t movieByteSize{0U};`
  - `std::string title{};`
  - `std::optional<tfm::media::ReleaseYear> year{};`
  - `std::uint16_t seasonNumber{0U};`
  - `std::uint16_t episodeNumber{0U};`
  - `std::optional<tfm::media::ExternalId> externalId{};`
  - `std::vector<LanguageCode> languages{LanguageCode::english()};`
  - `SubtitleSearchMode searchMode{SubtitleSearchMode::HashThenName};`
  - `HearingImpairedPolicy hiPolicy{HearingImpairedPolicy::Include};`
- **`SubtitleQuotaInfo` (`ScraperTypes.h`):**
  - `std::uint32_t remaining{0U};`
  - `std::string resetTimeUtc{};`
- **Additive fields on `SubtitleResult` (`ScraperTypes.h`):**
  - `std::uint64_t fileId{0U};`
  - `std::string fileName{};`
  - `std::string format{"srt"};`
  - `std::uint32_t downloadCount{0U};`
  - `float fps{0.0F};`
  - `float rating{0.0F};`
  - `bool hashMatched{false};`
  - `bool hearingImpaired{false};`
  - `bool aiTranslated{false};`
  - `bool trustedUploader{false};`
  - `std::optional<ScraperId> providerId{};`
- **Additive methods on `ISubtitleScraper` (`IScraper.h`):**
  - `[[nodiscard]] virtual ScraperError searchByQuery(const SubtitleQuery& query, std::vector<SubtitleResult>& outSubs);`
  - `[[nodiscard]] virtual ScraperError downloadSubtitle(const SubtitleResult& candidate, std::string& outPayload, SubtitleQuotaInfo* outQuota = nullptr) = 0;`

---

### 3.4 `OpenSubtitlesScraper` (`libs/ScraperCore/OpenSubtitlesScraper.{h,cpp}`)

Implements `ISubtitleScraper` against **OpenSubtitles REST API v1** (`https://api.opensubtitles.com/api/v1`):
- **Provider metadata:** `id() == "opensubtitles"`, `displayName() == "OpenSubtitles"`, `capabilities().subtitles == true`.
- **Headers on every request:**
  - `Api-Key: <config.apiKey.value()>` (returns `ScraperError::InvalidConfig` if empty; never logged or leaked).
  - `User-Agent: tinyFileManager v0.1` (required by OpenSubtitles v1).
  - `Accept: application/json`, and `Content-Type: application/json` on `POST`.
- **Search (`searchByQuery`):**
  - Builds URL query parameters safely via `urlEncode()` (`ScraperUtils.h`):
    - Hash pass: `moviehash=<16-hex>&languages=<csv>&hearing_impaired=<include|exclude|only>`
    - Name pass: `query=<encoded>&languages=<csv>` + optional `year=`, `season_number=`, `episode_number=`, `imdb_id=` / `tmdb_id=`.
  - Uses `RateLimiter` (default 5 req/sec per OpenSubtitles v1 limit) and `ResponseCache` (TTL 10 min for search responses).
  - Parses response JSON with `JsonLite::parse()` (bounded recursion depth, zero `std::regex`):
    - Maps `data[].attributes.{moviehash_match, hearing_impaired, ai_translated, from_trusted, download_count, fps, ratings, release, language, files[0].file_id, files[0].file_name}`.
  - Handles HTTP `401/403 -> Unauthorized`, `404 -> NotFound`, `429 -> RateLimited` (propagating `Retry-After`), `5xx/0 -> NetworkError`.
- **Download (`downloadSubtitle`):**
  - Validates `candidate.fileId > 0U` (or uses `candidate.downloadUrl` directly if already resolved).
  - Calls `POST /api/v1/download` with `{"file_id":<id>}` -> parses `link`, `remaining`, `reset_time_utc`.
  - Validates returned `link` scheme (`https://` or `http://`, rejects control chars/NUL).
  - Calls `GET <link>` with `maxBodyBytes = 4U * 1024U * 1024U` (`4 MiB`).
  - Rejects empty payload or payload containing NUL (`'\0'`) bytes (`ScraperError::ParseError`).

---

### 3.5 `SubtitleDownloader` (`libs/ScraperCore/SubtitleDownloader.{h,cpp}`)

High-level orchestrator combining `OpenSubtitlesHash`, filename parsing, `ISubtitleScraper`, ranking, and safe atomic file saving:
- **`parseQueryFromPath(std::string_view videoPath, const std::vector<LanguageCode>& langs)`:**
  - Pure ASCII scanner (zero `std::regex`, STR37-C compliant) extracting:
    - TV Episode patterns: `S01E02`, `s1e2`, `1x02` -> sets `title` (cleaned show name), `seasonNumber`, `episodeNumber`.
    - Movie year pattern: `(1999)` or `.2021.` in `[1888, 2150]` -> sets `title` and `year`.
- **`rankCandidates(std::vector<SubtitleResult>& subs)`:**
  - Deterministic sort: `hashMatched` desc -> `!aiTranslated` desc -> `trustedUploader` desc -> `downloadCount` desc -> `rating` desc -> `releaseName` asc.
- **`buildSidecarPath(std::string_view videoPath, const SubtitleResult& sub, HiSuffixPolicy hiPolicy)`:**
  - Strips video extension -> produces `<dir>/<stem>.<lang>[.hi].<ext>` (sanitizing `lang` and `ext` to ASCII alphanumeric `[a-z0-9]` only — zero path traversal!).
- **`saveSidecar(tfm::file::IFileSystem& fs, std::string_view videoPath, const SubtitleResult& sub, std::string_view payload, SubtitleCollisionPolicy collision, HiSuffixPolicy hiPolicy, std::string& outSavedPath)`:**
  - Enforces collision policy (`SkipExisting`, `Overwrite`, or `AppendIndex` `<stem>.<lang>.1.srt`..`.99.srt`), rejects NUL bytes / oversized payloads (`> 4 MiB`), and writes atomically via `fs.writeAtomic()`.
- **`searchForVideo(const tfm::file::IFileSystem& fs, ISubtitleScraper& scraper, std::string_view videoPath, SubtitleQuery query, std::vector<SubtitleResult>& outRanked)`:**
  - Computes `OpenSubtitlesHash::compute()` when `searchMode != NameOnly`, runs `scraper.searchByQuery()`, and sorts via `rankCandidates()`.
- **`downloadBest(tfm::file::IFileSystem& fs, ISubtitleScraper& scraper, std::string_view videoPath, const SubtitleQuery& query, SubtitleCollisionPolicy collision, HiSuffixPolicy hiPolicy, SubtitleDownloadOutcome& outOutcome)`:**
  - One-shot search -> pick top ranked -> download -> atomic save (used by CLI batch mode and quick-download actions).

---

### 3.6 Tier 2 & Tier 3 Integration (`apps/cli`, `apps/tui`, `libs/FileManagerQt`, `apps/gui-qt`)

1. **CLI (`apps/cli`, zero Qt):**
   - `tfm-cli subs hash <video> [--json]` — computes and prints the 16-char OpenSubtitles hash and byte size.
   - `tfm-cli subs search <video> [--lang en,el] [--mode auto|hash|name] [--title <t>] [--season N] [--episode N] [--hi include|exclude|only] [--api-key <k>] [--json]`
   - `tfm-cli subs download <video> [--lang en] [--mode auto|hash|name] [--hi include|exclude|only] [--overwrite] [--hi-suffix] [--api-key <k>] [--json]`
   - Reads API key from `--api-key` or `TFM_OPENSUBTITLES_API_KEY` environment variable (never echoed back in stdout/logs).
2. **TUI (`apps/tui`, zero Qt):**
   - Add `TuiModalKind::SubtitlePicker` displaying ranked candidates (`[HASH] [HI] 12.4k dl | releaseName`) so users can pick a subtitle right from the Movies/TV Shows tabs.
3. **Qt6 Tier 2 (`libs/FileManagerQt`):**
   - `SubtitleTableModel.{h,cpp}` (`QAbstractTableModel`: `Match`, `Language`, `Release`, `Flags`, `FPS`, `Downloads`).
   - `FileManagerController` additions: `subtitleModel()`, `computeSubtitleHash(videoPath)`, `searchSubtitlesForVideo(...)`, `saveSubtitleCandidate(...)` (tracked via `TaskTracker`).
4. **Qt6 Tier 3 (`apps/gui-qt`):**
   - `SubtitleSearchDialog.{h,cpp}` (VLsub-inspired dialog):
     - Pre-filled video path, computed 16-char hash, editable Title / Year / Season / Episode fields, Language combo (`en`, `el`, `es`, `fr`, `de`, `it`, `pt`, `ja`, `ko`, `zh`), HI filter combo.
     - Action buttons: **"Search by Hash"**, **"Search by Name"**, **"Download Selected"** (saves `<stem>.<lang>.srt` alongside video and refreshes `MediaFilesModel`).
     - Accessible from `MainWindow` toolbar / Movies & TV Shows context actions.

---

## 4. Security, Compliance & MC/DC Test Matrix

- **Zero Qt** in `libs/ScraperCore`, `apps/cli`, `apps/tui`.
- **Zero `std::regex`** in filename parsing, language sanitization, or JSON parsing.
- **Credential Hygiene:** API key stored in `ApiKey` value object; never written to logs, error strings, or JSON output.
- **Untrusted Payload & Path Safety:**
  - `OpenSubtitlesHash` reads bounded `64 KiB` slices via `readRange()` (zero OOM on multi-GB files).
  - Downloaded subtitle payload capped at `4 MiB`, NUL-byte rejected.
  - Sidecar path strictly stays in the video's parent directory; `lang` and `format` sanitized to `[a-z0-9]` only (rejects `..`, `/`, `\`, NUL).
- **Zero-Heap `noexcept` Helpers:** `OpenSubtitlesHash::sumLe64Block` and `formatHex` verified under `ZeroHeapGuard`.

| Test Suite | Test Cases | Coverage Focus |
| :--- | :--- | :--- |
| `tests/ScraperCoreTests/TestSubtitleDownloader.cpp` | `OpenSubtitlesHashMatchesReferenceVectorAndIsZeroHeap` | Official 64 KiB head+tail LE64 hash reference vector, files `< 64 KiB` rejected, `ZeroHeapGuard` on `sumLe64Block`/`formatHex`, `readRange` I/O fault injection. |
| `tests/ScraperCoreTests/TestSubtitleDownloader.cpp` | `OpenSubtitlesScraperSearchHashFallbackAndDownloadMock` | Mock `IHttpClient` (GET + POST): hash match, hash-miss -> name fallback, `401`/`429`/`500`/malformed JSON handling, `POST /download` quota parsing, NUL-byte / `>4 MiB` rejection. |
| `tests/ScraperCoreTests/TestSubtitleDownloader.cpp` | `SubtitleDownloaderParsesFilenamesRanksAndSavesAtomically` | `S01E02`, `1x02`, `(2021)` filename parsing (zero regex), candidate ranking order (`hashMatched > human > trusted > downloads`), `<stem>.<lang>.srt` & `.hi.srt` naming, `SkipExisting`/`Overwrite`/`AppendIndex`, path-traversal sanitization. |
| `tests/CliTuiTests/TestCliParser.cpp` & `TestCliApp.cpp` | `ParsesAndRunsSubsHashAndSearchFlags` | `tfm-cli subs hash <video> --json` over `MockFileSystem`, flag validation (`--mode`, `--hi`, `--season`, `--episode`), `UsageError` on invalid inputs. |
| `tests/FileManagerQtTests/TestFileManagerQt.cpp` | `SubtitleTableModelAndDialogPopulateAndSaveSidecar` | Offscreen `SubtitleSearchDialog` + `SubtitleTableModel` population, ranking display, and atomic sidecar save via `MockFileSystem`. |

---

## 5. Verifiable Execution Steps (`Step -> verify: [check]`)

| Step | Goal & Deliverables | Verification Gate (`Step -> verify: [check]`) |
| :--- | :--- | :--- |
| **1. `IHttpClient::post` & `OpenSubtitlesHash` (`ScraperCore`)** | Add backward-compatible `IHttpClient::post()`; implement `OpenSubtitlesHash.{h,cpp}` (`compute`, `sumLe64Block`, `formatHex`, `toHex`). | `TestSubtitleDownloader.cpp` hash vector, `< 64 KiB` boundary, fault injection, and `ZeroHeapGuard` pass. |
| **2. `ISubtitleScraper` SPI & `OpenSubtitlesScraper` (`ScraperCore`)** | Extend `ScraperTypes.h` / `IScraper.h` additively; implement `OpenSubtitlesScraper.{h,cpp}` (REST v1 search, hash-then-name fallback, `POST /download`, rate limit, cache, error codes). | `TestScraperCore` passes all offline mock GET/POST, rate-limit, malformed JSON, and quota tests. |
| **3. `SubtitleDownloader` (`ScraperCore`)** | Implement `SubtitleDownloader.{h,cpp}` (zero-regex filename parser, deterministic candidate ranker, safe sidecar path builder, collision policies, atomic writer). | `TestScraperCore` passes filename parsing, ranking, sidecar saving, collision, and traversal-rejection tests. |
| **4. CLI, TUI & Qt6 GUI Integration** | Add `tfm-cli subs hash|search|download`, `TuiModalKind::SubtitlePicker`, `SubtitleTableModel` + `FileManagerController` hooks, and VLsub-style `SubtitleSearchDialog` in `apps/gui-qt`. | `TestCliTui` and `TestFileManagerQt` pass 100%; zero Qt in Tier 1 / CLI / TUI. |
| **5. Full Verification & Compliance Gate** | Run full CTest, ASan, `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`, and promote in `docs/future_features.md`. | 100% green across full CTest, sanitizers, and static compliance checks. |
