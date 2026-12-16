# Storage-Aware Multithreaded Circular Logging Framework — Implementation Plan

## 1. Goals & Architectural Placement

Design a pure C++17, zero-Qt logging framework for `tinyFileManager` that:
1. **Respects multi-disk scanning (`LocalHdd`, `LocalSsd`, `NetworkShare`, `Unknown`)**: zero synchronous disk I/O on scanner threads, storage-aware batching/flush pacing, same-device contention deferral (avoiding HDD head-thrashing), and structured per-device/storage-kind metadata on every record.
2. **Excels in multithreaded environments**: bounded MPSC ring buffer with zero-heap `noexcept` producer hot path (CERT ERR55-CPP), explicit overflow policies, dedicated background flusher thread, and deterministic RAII shutdown.
3. **Supports circular retention & export**: fixed-capacity in-memory circular buffer (`MemoryRingSink`), bounded on-disk rotating log files (`RotatingFileSink`) with free-space guards, and atomic filtered export (`LogExporter`) to Plain Text, JSON Lines (`.jsonl`), and CSV (`.csv`).

### Library Placement: `libs/FileCore` (`namespace tfm::log`)
- `FileScanner`, `IFileSystem`, `StorageKind`, `DeviceRootInfo`, and `PlatformPaths` already live in `libs/FileCore`.
- Every other Tier 1 library (`MediaCore`, `ScraperCore`, `SyncCore`) and Tier 2/3 target already links `FileCore`.
- Co-locating in `libs/FileCore` avoids a circular dependency between `FileCore` and a separate logging library while preserving zero Qt dependencies (`enforce_zero_qt(FileCore)`).

---

## 2. System Architecture

### ASCII Diagram

```text
+-----------------------------------------------------------------------------------+
|               STORAGE-AWARE MULTITHREADED LOGGING ARCHITECTURE                    |
|                                                                                   |
|  [Scanner Worker Threads: LocalHdd / LocalSsd / NetworkShare]                     |
|  [MediaCore / ScraperCore / SyncCore / UI Threads]                                |
|        |                                                                          |
|        | 1. ScanActivityGuard(deviceInfo)   2. LogEngine::log(record) [noexcept]  |
|        v                                       [0 heap alloc, stack LogRecord]    |
|  +-------------------------+           +---------------------------------------+  |
|  | ScanActivityTracker     |           | LogRingBuffer (Bounded MPSC Ring)     |  |
|  | activeDevices[deviceId] |           | Power-of-2 slots, atomic sequence IDs |  |
|  +------------+------------+           +-------------------+-------------------+  |
|               |                                            |                      |
|               | same-device & StorageKind hint             | batch drain          |
|               v                                            v                      |
|  +-----------------------------------------------------------------------------+  |
|  | LogEngine Flusher Thread (Single Consumer, RAII Join)                       |  |
|  |  -> LogRedactor (0-regex ASCII secret scrubbing: API keys, tokens, passwd)  |  |
|  +--------+-------------------------+--------------------------+---------------+  |
|           |                         |                          |                  |
|           v                         v                          v                  |
|  +-----------------+     +----------------------+     +--------------------+      |
|  | MemoryRingSink  |     | RotatingFileSink     |     | ConsoleSink        |      |
|  | Circular RAM    |     | StorageLogPolicy     |     | stderr / ANSI      |      |
|  | snapshot query  |     | batch + rotate .1..N |     | (CLI / TUI)        |      |
|  +--------+--------+     | + free-space guard   |     +--------------------+      |
|           |              +----------+-----------+                                 |
|           |                         |                                             |
|           v                         v                                             |
|  +-----------------+     +----------------------+                                 |
|  | LogExporter     |     | IFileSystem          |                                 |
|  | Plain/JSONL/CSV |---->| writeAtomic /        |                                 |
|  | via writeAtomic |     | appendBytes / rename |                                 |
|  +-----------------+     +----------------------+                                 |
+-----------------------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    PRODUCERS["Worker Threads: FileScanner (HDD/SSD/NAS), MediaCore, ScraperCore, SyncCore"] -->|"noexcept 0-heap push"| RING["LogRingBuffer (Bounded MPSC Ring)"]
    PRODUCERS -->|"RAII ScanActivityGuard"| TRACKER["ScanActivityTracker (Active Devices)"]
    RING -->|"batch drain"| FLUSHER["LogEngine Flusher Thread"]
    TRACKER -->|"same-device & StorageKind hint"| FILE_SINK["RotatingFileSink"]
    FLUSHER --> REDACT["LogRedactor (Zero-Regex ASCII)"]
    REDACT --> MEM_SINK["MemoryRingSink (Circular RAM)"]
    REDACT --> FILE_SINK
    REDACT --> CON_SINK["ConsoleSink (CLI/TUI)"]
    MEM_SINK --> EXPORTER["LogExporter (Text / JSONL / CSV)"]
    FILE_SINK --> FS["IFileSystem (appendBytes, renameFile, queryFreeSpace)"]
    EXPORTER --> FS
    MEM_SINK --> QT_MODEL["Tier 2: LogTableModel (FileManagerQt)"]
    QT_MODEL --> GUI["Tier 3: tfm-gui Log Viewer"]
```

