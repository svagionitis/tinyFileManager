# Phase 4 Implementation Plan — `libs/SyncCore` (Multi-Transport & FreeFileSync-Inspired Sync Engine)

> Parent roadmap: [implementation_plan.md](implementation_plan.md) | Previous phase: [phase3_implementation_plan.md](phase3_implementation_plan.md) | Wire Specs: [mqtt_sync_v1.md](protocols/mqtt_sync_v1.md), [sync_transports_v1.md](protocols/sync_transports_v1.md)

## 1. Objective & Exit Criteria

Phase 4 delivers the zero-Qt, cross-platform (**Windows + Linux**) `libs/SyncCore` library combining:
1. A **FreeFileSync-inspired, transport-agnostic three-way synchronization engine** (`SyncStateDb`, `SyncPlanner`, `ConflictResolver`, `SyncEngine`) supporting **Two-Way**, **Mirror**, and **Update** variants, **SHA-256 move/rename detection**, **fail-safe atomic copy**, and **versioned trash** (`.tfm-versions/`).
2. A **pluggable `ISyncChannel` transport seam** with **four built-in zero-dependency transports**:
   - **`MqttSyncChannel`** — MQTT v3.1.1 broker pub/sub (`MqttCodec`, `MqttClient`, `ITransport`) with `noexcept` zero-heap header decoding (CERT ERR55-CPP).
   - **`LocalFolderSyncChannel`** — Direct filesystem / USB / mounted SMB & NFS folder-to-folder sync via `FileCore::IFileSystem` (classic FreeFileSync workflow; full multi-GB media support).
   - **`DirectTcpSyncChannel`** — Brokerless LAN peer-to-peer sync over `ITransport` using a zero-heap `noexcept` 16-byte framed binary protocol (`PeerFrameCodec` with CRC32).
   - **`HttpSyncChannel`** — Firewall-friendly HTTP/1.1 REST & WebDAV-compatible sync (`GET`/`PUT`/`MOVE`/`DELETE`) over `ITransport`.

**Phase 4 is complete only when all exit gates pass:**
1. Clean build with `-DWARNINGS_AS_ERRORS=ON -DENABLE_HARDENING=ON -DTFM_ENABLE_QT=OFF` on Windows MSVC 2022 and Linux GCC/Clang.
2. Full CTest suite (Phases 0–3 + `TestSyncCore`) passes 100% offline with 0 failures.
3. Zero-heap `noexcept` tests (`TestMqttCodecZeroHeap`, `TestPeerFrameCodecZeroHeap`) verify **zero dynamic heap allocations** in `MqttCodec::decodeHeader` and `PeerFrameCodec::decodeHeader` (`ZeroHeapGuard`, CERT ERR55-CPP).
4. DO-178C-inspired MC/DC & fault-injection tests verify:
   - MQTT Remaining-Length 1..4 byte boundaries & 5-byte overflow rejection.
   - `PeerFrameCodec` magic/version/length-cap/CRC32 rejection and 1-byte TCP fragmentation via `MockTransport`.
   - `HttpSyncChannel` status handling (`200`/`204`/`404`/`401`/`500`), header/body cap enforcement, and auth header redaction.
   - `LocalFolderSyncChannel` folder-to-folder `TwoWay`/`Mirror`/`Update`, zero-copy rename on `MoveRemote`, and `.tfm-versions/` archival over `MockFileSystem`.
   - Path traversal rejection (`..`, absolute paths, NUL bytes) in incoming sync manifests across all transports.
   - Two-node simulated sync for `TwoWay`, `Mirror`, `Update`, move detection, `BothModified` / `ModifyDelete` conflicts, and fail-safe rollback on corrupted SHA-256.
5. Static audits pass with exit code `0`:
   - `verify_iwyu_cstdint.py --strict libs tests`
   - `verify_function_lengths.py libs tests`
   - `verify_type_conversions.py libs tests`
   - `verify_relative_paths.py --strict`

---

## 2. FreeFileSync Design Mapping & Transport Selection

