# Trakt.tv Bi-Directional Sync Implementation Plan

> Detailed engineering plan for **Section 2.4 (Trakt.tv Bi-Directional Sync)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md).

## 1. Objective

Extend tinyFileManager's read-only [TraktScraper.h](../libs/ScraperCore/TraktScraper.h) with full **Trakt.tv v2 Bi-Directional Sync** across all three architectural tiers and all three clients (`tfm-gui`, `tfm-cli`, `tfm-tui`):

1. **OAuth 2.0 Device Code Flow:** Headless-friendly device authentication (`POST /oauth/device/code` -> user enters code at `https://trakt.tv/activate` -> poll `POST /oauth/device/token`), automatic refresh-token renewal (`POST /oauth/token`), and clean token revocation (`POST /oauth/revoke`).
2. **Bi-Directional Collection Sync:** Pull Trakt movie/show collections and push newly acquired local movies/episodes (`GET/POST /sync/collection`, with remote removal strictly opt-in).
3. **Bi-Directional Watched Status Sync:** Merge `watched` flags and `playCount` between local `Movie`/`Episode` entities and Trakt watch history (`GET /sync/watched/*`, `POST /sync/history`).
4. **Bi-Directional Personal Ratings Sync:** Pull and push personal 1–10 ratings (`GET/POST /sync/ratings`) mapped to `RatingEntry{source = "trakt"}`.
5. **Security & Offline Testability:** All HTTP calls go through `IHttpClient` (100% deterministic offline tests via `MockHttpClient`), bearer tokens live in a dedicated `<dataDir>/trakt_auth.json` (never logged or emitted in JSON/status output), and every parser enforces strict size/depth bounds without `std::regex`.

---

## 2. Architecture & Data Flow

### ASCII Diagram

```
+-------------------------------------------------------------------------------+
|                      TRAKT.TV BI-DIRECTIONAL SYNC                             |
|                                                                               |
|  [Tier 3 Clients]                                                             |
|    • tfm-gui: TraktSyncDialog (Device Code UI + Sync Controls)                |
|    • tfm-cli: `tfm-cli trakt auth | status | logout | sync`                   |
|    • tfm-tui: Trakt Sync modal (`TuiActions`)                                 |
|          │                                                                    |
|          ▼                                                                    |
|  [Tier 2: FileManagerController] (Background TaskScheduler + CancelToken)     |
|          │                                                                    |
|          ▼                                                                    |
|  [Tier 1: libs/ScraperCore] (Pure C++17, Zero Qt)                             |
|    ┌──────────────────────────┐       ┌──────────────────────────────────┐    |
|    │ TraktAuth.{h,cpp}        │       │ TraktSyncClient.{h,cpp}          │    |
|    │ • requestDeviceCode()    │──────►│ • pullState() (coll/watch/rate)  │    |
|    │ • pollDeviceToken()      │       │ • computePlan() (pure diff)      │    |
|    │ • refreshToken()         │       │ • executeSync() (GET/POST batch) │    |
|    │ • revokeToken()          │       │ • ID match: imdb>tmdb>tvdb>trakt │    |
|    │ • trakt_auth.json (I/O)  │       └────────────────┬─────────────────┘    |
|    └────────────┬─────────────┘                        │                      |
|                 └──────────────────┬───────────────────┘                      |
|                                    ▼                                          |
|              [IHttpClient (GET/POST) + RateLimiter + JsonLite]                |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    UI["tfm-gui TraktSyncDialog / tfm-cli trakt / tfm-tui"] --> CTRL["FileManagerController / CliApp / TuiActions"]
    CTRL --> AUTH["TraktAuthClient (OAuth Device Flow + Refresh)"]
    AUTH -->|trakt_auth.json| FS["IFileSystem (atomic write)"]
    AUTH -->|Bearer Token| SYNC["TraktSyncClient"]
    SYNC -->|GET /sync/collection, watched, ratings| HTTP["IHttpClient + RateLimiter"]
    SYNC --> DIFF["computeSyncPlan (ID match + ConflictPolicy)"]
    DIFF -->|dryRun=false| PUSH["POST /sync/collection, history, ratings"]
    DIFF -->|merge local| CAT["Movie / TvShow / Episode Catalog"]
    PUSH --> HTTP
```

---

## 3. Detailed Component Design

### 3.1 Tier 1 — OAuth 2.0 Device Flow (`libs/ScraperCore/TraktAuth.{h,cpp}`)