---

## 3. Core Domain Model & Data Structures

All headers and sources are co-located under `libs/FileCore/` with `#pragma once`, strict `<cstdint>` / `<cstddef>` `std::` qualification, `{}` initialization, `[[nodiscard]]`, enums instead of booleans, and function names `< 30` chars.

### 3.1 `LogTypes.h` / `LogTypes.cpp`
- **`LogLevel : std::uint8_t`**: `Trace = 0U`, `Debug`, `Info`, `Warn`, `Error`, `Fatal`, `Off`.
- **`LogCategory : std::uint8_t`**: `General = 0U`, `Scanner`, `Storage`, `Media`, `Scraper`, `Sync`, `Renamer`, `Ui`.
- **`OverflowPolicy : std::uint8_t`**:
  - `DropNewest`: Drops incoming record when full without blocking producers; increments `dropped`.
  - `PreserveCritical`: Drops `Trace`/`Debug`/`Info` when queue occupancy exceeds 75% so `Warn`/`Error`/`Fatal` are preserved under heavy scan bursts.
- **`LogExportFormat : std::uint8_t`**: `PlainText = 0U`, `JsonLines`, `Csv`.
- **`LogRecord` (Fixed-Size Struct, Zero Heap Allocations)**:
  - `std::int64_t timestampMs{0}` (UTC epoch ms)
  - `std::uint64_t sequenceId{0U}` (monotonic per-engine sequence)
  - `std::uint32_t threadId{0U}` (compact thread hash)
  - `LogLevel level{LogLevel::Info}`
  - `LogCategory category{LogCategory::General}`
  - `tfm::file::StorageKind storageKind{tfm::file::StorageKind::Unknown}`
  - `std::uint8_t truncated{0U}` (`1U` if message or deviceTag was truncated)
  - `char deviceTag[32]{}` (NUL-terminated canonical device tag, e.g. `dev:sda`, `vol:C:/`, `unc://nas/media`)
  - `char message[256]{}` (NUL-terminated UTF-8 payload)
- **`LogFilter`**:
  - `LogLevel minLevel{LogLevel::Trace}`
  - `std::uint32_t categoryMask{0xFFFFFFFFU}`
  - `std::uint8_t storageKindMask{0xFFU}`
  - `std::string devicePrefix{}`
  - `std::int64_t fromTimestampMs{0}`, `std::int64_t toTimestampMs{0}` (`0` = unbounded)
  - `[[nodiscard]] bool matches(const LogRecord& rec) const noexcept`
- **`LogStats`**:
  - `std::uint64_t accepted{0U}`, `dropped{0U}`, `overwritten{0U}`, `flushed{0U}`, `ioErrors{0U}`, `rotations{0U}`.
