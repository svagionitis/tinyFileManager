# MQTT Synchronization Wire Protocol Specification (v1)

> Used by `libs/SyncCore` (`MqttSyncChannel`). Companion multi-transport spec: [sync_transports_v1.md](sync_transports_v1.md). Any change altering MQTT packet framing, topic layout, or payload fields must update this specification in the same change.

## 1. Transport & MQTT Version

- **Protocol:** MQTT v3.1.1 (OASIS Standard, protocol name `"MQTT"`, protocol level `0x04`).
- **Transport:** TCP (POSIX BSD sockets / Windows Winsock2) or TLS (`mqtts://`) behind `ITransport`.
- **Supported Packet Types:**
  - `CONNECT` (`0x10`), `CONNACK` (`0x20`)
  - `PUBLISH` (`0x30`, QoS 0 and QoS 1), `PUBACK` (`0x40`)
  - `SUBSCRIBE` (`0x82`), `SUBACK` (`0x90`), `UNSUBSCRIBE` (`0xA2`), `UNSUBACK` (`0xB0`)
  - `PINGREQ` (`0xC0`), `PINGRESP` (`0xD0`), `DISCONNECT` (`0xE0`)
- **Security Bounds:**
  - Remaining Length: 1..4 bytes, max value `268,435,455` (5th continuation bit rejected as `Malformed`).
  - Default max inbound packet size enforced by `MqttClient`: `4 MiB` (`4,194,304` bytes).
  - Topic length: `[1, 1024]` UTF-8 bytes; no NUL bytes; `+` and `#` prohibited on `PUBLISH`.

---

## 2. Topic Hierarchy

All topics are rooted under `tfm/v1/<libraryId>/`:

| Topic | QoS | Retain | Payload Format | Purpose |
| :--- | :---: | :---: | :--- | :--- |
| `tfm/v1/<lib>/presence/<nodeId>` | 1 | Yes | `{"online":true,"ts":<epochMs>}` (LWT: `{"online":false}`) | Peer availability |
| `tfm/v1/<lib>/manifest/<nodeId>` | 1 | Yes | JSON array of `SyncEntry` records | Latest library snapshot for 3-way diff |
| `tfm/v1/<lib>/delta/<nodeId>` | 1 | No | JSON single/batch delta (`Create`/`Modify`/`Move`/`Delete`) | Incremental real-time change notifications |
| `tfm/v1/<lib>/chunk/<sha256>/<index>` | 1 | No | Raw binary chunk bytes (`<= 64 KiB`) | Chunked transfer for files `<= maxInlineFileBytes` |
| `tfm/v1/<lib>/ack/<nodeId>` | 1 | No | `{"sha256":"...","ok":true}` | Verified transfer completion acknowledgment |

---

## 3. Manifest Entry Schema (`SyncEntry`)

```json
{
  "path": "Movies/The Matrix (1999)/movie.nfo",
  "sha256": "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
  "size": 1024,
  "mtime": 1700000000000,
  "rev": 42,
  "deleted": false
}
```

### Mandatory Receiver Validation Rules
1. `path` MUST pass `tfm::file::RelativePath::create(path)` (rejects `..`, leading `/`/`\`, Windows drive prefixes `C:`, NUL bytes).
2. `sha256` MUST pass `tfm::file::ContentHash::fromHex(sha256)` (unless `deleted == true`).
3. Reassembled chunk bytes MUST match the declared `sha256` digest before `IFileSystem::writeAtomic()` replaces the destination file.
4. `size` exceeding `SyncConfig::maxInlineFileBytes` is recorded in the manifest without inline MQTT chunk transfer.
