# Trakt.tv Bi-Directional Sync Protocol Specification (v1)

> Used by `libs/ScraperCore/TraktAuth.{h,cpp}` and `libs/ScraperCore/TraktSyncClient.{h,cpp}`. Changes to persisted token format or Trakt API endpoints must update this specification in the same change.

## 1. Required HTTP Headers

Every Trakt.tv v2 REST call includes:

| Header | Value |
| :--- | :--- |
| `Content-Type` | `application/json` |
| `trakt-api-version` | `2` |
| `trakt-api-key` | `<clientId>` |
| `Authorization` | `Bearer <accessToken>` (for `/sync/*` endpoints) |
| `User-Agent` | `tinyFileManager/1.0` |

---

## 2. OAuth 2.0 Device Code Flow (`TraktAuthClient`)

| Step | Endpoint | Request JSON | Status Mapping |
| :--- | :--- | :--- | :--- |
| Request code | `POST /oauth/device/code` | `{"client_id":"..."}` | `200` -> `Ok` (`device_code`, `user_code`, `verification_url`, `expires_in`, `interval`), `401/403` -> `InvalidCredentials`, `429` -> `SlowDown` |
| Poll token | `POST /oauth/device/token` | `{"code":"...","client_id":"...","client_secret":"..."}` | `200` -> `Ok`, `400` -> `Pending`, `404` -> `InvalidCode`, `409` -> `AlreadyUsed`, `410` -> `Expired`, `418` -> `Denied`, `429` -> `SlowDown` |
| Refresh | `POST /oauth/token` | `{"refresh_token":"...","client_id":"...","client_secret":"...","redirect_uri":"urn:ietf:wg:oauth:2.0:oob","grant_type":"refresh_token"}` | `200` -> `Ok`, `401/403` -> `InvalidCredentials` |
| Revoke | `POST /oauth/revoke` | `{"token":"...","client_id":"...","client_secret":"..."}` | `200` -> `Ok` |

---

## 3. Token Persistence Schema (`<dataDir>/trakt_auth.json`)

- **Size Cap:** `16 KiB` (`16,384` bytes). Larger files are rejected.
- **Security:** Tokens are never stored in `config.json` or `catalog.sqlite`, and diagnostics use `TraktTokenSet::redactToken()` (masking all but the last 4 characters).

```json
{
  "version": 1,
  "clientId": "...",
  "clientSecret": "...",
  "apiBaseUrl": "https://api.trakt.tv",
  "accessToken": "...",
  "refreshToken": "...",
  "createdAtSec": 1730000000,
  "expiresInSec": 7776000
}
```

---

## 4. Bi-Directional Sync Endpoints & Conflict Resolution

| Domain | Pull Endpoints (`GET`) | Push Endpoints (`POST`) |
| :--- | :--- | :--- |
| Collection | `/sync/collection/movies`, `/sync/collection/shows` | `/sync/collection` (chunked `<= 200` items/POST) |
| Watched | `/sync/watched/movies`, `/sync/watched/shows` | `/sync/history` |
| Ratings (`1..10`) | `/sync/ratings/movies` | `/sync/ratings` |

### Matching & Safety Invariants
- **External ID Priority:** `imdb` -> `tmdb` -> `tvdb` -> `trakt`. Entities with no external ID are counted as `unmatchedLocal` and skipped (never fuzzy-matched by title).
- **Conflict Policies:** `merge` (`watched = local || remote`, `playCount = max`), `remote` (remote overwrites local), `local` (local pushes to remote).
- **Safe Defaults:** `allowRemoteRemove = false` (never deletes remote collection/history by default); `dryRun = true` performs zero POST writes and zero local mutations.