Zero Qt, strict `<cstdint>` / `<cstddef>` IWYU, zero `std::regex`, function names `< 30` chars:

1. **Value Objects & Status Enum:**
   - `enum class TraktAuthStatus : std::uint8_t`:
     - `Ok`, `Pending` (HTTP 400), `SlowDown` (HTTP 429), `Expired` (HTTP 410), `Denied` (HTTP 418), `AlreadyUsed` (HTTP 409), `InvalidCode` (HTTP 404), `InvalidCredentials`, `NetworkError`, `ParseError`.
   - `struct TraktCredentials final`:
     - `std::string clientId{};`
     - `std::string clientSecret{};` (also readable from `TFM_TRAKT_CLIENT_SECRET` env var when empty)
   - `struct TraktDeviceCode final`:
     - `std::string deviceCode{};`
     - `std::string userCode{};`
     - `std::string verificationUrl{};`
     - `std::uint32_t expiresInSec{600U};`
     - `std::uint32_t intervalSec{5U};`
   - `struct TraktTokenSet final`:
     - `std::string accessToken{};`
     - `std::string refreshToken{};`
     - `std::int64_t createdAtSec{0};`
     - `std::uint32_t expiresInSec{0U};`
     - `[[nodiscard]] bool isValid() const noexcept;`
     - `[[nodiscard]] bool isExpired(std::int64_t nowSec) const noexcept;` (zero-heap `noexcept`)
     - `[[nodiscard]] bool needsRefresh(std::int64_t nowSec, std::uint32_t marginSec = 300U) const noexcept;` (zero-heap `noexcept`)
     - `[[nodiscard]] static std::string redactToken(std::string_view token);` (masks all but last 4 chars for safe diagnostics)

2. **Token Persistence (`trakt_auth.json`, `<= 16 KiB` cap):**
   - `TraktAuthStore::load(const IFileSystem& fs, std::string_view path, TraktCredentials& outCreds, TraktTokenSet& outTokens)`
   - `TraktAuthStore::save(IFileSystem& fs, std::string_view path, const TraktCredentials& creds, const TraktTokenSet& tokens)` (atomic via `IFileSystem::writeAtomic()`, never writes tokens to `config.json` or logs)
   - `TraktAuthStore::clear(IFileSystem& fs, std::string_view path)`

3. **Device Flow & Refresh API (`TraktAuthClient`):**
   - `requestDeviceCode(const TraktCredentials& creds, TraktDeviceCode& outCode)` -> `POST /oauth/device/code`
   - `pollDeviceToken(const TraktCredentials& creds, std::string_view deviceCode, TraktTokenSet& outTokens)` -> `POST /oauth/device/token`
   - `refreshAccessToken(const TraktCredentials& creds, const TraktTokenSet& current, TraktTokenSet& outTokens)` -> `POST /oauth/token`
   - `revokeToken(const TraktCredentials& creds, std::string_view accessToken)` -> `POST /oauth/revoke`

### 3.2 Tier 1 — Bi-Directional Sync Engine (`libs/ScraperCore/TraktSyncClient.{h,cpp}`)

1. **Sync Options & Conflict Policy:**
   - `enum class TraktSyncDirection : std::uint8_t { Both = 0U, PullOnly, PushOnly };`
   - `enum class TraktConflictPolicy : std::uint8_t { MergePreferWatched = 0U, RemoteWins, LocalWins };`
   - `struct TraktSyncOptions final`:
     - `TraktSyncDirection direction{TraktSyncDirection::Both};`
     - `TraktConflictPolicy conflictPolicy{TraktConflictPolicy::MergePreferWatched};`
     - `bool syncCollection{true};`
     - `bool syncWatched{true};`
     - `bool syncRatings{true};`
     - `bool allowRemoteRemove{false};` (safe default: never delete remote collection/history unless explicitly enabled)
     - `bool dryRun{false};`
     - `std::size_t maxBatchItems{200U};` (chunks large POST payloads cleanly to stay under Trakt payload limits)

2. **Canonical External ID Matching (Zero False Positives):**
   - `struct TraktMediaIds final { std::string imdb{}; std::string tmdb{}; std::string tvdb{}; std::string trakt{}; };`
   - Deterministic priority: `imdb` -> `tmdb` -> `tvdb` -> `trakt`.
   - Local entities lacking any recognized external ID are counted as `unmatchedLocal` and skipped rather than guessed by title.