| FreeFileSync Concept | `libs/SyncCore` Equivalent | Adaptation for Multi-Transport Sync |
| :--- | :--- | :--- |
| **`sync.ffs_db` baseline snapshot** | `SyncStateDb` | Stores last-synced `(RelativePath, ContentHash, FileSize, FileTimestamp, SyncRevision)` to distinguish local delete vs. remote create in 3-way diff. |
| **Two-Way / Mirror / Update** | `SyncVariant` (`TwoWay`, `Mirror`, `Update`) | `TwoWay` propagates both directions + flags conflicts; `Mirror` forces target to match source; `Update` is additive-only (no deletes). |
| **Inode/File-ID Move Detection** | `SyncPlanner` SHA-256 Move Detection | Uses `ContentHash` (SHA-256) so renames/moves work across Linux (ext4), Windows (NTFS), SMB, and remote peers without re-transferring multi-GB files. |
| **Conflict Detection ("Both changed")** | `ConflictResolver` (`BothModified`, `ModifyDelete`) | Supports `ManualQueue` (FFS default — never silently overwrites), `KeepBoth`, `LocalWins`, `RemoteWins`, `NewestMtime`. |
| **Fail-Safe Atomic Copy** | Temp staging + SHA-256 verify + `IFileSystem::writeAtomic` | Reassembles/copies into `.tfm-sync-tmp-<hash>`, verifies SHA-256 digest, then atomically replaces destination. |
| **Versioning / Recycle** | `DeletionPolicy::Versioning` | Moves overwritten or deleted targets into `.tfm-versions/<epochMs>/<relPath>` before replacing/removing. |
| **Local / SMB / SFTP / Cloud targets** | Pluggable `ISyncChannel` | `LocalFolderSyncChannel` (local/USB/SMB/NFS), `MqttSyncChannel` (broker pub/sub), `DirectTcpSyncChannel` (brokerless LAN P2P), `HttpSyncChannel` (HTTP/WebDAV). |

---

## 3. `libs/SyncCore` Architecture

### ASCII Diagram: Multi-Transport Three-Way Sync Pipeline

```
+-------------------------------------------------------------------------------+
|                         libs/SyncCore (tfm::sync)                             |
|                                                                               |
|   [FreeFileSync-Inspired 3-Way Sync Engine (Transport-Agnostic)]              |
|     SyncStateDb (baseline) + Local Snapshot + Remote Manifest                 |
|               │                                                               |
|               ▼                                                               |
|     SyncPlanner (TwoWay / Mirror / Update + SHA-256 Move Detection)           |
|               ├──► ConflictResolver (ManualQueue / KeepBoth / Wins)           |
|               └──► SyncEngine (fail-safe atomic copy, SHA-256, versioning)    |
|                              │                                                |
|                              ▼                                                |
|                       [ ISyncChannel ]                                        |
|          ┌──────────────┬────┴───────────┬──────────────┐                     |
|          ▼              ▼                ▼              ▼                     |
|   MqttSyncChannel  LocalFolderSync   DirectTcpSync  HttpSyncChannel           |
|   (MqttClient +    (FileCore::       (PeerFrame     (HTTP/1.1 REST /          |
|    MqttCodec)       IFileSystem)      Codec)         WebDAV-lite)             |
|          │                               │              │                     |
|          └───────────────┬───────────────┴──────────────┘                     |
|                          ▼                                                    |
|         ITransport ◄── TcpTransport (POSIX / Win32) | MockTransport           |
|                                                                               |
|   Depends on: libs/FileCore + libs/MediaCore (Tier 1, strictly zero Qt)       |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: SyncCore Dependencies

```mermaid
flowchart TD
    FC["libs/FileCore<br/>(IFileSystem, RelativePath, ContentHash)"]
    VO["SyncValueObjects &amp; SyncTypes"]
    TR["ITransport &amp; TcpTransport<br/>(POSIX / Winsock2)"]
    CH["ISyncChannel (Pluggable Transport Seam)"]

    MQTT["MqttSyncChannel<br/>(MqttCodec 0-heap + MqttClient)"]
    FOLD["LocalFolderSyncChannel<br/>(Local / USB / SMB / NFS)"]
    PTCP["DirectTcpSyncChannel<br/>(PeerFrameCodec 0-heap + CRC32)"]
    HTTP["HttpSyncChannel<br/>(HTTP/1.1 REST / WebDAV-lite)"]

    DB["SyncStateDb (Baseline Snapshot)"]
    PL["SyncPlanner (3-Way Diff + Moves)<br/>&amp; ConflictResolver"]
    SE["SyncEngine (Fail-Safe Copy &amp; Versioning)"]

    VO --> FC
    MQTT --> CH & TR & VO
    FOLD --> CH & FC & VO
    PTCP --> CH & TR & VO
    HTTP --> CH & TR & VO
    DB --> VO & FC
    PL --> DB & VO
    SE --> CH & PL & FC
