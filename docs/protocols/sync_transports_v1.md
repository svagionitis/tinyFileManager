# Multi-Transport Synchronization Specification (v1)

> Used by `libs/SyncCore`. Companion to [mqtt_sync_v1.md](mqtt_sync_v1.md). Any change altering binary framing, HTTP endpoints, or baseline file layout must update this specification in the same change.

## 1. Pluggable `ISyncChannel` Transports

`SyncEngine` is transport-agnostic and operates through `ISyncChannel`:

| `SyncChannelKind` | Implementation | Underlying Seam | Best Use Case | Large Media (> 64 MiB) |
| :--- | :--- | :--- | :--- | :--- |
| `Mqtt` | `MqttSyncChannel` | `MqttClient` + `ITransport` | Multi-node real-time LAN/WAN pub/sub via broker | Manifest-only by default (configurable) |
| `LocalFolder` | `LocalFolderSyncChannel` | `FileCore::IFileSystem` | FreeFileSync-style local disk, USB drive, mounted SMB/NFS share | Full native streaming copy |
| `DirectTcp` | `DirectTcpSyncChannel` | `PeerFrameCodec` + `ITransport` | Brokerless LAN peer-to-peer sync between two `tfm` nodes | Full chunked streaming transfer |
| `HttpRest` | `HttpSyncChannel` | HTTP/1.1 over `ITransport` | Firewall-friendly sync with a NAS WebDAV or HTTP REST endpoint | Full chunked `GET`/`PUT` transfer |

---

## 2. `LocalFolderSyncChannel` (Filesystem / USB / SMB / NFS)

Operates directly against a target root directory via `FileCore::IFileSystem`:

- **Baseline state file:** `<targetRoot>/.tfm-sync/sync.tfm_db` (atomic write via `IFileSystem::writeAtomic`).
- **Staging files:** `<targetRoot>/.tfm-sync-tmp-<sha256Prefix>` (renamed atomically into place only after SHA-256 verification).
- **Versioning archive:** `<targetRoot>/.tfm-versions/<epochMs>/<relPath>` when `DeletionPolicy::Versioning` is active.
- **Move optimization:** When `SyncPlanner` emits `MoveRemote`, `LocalFolderSyncChannel` calls `IFileSystem::renameFile` directly without copying bytes.

---

## 3. `DirectTcpSyncChannel` (`PeerFrameCodec` Wire Framing)

Brokerless peer-to-peer binary framing over TCP (or TLS) `ITransport`.

### Fixed 16-Byte Frame Header (Big-Endian)

```text
 0       1       2       3       4       5       6       7
+-------+-------+-------+-------+-------+-------+-------+-------+
| 'T'   | 'F'   | 'M'   | 'S'   | Ver=1 | Opcode| Flags | Rsrv  |
+-------+-------+-------+-------+-------+-------+-------+-------+
|                  Payload Length (uint32 BE)                   |
+-------+-------+-------+-------+-------+-------+-------+-------+
|                   Header/Payload CRC32 (uint32 BE)            |
+-------+-------+-------+-------+-------+-------+-------+-------+
```

- **Magic:** `0x54 0x46 0x4D 0x53` (`"TFMS"`).
- **Version:** `0x01`.
- **Opcodes:**
  - `0x01` `HELLO` (nodeId, libraryId, protocol capabilities)
  - `0x02` `MANIFEST_REQ` / `0x03` `MANIFEST_RESP` (JSON array of `SyncEntry`)
  - `0x04` `FILE_GET` (relative path) / `0x05` `FILE_CHUNK` (offset, chunk bytes `<= 64 KiB`, `FINAL` flag)
  - `0x06` `FILE_MOVE` (`oldPath`, `newPath`) / `0x07` `FILE_DELETE` (`path`)
  - `0x08` `ACK` / `0x09` `ERR` / `0x0A` `PING` / `0x0B` `PONG`
- **Security & `noexcept` Invariants:**
  - `PeerFrameCodec::decodeHeader(...) noexcept` performs **zero heap allocations** (CERT ERR55-CPP).
  - Max frame payload cap: `4 MiB` (`4,194,304` bytes); frames exceeding cap or failing magic/version/CRC32 are rejected immediately.

---

## 4. `HttpSyncChannel` (HTTP/1.1 REST & WebDAV-Compatible)