3. **Pure Diff Engine + Bounded Execution:**
   - `struct TraktRemoteState final`: parsed remote collections, watched movies/episodes (`plays`), and personal ratings (`1..10`).
   - `struct TraktSyncReport final`:
     - `std::size_t moviesMatched{0U};`
     - `std::size_t episodesMatched{0U};`
     - `std::size_t unmatchedLocal{0U};`
     - `std::size_t pushedCollection{0U};`
     - `std::size_t pulledWatched{0U};`
     - `std::size_t pushedWatched{0U};`
     - `std::size_t pulledRatings{0U};`
     - `std::size_t pushedRatings{0U};`
     - `bool dryRun{false};`
     - `bool tokenRefreshed{false};`
     - `TraktAuthStatus authStatus{TraktAuthStatus::Ok};`
   - `TraktSyncClient::syncLibrary(creds, tokens, movies, shows, opts, cancel, outReport)`:
     1. Checks `tokens.needsRefresh(nowSec)` -> transparently refreshes via `TraktAuthClient::refreshAccessToken()`.
     2. Pulls remote state (`GET /sync/collection/{movies,shows}`, `GET /sync/watched/{movies,shows}`, `GET /sync/ratings/{movies,shows,episodes}`) gated by `opts.syncCollection` / `syncWatched` / `syncRatings` and `CancelToken`.
     3. Runs pure deterministic diff (`computeDelta`) applying `direction` and `conflictPolicy`:
        - **Watched:**
          - `MergePreferWatched`: `watched = local || remote`, `playCount = max(local, remote)`.
          - `RemoteWins`: local adopts remote `watched` / `playCount`.
          - `LocalWins`: remote adopts local `watched`.
        - **Ratings:**
          - Trakt integer `[1, 10]` <-> `RatingEntry{source="trakt", score=RatingScore::create(r), votes=1U}`.
          - On conflict, applies `RemoteWins` / `LocalWins` (for `MergePreferWatched`, prefers non-empty rating; if both differ, `RemoteWins`).
     4. If `!opts.dryRun`:
        - Mutates local `movies` and `shows` in place for pulled changes.
        - Pushes batched JSON payloads (`<= maxBatchItems` per POST) to `/sync/collection`, `/sync/history`, `/sync/ratings`.

### 3.3 Tier 2 — `FileManagerController` (`libs/FileManagerQt/FileManagerController.{h,cpp}`)

- Persist Trakt credentials/tokens at `<dataDir>/trakt_auth.json`.
- Expose:
  - `[[nodiscard]] bool isTraktAuthorized() const noexcept;`
  - `[[nodiscard]] QString traktAuthPath() const;`
  - `[[nodiscard]] bool requestTraktDeviceCode(const QString& clientId, const QString& clientSecret, tfm::scraper::TraktDeviceCode& outCode, QString& outError);`
  - `[[nodiscard]] tfm::scraper::TraktAuthStatus pollTraktDeviceToken(const QString& deviceCode, QString& outError);`
  - `void disconnectTrakt();`
  - `void startTraktSync(const tfm::scraper::TraktSyncOptions& opts);` (runs asynchronously on `scheduler_` with `TaskTracker` progress + `CancelToken`, persists updated `movies`/`shows` to `workspace_`, emits `traktSyncCompleted(const QString& summary)`).

### 3.4 Tier 3 — `tfm-gui`, `tfm-cli`, and `tfm-tui`

- **`apps/gui-qt/TraktSyncDialog.{h,cpp}`:**
  - Auth panel: Client ID / Client Secret inputs, `Connect Trakt...` button, displays `verificationUrl` + `userCode`, `Poll / Verify` button (and optional `QTimer` polling on `intervalSec`), `Disconnect` button.
  - Sync panel: Direction combo (`Both`, `Pull Only`, `Push Only`), Conflict combo (`Merge (Prefer Watched)`, `Remote Wins`, `Local Wins`), checkboxes (`Collection`, `Watched Status`, `Personal Ratings`, `Dry Run`), `Sync Now` button, and report text area.
  - Wired into `MainWindow` toolbar (`Trakt Sync...`).
