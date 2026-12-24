# Implementation Plan: Kodi JSON-RPC Integration

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [trakt_bidirectional_sync_plan.md](trakt_bidirectional_sync_plan.md) | [client_feature_parity.md](client_feature_parity.md)

## 1. Problem Statement

Section **2.4 (Kodi JSON-RPC Integration)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L109) notes that tinyFileManager currently has no Kodi JSON-RPC 2.0 client to trigger remote library scans, cleans, or watched-state synchronization after scraping or renaming.

---

## 2. Target Architecture

### ASCII Diagram: Layered Kodi JSON-RPC Client

```
+-------------------------------------------------------------------------------+
|  Tier 3 (Clients)                                                             |
|    tfm-cli kodi <ping|scan-video|scan-audio|clean-video|clean-audio|sync>     |
|    tfm-gui (Tools / Settings action)         tfm-tui (TuiActions)             |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  Tier 2 (Qt6 Adapter) — libs/FileManagerQt                                    |
|    FileManagerController (async Kodi RPC helpers + statusChanged signals)     |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  Tier 1 (Zero Qt) — libs/ScraperCore/KodiRpcClient.{h,cpp}                    |
|    - Reuses IHttpClient::post() (mocked offline via MockHttpClient)           |
|    - Strict URL validation (http:// or https://, no CRLF/control chars)       |
|    - Optional HTTP Basic Auth (base64 encoded in Authorization header only)   |
|    - Hand-written bounded JSON-RPC 2.0 builder & JsonLite parser (0 regex)    |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Kodi JSON-RPC 2.0 Request Flow

```mermaid
flowchart TD
    CMD["Client Action<br/>(ping / scan / clean / syncWatched)"] --> VAL["Validate Base URL & Credentials"]
    VAL --> BUILD["Build JSON-RPC 2.0 Payload<br/>(/jsonrpc endpoint)"]
    BUILD --> POST["IHttpClient::post() + Basic Auth Header"]
    POST --> RESP{"HTTP 200 & Valid JSON?"}
    RESP -->|No| ERR["Map to KodiRpcError (Auth/Transport/Protocol/Rpc)"]
    RESP -->|Yes| PARSE["Check JSON-RPC 'error' vs 'result'"]
    PARSE --> OUT["KodiRpcResult / KodiSyncReport"]
```

---

## 3. Detailed Component Design

### 3.1 Configuration (`KodiRpcConfig`)

- `std::string baseUrl{}` (e.g. `http://127.0.0.1:8080`, trailing `/` trimmed, `/jsonrpc` appended automatically).
- `std::string username{}` / `std::string password{}` (optional; never logged or written into JSON error messages).
- `std::uint32_t timeoutMs{10000U}`.
- Persisted cleanly via `kodi_rpc.json` (or `AppConfig`) using atomic write; credential fields redacted in logs (`LogRedactor`).

### 3.2 `KodiRpcClient` (`libs/ScraperCore/KodiRpcClient.{h,cpp}`)

Zero Qt, zero `std::regex`, deterministic offline testing via `IHttpClient`:

| Method | Kodi JSON-RPC 2.0 Method | Notes |
| :--- | :--- | :--- |
| `ping()` | `JSONRPC.Ping` | Expects `"result": "pong"` |
| `scanVideo(dir)` | `VideoLibrary.Scan` | Optional `directory` param for targeted refresh |
| `scanAudio(dir)` | `AudioLibrary.Scan` | Optional `directory` param |
| `cleanVideo()` | `VideoLibrary.Clean` | Triggers background clean |
| `cleanAudio()` | `AudioLibrary.Clean` | Triggers background clean |
| `getMovies()` | `VideoLibrary.GetMovies` | Requests `uniqueid`, `playcount`, `lastplayed`, `title`, `year` |
| `setMovieWatched(movieId, playCount, watched)` | `VideoLibrary.SetMovieDetails` | Updates `playcount` on Kodi server |
| `syncMovieWatched(movies, dryRun)` | `GetMovies` -> diff by IMDb/TMDb -> `SetMovieDetails` | Supports `KodiSyncPolicy`: `PushLocal`, `PullRemote`, `TwoWayMax` |

### 3.3 Error Classification (`enum class KodiRpcError : std::uint8_t`)

- `Ok = 0U`
- `InvalidConfig` (bad URL scheme, empty host, CRLF/control chars)
- `TransportError` (`IHttpClient::post()` returned `false`)
- `AuthFailed` (HTTP `401` / `403`)
- `HttpError` (other non-2xx HTTP status)
- `ParseError` (malformed JSON, missing `jsonrpc: "2.0"`, exceeds depth/size cap)
- `RpcError` (server returned JSON-RPC `"error"` object with code/message)

### 3.4 Safety & Compliance Invariants

- **URL Allow-List:** Accept only `http://` or `https://` schemes with non-empty host; reject control chars (`\r`, `\n`, `\0`) to prevent header/URL injection.
- **No Credential Leaks:** Never include `username`, `password`, or `Authorization` header in `KodiRpcResult::detail` or logs.
- **Bounded Responses:** `maxBodyBytes = 4U * 1024U * 1024U`, JSON parser depth bound `kMaxJsonDepth = 16U`, zero `std::regex`.
- **JSON Escaping:** Escape `"`, `\`, and control chars (`0x00..0x1F`) in every serialized string (`directory`, IDs).
- **Zero Qt in Tier 1:** `KodiRpcClient.{h,cpp}` lives in `libs/ScraperCore`.

---

## 4. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `libs/ScraperCore/KodiRpcClient.{h,cpp}` and register in `libs/ScraperCore/CMakeLists.txt` | Compiles cleanly with 0 warnings |
| **2** | Add unit & fault-injection tests in `tests/ScraperCoreTests/TestKodiRpcClient.cpp` | Ping, scan/clean, auth, RPC errors, JSON escaping, watched sync policies, malformed/oversized JSON pass |
| **3** | Wire `FileManagerController` async helpers (Tier 2) and `tfm-cli kodi` subcommand (Tier 3) | CLI & Qt tests pass |
| **4** | Run full CTest, static compliance checks, and mark row *Implemented* in [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L109) | Full CTest + compliance checks pass |

---

## 5. Edge-Case & Fault-Injection Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestKodiRpcClient.cpp` | 1. `ping()` succeeds on `{"jsonrpc":"2.0","id":1,"result":"pong"}` and rejects non-`"pong"`.<br>2. `scanVideo()` / `scanAudio()` with and without `directory` (verifies JSON escaping of quotes/backslashes).<br>3. `cleanVideo()` / `cleanAudio()` emit exact JSON-RPC method names.<br>4. HTTP Basic Auth header sent when credentials configured; never leaked in error strings.<br>5. HTTP `401`/`403` -> `AuthFailed`, HTTP `500` -> `HttpError`, transport failure -> `TransportError`, JSON-RPC `error` object -> `RpcError`.<br>6. `syncMovieWatched()` matches by IMDb/TMDb `uniqueid`, respects `PushLocal` / `PullRemote` / `TwoWayMax` and `dryRun = true`.<br>7. Invalid URL schemes (`file://`, `ftp://`, CRLF injection), empty host, and malformed/deeply nested JSON rejected cleanly. |