```

---

## 4. Deliverables & Exact File List

All headers (`.h`) and implementations (`.cpp`) are co-located directly inside `libs/SyncCore/`.

| Step | Production Files (`libs/SyncCore/`) | Companion Tests (`tests/SyncCoreTests/`) |
| :--- | :--- | :--- |
| **4.1** | `SyncValueObjects.{h,cpp}`, `SyncTypes.h`, `ISyncChannel.h` | `TestSyncValueObjects.cpp` |
| **4.2** | `ITransport.h`, `TcpTransport.{h,cpp}` | *(covered via `MockTransport` + loopback smoke)* |
| **4.3** | `MqttCodec.{h,cpp}`, `MqttClient.{h,cpp}`, `MqttSyncChannel.{h,cpp}` | `TestMqttCodecZeroHeap.cpp`, `TestMqttClient.cpp` |
| **4.4** | `LocalFolderSyncChannel.{h,cpp}` | `TestLocalFolderSyncChannel.cpp` |
| **4.5** | `PeerFrameCodec.{h,cpp}`, `DirectTcpSyncChannel.{h,cpp}`, `HttpSyncChannel.{h,cpp}` | `TestPeerAndHttpChannels.cpp` |
| **4.6** | `SyncStateDb.{h,cpp}`, `SyncPlanner.{h,cpp}`, `ConflictResolver.{h,cpp}` | `TestSyncPlannerAndConflicts.cpp` |
| **4.7** | `SyncEngine.{h,cpp}` | `TestSyncEngine.cpp` |
| **4.8** | `libs/SyncCore/CMakeLists.txt` + root `CMakeLists.txt` | `tests/SyncCoreTests/CMakeLists.txt` + `tests/CMakeLists.txt` |

---

## 5. Detailed Step-by-Step Plan (Verifiable Goals)

### Step 4.1 — Sync Value Objects, Types & `ISyncChannel` Seam
- **`SyncValueObjects.{h,cpp}`**:
  - `NodeId`: validated ASCII slug `[a-zA-Z0-9_-]`, length `[1, 48]` (rejects `/`, `+`, `#`, NUL).
  - `LibraryId`: validated ASCII slug `[a-zA-Z0-9_-]`, length `[1, 48]`.
  - `MqttTopic`: validated non-empty UTF-8 topic (length `<= 1024`, rejects NUL; `isPublishValid()` also rejects `+` and `#` wildcards).
  - `SyncRevision`: explicit `std::uint64_t` monotonic Lamport clock (`next()`, comparison operators).
- **`SyncTypes.h`**:
  - `SyncChannelKind` (`Mqtt`, `LocalFolder`, `DirectTcp`, `HttpRest`).
  - `SyncVariant` (`TwoWay`, `Mirror`, `Update`), `ConflictPolicy` (`ManualQueue`, `KeepBoth`, `LocalWins`, `RemoteWins`, `NewestMtime`), `DeletionPolicy` (`Permanent`, `Versioning`).
  - `SyncActionKind` (`NoOp`, `PushFile`, `PullFile`, `MoveLocal`, `MoveRemote`, `DeleteLocal`, `DeleteRemote`, `Conflict`).
  - `SyncEntry` (`RelativePath`, `ContentHash`, `FileSize`, `FileTimestamp`, `SyncRevision`, `bool deleted`).
- **`ISyncChannel.h`**:
  - Pure virtual transport seam: `channelKind()`, `connect()`, `disconnect()`, `isConnected()`, `fetchRemoteManifest()`, `publishManifest()`, `pullFile()`, `pushFile()`, `moveRemote()`, `deleteRemote()`.
- **Verify:** `TestSyncValueObjects` passes MC/DC validation vectors for `NodeId`, `LibraryId`, `MqttTopic`, and `SyncRevision`.