- **`apps/cli` (`CliTypes.h`, `CliParser.cpp`, `CliApp.cpp`):**
  - `tfm-cli trakt auth --client-id <id> --client-secret <sec> [--data-dir <dir>] [--json]` (prints `verification_url` + `user_code`, optionally `--device-code <code>` to complete polling non-interactively)
  - `tfm-cli trakt status [--data-dir <dir>] [--json]`
  - `tfm-cli trakt logout [--data-dir <dir>]`
  - `tfm-cli trakt sync <dir> [--data-dir <dir>] [--direction both|pull|push] [--conflict merge|remote|local] [--no-collection] [--no-watched] [--no-ratings] [--dry-run] [--json]`
- **`apps/tui` (`TuiActions.{h,cpp}`):**
  - Add `TuiActions::runTraktSync()` showing auth status or syncing workspace movies/shows using `trakt_auth.json`.

### 3.5 Protocol Specification (`docs/protocols/trakt_sync_protocol.md`)

- Document Trakt.tv v2 endpoints, required headers, OAuth device-flow state machine, `trakt_auth.json` schema, rate-limit & `Retry-After` behavior, ID-matching priority, and token-redaction invariants.

---

## 4. Verification & Edge-Case Test Plan

### 4.1 Step-by-Step Execution & Verification Gates

1. **Step 1 — Tier 1 `TraktAuth` & `TraktSyncClient` (`libs/ScraperCore`):**
   - Implement `TraktAuth.{h,cpp}` and `TraktSyncClient.{h,cpp}` + `docs/protocols/trakt_sync_protocol.md`.
   - *Verify:* Zero-Qt `TestScraperCore` compiles with zero warnings and new `TestTraktSync.cpp` passes.
2. **Step 2 — Tier 2 `FileManagerController` & Tier 3 `TraktSyncDialog` (`tfm-gui`):**
   - Wire Trakt auth/sync into `FileManagerController`, `TraktSyncDialog`, and `MainWindow`.
   - *Verify:* `TestFileManagerQt` and `tfm-gui` compile with zero warnings and pass offscreen Qt tests.
3. **Step 3 — `tfm-cli trakt` & `tfm-tui` parity:**
   - Implement `tfm-cli trakt auth|status|logout|sync` and `TuiActions::runTraktSync()`.
   - *Verify:* `TestCliTui`, `tfm-cli`, and `tfm-tui` build cleanly and pass all CLI/TUI tests.
4. **Step 4 — Full Regression & Compliance Gate:**
   - Run full CTest suite + all 4 static compliance checks (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`).
   - Update [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) and [future_features.md](future_features.md).

### 4.2 Edge-Case & MC/DC Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestTraktSync.cpp` (`ScraperCoreTests`) | 1. **OAuth Device Flow State Machine:** `200` authorized, `400` pending, `404` invalid code, `409` already used, `410` expired, `418` denied, `429` slow-down, network error, corrupt JSON.<br>2. **Zero-Heap `noexcept` Token Expiry (`ZeroHeapGuard`):** `isExpired()` and `needsRefresh()` boundary tests (`now == expiresAt - margin`, overflow-safe arithmetic), plus `redactToken()` masking.<br>3. **Automatic Token Refresh:** Expired token triggers `POST /oauth/token` refresh before `GET /sync/*`, persists new tokens, and fails cleanly if refresh is rejected (`401`).<br>4. **Bi-Directional Sync & Conflict Policy MC/DC:** `Both` / `PullOnly` / `PushOnly` x `MergePreferWatched` / `RemoteWins` / `LocalWins` across movies and TV episodes (collection, watched/playCount, ratings `1..10`).<br>5. **Safety & Batching:** `dryRun = true` performs zero POST calls and zero local mutations; `allowRemoteRemove = false` never calls `/remove`; unmatched local movies (no external IDs) are skipped; > `maxBatchItems` chunks into multiple POSTs; `CancelToken` aborts mid-sync cleanly.<br>6. **Persistence:** `TraktAuthStore::save`/`load`/`clear` round-trip and corrupt/oversized JSON rejection. |
| `TestFileManagerQt.cpp` | 1. `FileManagerController` device code request, token poll, persistence to `trakt_auth.json`, `startTraktSync()` updating `MovieTableModel`, and `disconnectTrakt()`.<br>2. `TraktSyncDialog` widget state, dry-run toggle, and status display. |
| `TestCliApp.cpp` | 1. `tfm-cli trakt status` (unauthenticated vs authenticated), `trakt auth`, `trakt sync --dry-run --json`, `trakt logout`, and invalid flag `UsageError` checks. |