- Zero-heap `noexcept` ASCII helpers (`logLevelName`, `parseLogLevel`, `logCategoryName`, `parseLogCategory`).

---

## 4. Storage-Aware Flushing & Multi-Disk Scan Respect

### 4.1 `StorageLogPolicy`
On initialization, `RotatingFileSink` queries `IFileSystem::resolveDeviceRoot(logDir, logDevice_)`. Flush cadence and write batching adapt automatically to the destination medium:

| Destination `StorageKind` | Batch Threshold | Flush Interval | Same-Device Scan Active Behavior | Rationale |
| :--- | :--- | :--- | :--- | :--- |
| **`LocalHdd`** | `128 KiB` | `1500 ms` | Defer non-critical flushes (`< Error`) up to `256 KiB` or scan end | Prevents random seek head-thrashing during HDD directory traversal. |
| **`LocalSsd`** | `32 KiB` | `250 ms` | Standard batching (`32 KiB` / `250 ms`) | High IOPS, minimizes SSD write amplification. |
| **`NetworkShare`** | `64 KiB` | `1000 ms` | Coalesce up to `128 KiB`; tolerate transient `IoError` via RAM fallback | Minimizes SMB/NFS round trips; never stalls scanners on NAS hiccups. |
| **`Unknown`** | `32 KiB` | `500 ms` | Elevate batch threshold 2x while scan active on same `deviceId` | Safe balanced default. |

- **`Error` / `Fatal` Bypass**: Records at `>= Error` bypass deferral and trigger an immediate flush so crash/failure diagnostics are never lost.
- **Rotating Sequential Files**: Sequential appends preserve HDD write locality, avoid torn mid-file overwrites on power loss, and remain readable by standard tools while enforcing a strict circular disk cap (`maxFileBytes * (maxRotatedFiles + 1)`).

### 4.2 `ScanActivityTracker` & `ScanActivityGuard`
- Thread-safe reference count map `deviceId -> std::uint32_t activeScans` inside `LogEngine`.
- `FileScanner::scanWithSettings()` and `FileScanner::scanMulti()` construct an RAII `ScanActivityGuard` per resolved `DeviceRootInfo` when a `LogEngine*` is provided.
- While `activeScans[logDevice_.deviceId] > 0U`, `RotatingFileSink` engages its same-device contention profile; when the last scan on that device finishes, `ScanActivityGuard` notifies the flusher to drain deferred bytes.

---

## 5. Multithreading, Circular Buffers & Security

### 5.1 `LogRingBuffer` & `MemoryRingSink`
- **Bounded Lock-Free MPSC `LogRingBuffer`**:
  - Power-of-two capacity clamped to `[64, 65536]` (default `4096`).
  - Vyukov per-slot atomic sequence ring: zero heap allocations, zero locks on the producer hot path (`noexcept`, CERT ERR55-CPP).
  - Supports `OverflowPolicy::DropNewest` and `OverflowPolicy::PreserveCritical` (drops `< Warn` above 75% occupancy).
- **Circular `MemoryRingSink`**:
  - Fixed-capacity circular RAM buffer (clamped `[64, 65536]`, default `4096`) always overwriting the oldest slot on wrap.
  - Thread-safe `snapshot(const LogFilter&)` for UI inspection and on-demand export.

### 5.2 `LogRedactor`
- Runs on the flusher thread before dispatching to any sink.
- Pure linear ASCII scan (zero `std::regex`, bounded `<= 256` bytes).
- Scrubs values following `api_key=`, `apikey=`, `token=`, `password=`, `passwd=`, and `Authorization: Bearer ` with `[REDACTED]`.

### 5.3 `IFileSystem` & `PlatformPaths` Extensions
- **`IFileSystem::appendBytes(std::string_view path, const std::vector<std::uint8_t>& data)`**:
  - Backward-compatible default delegates to `stat()` + `writeRange(path, size, data, false)`.
  - `LocalFileSystem::appendBytes()` uses POSIX `open(..., O_WRONLY | O_CREAT | O_APPEND)` / Win32 `CreateFileW(..., FILE_APPEND_DATA, ...)` for single-syscall sequential appends.