### Step 4.2 — Cross-Platform `ITransport` & `TcpTransport`
- **`ITransport.h`**: non-throwing byte-stream seam (`connect`, `disconnect`, `isConnected`, `read`, `write`).
- **`TcpTransport.{h,cpp}`**: POSIX BSD sockets (`<sys/socket.h>`, `poll`) on Linux and Winsock2 (`<winsock2.h>`, `WSAPoll`, RAII `WSAStartup` guard) on Windows.
- **Verify:** Compiles with 0 warnings under MSVC `/W4 /WX` (links `ws2_32`) and Linux GCC/Clang.

### Step 4.3 — MQTT v3.1.1 Transport (`MqttCodec`, `MqttClient`, `MqttSyncChannel`)
- **`MqttCodec.{h,cpp}`** (conforming to [mqtt_sync_v1.md](protocols/mqtt_sync_v1.md)):
  - `decodeHeader(...) noexcept -> DecodeStatus` — **strictly zero heap allocations** (CERT ERR55-CPP), 1..4 byte Remaining Length with overflow guard (`> 268,435,455` rejected).
  - Encoders/decoders for `CONNECT`, `CONNACK`, `PUBLISH` (QoS 0/1), `PUBACK`, `SUBSCRIBE`, `SUBACK`, `UNSUBSCRIBE`, `PINGREQ`, `PINGRESP`, `DISCONNECT`.
- **`MqttClient.{h,cpp}`**:
  - Drives `ITransport` + `MqttCodec` with bounded receive buffer (`4 MiB` cap), 1-byte TCP fragmentation reassembly, QoS 1 inflight tracking, and injectable-clock keep-alive.
- **`MqttSyncChannel.{h,cpp}`**:
  - Implements `ISyncChannel` over `MqttClient` topics (`tfm/v1/<lib>/...`), enforcing `maxInlineFileBytes` (default `64 MiB`, chunk size `64 KiB`).
- **Verify:** `TestMqttCodecZeroHeap` confirms `ZeroHeapGuard` (`allocCount() == 0U`) and Remaining-Length MC/DC vectors; `TestMqttClient` verifies 1-byte fragmentation, QoS 1 `PUBACK`, and mid-packet disconnects via `MockTransport`.

### Step 4.4 — Direct Filesystem Transport (`LocalFolderSyncChannel`)
- **`LocalFolderSyncChannel.{h,cpp}`** (conforming to [sync_transports_v1.md](protocols/sync_transports_v1.md)):
  - Implements `ISyncChannel` directly over `FileCore::IFileSystem` for local folders, external USB drives, and mounted SMB/CIFS/NFS shares.
  - Scans target directory to build remote manifest, copies full-size files via staging + `writeAtomic`, executes `moveRemote` via zero-copy `renameFile`, and archives overwritten/deleted files into `.tfm-versions/` when `DeletionPolicy::Versioning` is enabled.
- **Verify:** `TestLocalFolderSyncChannel` tests `TwoWay`/`Mirror`/`Update`, move propagation without byte copy, `.tfm-versions/` archival, and `IFileSystem` write-failure injection over `MockFileSystem`.

### Step 4.5 — Brokerless P2P TCP & HTTP/WebDAV Transports (`DirectTcpSyncChannel`, `HttpSyncChannel`)
- **`PeerFrameCodec.{h,cpp}`** (conforming to [sync_transports_v1.md](protocols/sync_transports_v1.md)):
  - 16-byte fixed big-endian header (`"TFMS"`, version `1`, opcode, flags, `uint32` payload length, `uint32` CRC32).
  - `decodeHeader(...) noexcept` performs **zero heap allocations** (CERT ERR55-CPP); rejects bad magic, unsupported version, payload `> 4 MiB`, or CRC32 mismatch.
- **`DirectTcpSyncChannel.{h,cpp}`**:
  - Implements `ISyncChannel` over `ITransport` + `PeerFrameCodec` with chunked `FILE_CHUNK` transfers (`<= 64 KiB` frames) for brokerless LAN peer-to-peer sync of arbitrary-size files.
- **`HttpSyncChannel.{h,cpp}`**:
  - Minimal HTTP/1.1 REST / WebDAV-compatible `ISyncChannel` over `ITransport` (`GET`/`PUT`/`MOVE`/`DELETE`), bounded headers (`16 KiB`), bounded body, optional `Bearer`/`Basic` auth (never logged), and `404`-as-empty-manifest handling.