Minimal HTTP/1.1 client over `ITransport` (keeps `libs/SyncCore` independent of `libs/ScraperCore`):

| Operation | HTTP Request | Notes |
| :--- | :--- | :--- |
| Fetch manifest | `GET <basePath>/.tfm-sync/manifest.json` | JSON array of `SyncEntry`; `404` treated as empty remote |
| Publish manifest | `PUT <basePath>/.tfm-sync/manifest.json` | `Content-Type: application/json` |
| Pull file | `GET <basePath>/<urlEncodedRelPath>` | Streams body with strict size cap + SHA-256 verification |
| Push file | `PUT <basePath>/<urlEncodedRelPath>` | `Content-Type: application/octet-stream` + `X-TFM-SHA256` |
| Move remote | `MOVE <basePath>/<oldPath>` (WebDAV) or `PUT` + `DELETE` fallback | `Destination` header validated against base path |
| Delete remote | `DELETE <basePath>/<urlEncodedRelPath>` | Treats `200`/`204`/`404` as success |

- **Authentication:** Optional `Authorization: Bearer <token>` or `Basic <base64>` header (never logged).
- **Security Bounds:** Every `<relPath>` must pass `FileCore::RelativePath::create()`; response header cap `16 KiB`; response body cap configurable via `SyncConfig::maxTransferBytes`.

---

## 5. Chunked Large-File Streaming & Resumable Staging (`.tfm-part`)

When a file's size exceeds `SyncConfig::maxInlineFileBytes` and the active `ISyncChannel::supportsChunkedTransfer()` returns `true` (e.g., `LocalFolderSyncChannel`):

- **Staging Files:** In-flight transfers write bounded chunks (`[4 KiB, 4 MiB]`, default `256 KiB`) to `<target>.tfm-part` with a key=value checkpoint sidecar `<target>.tfm-part.meta` (`size`, `sha256`).
- **Scanner Exclusion:** Both `SyncEngine::scanDir()` and `LocalFolderSyncChannel::scanRecursive()` ignore `.tfm-part` and `.tfm-part.meta` entries.
- **Resume Verification:** On retry with `SyncConfig::enableResume = true`, transfers resume from the existing `.tfm-part` byte length only when `size` and `sha256` in `.tfm-part.meta` match the source entry and `partSize <= totalSize`.
- **Atomic Commit & Cleanup:** Before committing `<target>.tfm-part` -> `<target>` via `renameFile()`, full streaming SHA-256 is verified; any mismatch deletes `.tfm-part` and `.tfm-part.meta` and returns `SyncError::HashMismatch`.

---

## 6. Directory Lockfiles (`.tfm.lock`) & Pre-Flight Free-Space Check

To prevent concurrent multi-host corruption on shared SMB/USB storage and mid-sync disk exhaustion:

- **Atomic Lock Acquisition:** `DirectoryLock::acquire()` creates `<root>/.tfm.lock` using OS-level exclusive creation (`CreateFileW(..., CREATE_NEW, ...)` on Win32; `open(..., O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644)` on POSIX) via `IFileSystem::createFileExclusive()`.
- **Lockfile Format (UTF-8 key=value, max `1024` bytes):**
  ```text
  nodeId=<localNodeId>
  acquiredMs=<utcEpochMs>
  staleAfterMs=<staleThresholdMs>
  ```
- **Stale Recovery:** If `.tfm.lock` exists and `staleAfterMs > 0` and `(nowEpochMs - acquiredMs) >= staleAfterMs`, the stale lock is removed and exclusive creation is retried once. Malformed or oversized lockfiles are conservatively treated as `SyncError::Locked`.
- **Scanner Exclusion & RAII Cleanup:** Both `SyncEngine::scanDir()` and `LocalFolderSyncChannel::scanRecursive()` ignore `.tfm.lock`. RAII guards (`DirectoryLock` and `RemoteLockGuard`) release local and remote locks on all exit paths.
- **Pre-Flight Space Verification:** After planning and before executing any transfer, `FreeSpaceChecker::verify()` sums required local and remote bytes using zero-heap saturated `std::uint64_t` arithmetic (plus `SyncConfig::freeSpaceMarginBytes` on any side with `> 0` bytes to write) and aborts with `SyncError::InsufficientSpace` if `queryFreeSpace()` reports insufficient room.