- **`PlatformPaths::logDir()`**:
  - Linux: `$XDG_STATE_HOME/tfm/logs` (fallback `$HOME/.local/state/tfm/logs`).
  - Windows: `%LOCALAPPDATA%/tfm/logs`.

### 5.4 `RotatingFileSink`
- Config (`RotatingFileConfig`): `directory`, `baseName` (default `"tfm.log"`), `maxFileBytes` (clamped `[64 KiB, 100 MiB]`, default `5 MiB`), `maxRotatedFiles` (clamped `[1, 20]`, default `5`), `minFreeSpaceBytes` (default `50 MiB`), `minLevel`.
- Enforces `queryFreeSpace()` pre-flight reserve before appending or rotating.
- Rotates `base.<N-1>` -> `base.<N>` down to `base` -> `base.1`, deleting `base.<N>` first.

### 5.5 `LogExporter`
- Exports filtered records via `IFileSystem::writeAtomic()` in:
  - **`PlainText`**: ISO-8601 UTC timestamp + `[LEVEL] [Category] [Storage:device] message`
  - **`JsonLines`**: RFC 8259 escaped JSON object per line
  - **`Csv`**: RFC 4180 quoted CSV with OWASP formula-injection guard (`=`, `+`, `-`, `@`, `\t`, `\r`)
- Respects `CancelToken` and rejects path traversal (`..`, NUL bytes).

---

## 6. Phased Implementation Plan

1. **Phase 0 — Baseline**: Confirm green baseline build and CTest.
2. **Phase 1 — Core Types, Redactor & Filesystem Seams**: `LogTypes.{h,cpp}`, `LogRedactor.{h,cpp}`, `IFileSystem::appendBytes`, `LocalFileSystem::appendBytes`, `PlatformPaths::logDir`.
3. **Phase 2 — Ring Buffer, Sinks & Async `LogEngine`**: `ILogSink.h`, `LogRingBuffer.{h,cpp}`, `MemoryRingSink.{h,cpp}`, `ConsoleSink.{h,cpp}`, `LogEngine.{h,cpp}`.
4. **Phase 3 — Storage-Aware `RotatingFileSink` & `LogExporter`**: `RotatingFileSink.{h,cpp}`, `LogExporter.{h,cpp}`.
5. **Phase 4 — `FileScanner` & `AppConfig` Integration**: Optional `LogEngine*` in `FileScanner`, `ScanActivityGuard` per device root, and additive `logging` fields in `AppConfig`.
6. **Phase 5 — Tier 2/3 Integration (Follow-up)**: `FileManagerQt::LogTableModel`, `tfm-cli logs export`, `tfm-tui` drawer, `tfm-gui` Log Viewer.
7. **Phase 6 — Full Regression, Compliance & Sanitizer Gate**: Full CTest, ASan/UBSan/TSan, and compliance scripts.

---

## 7. Verification & Test Matrix

| Test Target | Focus | Verification Method |
| :--- | :--- | :--- |
| `TestLogTypes.cpp` | Enum parsing, `LogFilter` compound guards, `LogRedactor`, `StorageLogPolicy` | MC/DC independence vectors |
| `TestLogZeroHeap.cpp` | `LogEngine::log()`, `LogRecord` helpers, `LogRingBuffer::tryPush()` | `ZeroHeapGuard` (CERT ERR55-CPP) |
| `TestLogConcurrency.cpp` | 16 producer threads + reader + exporter + shutdown + overflow | TSan & ASan |
| `TestRotatingFileSink.cpp` | HDD/SSD/NAS policies, same-device deferral, rotation, I/O faults | `MockFileSystem` fault injection |
| `TestLogExporter.cpp` | PlainText, JSONL, CSV + formula guard, cancel, traversal | Deterministic output + UBSan |
| `TestFileScannerLogging.cpp` | Multi-disk `scanMulti` with HDD/SSD/NAS roots | Integration test + full CTest |