- **Verify:** `TestPeerAndHttpChannels` tests `ZeroHeapGuard` on `PeerFrameCodec::decodeHeader`, CRC32 corruption rejection, 1-byte fragmentation, and HTTP `200`/`204`/`404`/`401`/`500` + oversized-header fault injection over `MockTransport`.

### Step 4.6 — FreeFileSync-Inspired `SyncStateDb`, `SyncPlanner` & `ConflictResolver`
- **`SyncStateDb.{h,cpp}`**:
  - Persists and loads baseline `SyncEntry` snapshots via `IFileSystem::writeAtomic` (`sync.tfm_db`).
- **`SyncPlanner.{h,cpp}`**:
  - Three-way comparison (`Baseline` vs `Local` vs `Remote`) across `TwoWay`, `Mirror`, and `Update` variants, with `±2 s` FAT/SMB mtime tolerance and **SHA-256 Move Detection**.
- **`ConflictResolver.{h,cpp}`**:
  - Detects `BothModified` and `ModifyDelete` conflicts and applies `ConflictPolicy` (`ManualQueue`, `KeepBoth`, `LocalWins`, `RemoteWins`, `NewestMtime`).
- **Verify:** `TestSyncPlannerAndConflicts` covers all 3 variants, move detection, every conflict policy, and MC/DC vectors for 3-way state transitions.

### Step 4.7 — Transport-Agnostic `SyncEngine`
- **`SyncEngine.{h,cpp}`**:
  - Orchestrates `SyncStateDb` + `SyncPlanner` + `ConflictResolver` + any `ISyncChannel` implementation.
  - Rejects any incoming remote entry failing `RelativePath::create()` (path traversal defense).
  - **Fail-safe copy:** verifies full SHA-256 `ContentHash` before atomic write via `IFileSystem::writeAtomic`.
  - **Versioning:** moves overwritten/deleted files to `.tfm-versions/<epochMs>/<relPath>` when `DeletionPolicy::Versioning` is enabled.
- **Verify:** `TestSyncEngine` runs end-to-end sync scenarios across `LocalFolderSyncChannel`, `MqttSyncChannel`, `DirectTcpSyncChannel`, and `HttpSyncChannel`, verifying file transfer, move propagation, conflict `KeepBoth` suffixing, corrupted SHA-256 rollback, path-traversal rejection, and `.tfm-versions/` archival.

### Step 4.8 — CMake Wiring & Full Verification Gate
- Add `libs/SyncCore/CMakeLists.txt`, register `add_subdirectory(libs/SyncCore)` in root `CMakeLists.txt` (behind `if(TFM_ENABLE_SYNC)`), add `tests/SyncCoreTests/CMakeLists.txt`, and wire `tests/CMakeLists.txt`.
- **Verify:**
  - `cmake --build build --config RelWithDebInfo --parallel` -> 0 warnings, 0 errors.
  - `ctest --test-dir build -C RelWithDebInfo --output-on-failure --parallel` -> 100% pass (Phases 0–4).
  - `verify_iwyu_cstdint.py --strict libs tests`, `verify_function_lengths.py libs tests`, `verify_type_conversions.py libs tests`, and `verify_relative_paths.py --strict` all exit `0`.

---

## 6. Key Risks & Guardrails

- **Zero Heap in Wire Decoders:** Both `MqttCodec::decodeHeader` and `PeerFrameCodec::decodeHeader` must never allocate on the heap so malformed/flooded peer packets cannot trigger `std::bad_alloc` inside `noexcept` receive paths (CERT ERR55-CPP).
- **Path Traversal from Untrusted Peers:** Every incoming `RelativePath` across all 4 `ISyncChannel` implementations must pass `RelativePath::create()` before touching `IFileSystem`.
- **Large Media Files by Transport:** `LocalFolderSyncChannel`, `DirectTcpSyncChannel`, and `HttpSyncChannel` stream arbitrary-size media files natively; `MqttSyncChannel` enforces `maxInlineFileBytes` (default `64 MiB`) to protect MQTT brokers while still syncing catalog metadata, `.nfo`, subtitles, and artwork.
- **Zero `SyncCore -> ScraperCore` Coupling:** `HttpSyncChannel` uses a minimal HTTP/1.1 framer over `ITransport`, preserving Tier 1 library independence.
