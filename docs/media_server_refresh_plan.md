# Implementation Plan: Jellyfin / Emby / Plex Server Refresh

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [kodi_json_rpc_plan.md](kodi_json_rpc_plan.md) | [client_feature_parity.md](client_feature_parity.md)

## 1. Problem Statement

Section **2.4 (Jellyfin / Emby / Plex Server Refresh)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L110) notes that tinyFileManager has no HTTP trigger client to refresh Jellyfin, Emby, or Plex libraries after scanning, scraping, or renaming.

---

## 2. Target Architecture

### ASCII Diagram: Unified Media Server Refresh Client

```
+-------------------------------------------------------------------------------+
|  Tier 3 (Clients)                                                             |
|    tfm-cli server refresh <jellyfin|emby|plex> --url <url> --api-key <key>    |
|    tfm-tui (TuiActions::runServerRefresh)     tfm-gui (Media Server Dialog)   |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  Tier 2 (Qt6 Adapter) — libs/FileManagerQt                                    |
|    FileManagerController (refreshMediaServer() + statusChanged signal)        |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  Tier 1 (Zero Qt) — libs/ScraperCore/MediaServerRefresh.{h,cpp}               |
|    - Reuses IHttpClient::get() / IHttpClient::post() (mockable offline)       |
|    - Strict URL allow-list (http:// or https://, no CRLF/control chars)       |
|    - Never leaks API keys / X-Plex-Token in URL logs or error detail strings  |
|    - Providers: Jellyfin | Emby | Plex                                        |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Provider Dispatch Flow

```mermaid
flowchart TD
    REQ["Refresh Request (kind, baseUrl, apiKey, sectionId)"] --> VAL["Validate URL & Token (No CRLF / Bad Scheme)"]
    VAL --> SW{"MediaServerKind"}
    SW -->|Jellyfin| JF["POST /Library/Refresh<br/>Header: X-Emby-Token"]
    SW -->|Emby| EM["POST /emby/Library/Refresh<br/>Header: X-Emby-Token"]
    SW -->|Plex| PX["GET /library/sections/{id|'all'}/refresh<br/>Header: X-Plex-Token"]
    JF & EM & PX --> MAP["Map HTTP Status -> ServerRefreshError"]
```

---

## 3. Detailed Component Design

### 3.1 API (`libs/ScraperCore/MediaServerRefresh.{h,cpp}`)

```cpp
enum class MediaServerKind : std::uint8_t {
    Jellyfin = 0U,
    Emby,
    Plex
};

enum class ServerRefreshError : std::uint8_t {
    Ok = 0U,
    InvalidConfig,  ///< Bad URL scheme, empty host, CRLF/control chars, or invalid section ID.
    TransportError, ///< IHttpClient call failed or timed out.
    AuthFailed,     ///< HTTP 401 or 403.
    HttpError       ///< Other non-2xx HTTP status.
};

struct MediaServerConfig final {
    MediaServerKind kind{MediaServerKind::Jellyfin};
    std::string baseUrl{};          ///< e.g. "http://127.0.0.1:8096" or ":32400".
    std::string apiKey{};           ///< Jellyfin/Emby API key or Plex token (never logged).
    std::string plexSectionId{};    ///< Optional Plex numeric section ID (empty -> "all").
    std::uint32_t timeoutMs{10000U};
};

struct ServerRefreshResult final {
    ServerRefreshError error{ServerRefreshError::Ok};
    std::uint16_t statusCode{0U};
    std::string detail{}; ///< Redacted diagnostic message (never contains apiKey).
};
```

#### Endpoint & Auth Mapping
| Server | Method & Path | Auth Header | Notes |
| :--- | :--- | :--- | :--- |
| **Jellyfin** | `POST <baseUrl>/Library/Refresh` | `X-Emby-Token: <apiKey>` | Empty JSON body `{}`; accepts 200/204 |
| **Emby** | `POST <baseUrl>/emby/Library/Refresh` | `X-Emby-Token: <apiKey>` | Empty JSON body `{}`; accepts 200/204 |
| **Plex** | `GET <baseUrl>/library/sections/<id\|all>/refresh` | `X-Plex-Token: <apiKey>` | Uses header instead of query string to keep token out of URLs/logs |

### 3.2 Safety & Compliance Invariants

- **URL Allow-List:** Accept only `http://` or `https://` with non-empty host; reject CRLF and control characters (`< 0x20` or `0x7F`) in `baseUrl`, `apiKey`, and `plexSectionId`.
- **Plex Section Validation:** `plexSectionId` must be empty (maps to `all`) or ASCII digits only (`<= 12` chars) to prevent path traversal (`../`) in the URL.
- **Credential Redaction:** Always send tokens via HTTP headers (`X-Emby-Token` / `X-Plex-Token`), never in query strings, and never include tokens in `ServerRefreshResult::detail`.
- **Zero Qt, zero `std::regex`, strict `<cstdint>`/`<cstddef>` IWYU.**

---

## 4. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `libs/ScraperCore/MediaServerRefresh.{h,cpp}` and register in `libs/ScraperCore/CMakeLists.txt` | Compiles cleanly with 0 warnings |
| **2** | Add unit & fault-injection tests in `tests/ScraperCoreTests/TestMediaServerRefresh.cpp` | Jellyfin/Emby/Plex endpoints, headers, redaction, traversal rejection, and HTTP/transport errors pass |
| **3** | Wire `FileManagerController`, `tfm-cli server`, `TuiActions::runServerRefresh()`, and `MainWindow` | CLI, TUI, and Qt builds pass with 0 warnings |
| **4** | Run full CTest/targeted tests, static compliance checks, and mark row *Implemented* in [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L110) | `verify_relative_paths.py --strict` + tests pass |

---

## 5. Edge-Case & Fault-Injection Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestMediaServerRefresh.cpp` | 1. Jellyfin sends `POST /Library/Refresh` with `X-Emby-Token` header and accepts `204`.<br>2. Emby sends `POST /emby/Library/Refresh` with `X-Emby-Token` header.<br>3. Plex sends `GET /library/sections/all/refresh` (empty ID) and `/library/sections/3/refresh` (numeric ID) with `X-Plex-Token` header (never in URL).<br>4. Rejects `file://`, empty host, CRLF in URL/token, and traversal `../` in `plexSectionId`.<br>5. HTTP `401`/`403` -> `AuthFailed`, HTTP `500` -> `HttpError`, transport failure -> `TransportError`; token never leaked in `detail`. |
