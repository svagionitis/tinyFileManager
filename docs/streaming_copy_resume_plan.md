# Detailed Implementation Plan: Streaming Large-File Copy, Resume & Bandwidth Throttling

> Parent roadmap: [future_features.md](future_features.md) | Sync transports spec: [sync_transports_v1.md](protocols/sync_transports_v1.md)

## 1. Objective & Architectural Constraints

Enable **O(1)-memory streaming transfer** for files larger than `SyncConfig::maxInlineFileBytes` in bounded chunks (`256 KiB` default), with **deterministic MB/s bandwidth throttling**, **resumable `.tfm-part` temp files** across interruptions/cancellations, and **end-to-end SHA-256 verification** before atomic commit.

### Non-Negotiable Invariants
- **O(1) Bounded Memory:** Streaming copy and chunked sync never buffer an entire large file in RAM; peak per-transfer buffer is strictly `<= streamChunkBytes` (clamped `[4 KiB, 4 MiB]`).
- **Zero-Qt Tier 1 Core (`libs/FileCore` & `libs/SyncCore`):** `IFileSystem::writeRange()`, `BandwidthLimiter`, `StreamingCopier`, and chunked `ISyncChannel` extensions are pure C++17 with zero Qt dependencies and injectable seams (`IFileSystem`, clock/sleep callbacks, `CancelToken`).
- **Zero-Heap Pacing Fast Path (CERT ERR55-CPP):** `BandwidthLimiter::computeDelayMs()` is `noexcept` and performs zero heap allocations (`ZeroHeapGuard` verified).
- **Crash-Safe Atomic Commit & Corruption Rejection:**
  - Partial writes target `<dst>.tfm-part` + `<dst>.tfm-part.meta` (never mutating `<dst>` until the full file is written and SHA-256 verified).
  - On `CancelToken` cancellation or transient I/O error, `<dst>.tfm-part` and `.meta` are preserved so the next run resumes from `bytesWritten`.
  - On final SHA-256 mismatch, `<dst>.tfm-part` and `.meta` are deleted and `HashMismatch` is returned without touching `<dst>`.
- **Backward Compatibility:**
  - `IFileSystem::writeRange()` and `ISyncChannel` chunk methods have default implementations so all existing mocks and channels continue compiling unchanged.
  - Files `<= maxInlineFileBytes` continue using the existing inline path; new fields on `SyncConfig` and `SyncSummary` are appended at the end with safe defaults (`maxBandwidthBytesPerSec = 0` unlimited, `enableResume = true`, `streamChunkBytes = 256 KiB`).

---

## 2. System Architecture

### ASCII Diagram: Streaming Copy, Resume & Throttling Pipeline

```
+-------------------------------------------------------------------------------+
|          STREAMING LARGE-FILE COPY, RESUME & BANDWIDTH THROTTLING             |
|                                                                               |
|  Source File (> maxInlineFileBytes)                                           |
|       │                                                                       |
|       ▼  1. Inspect <dst>.tfm-part + <dst>.tfm-part.meta                      |
|  [Resume Check]                                                               |
|   • Size + SHA-256/mtime match & partSize <= srcSize -> resume at partSize    |
|   • Mismatch or !enableResume -> start fresh at offset 0 (truncate=true)      |
|       │                                                                       |
|       ▼  2. Bounded Chunk Loop (chunkBytes in [4 KiB, 4 MiB])                 |
|  ┌─────────────────────────────────────────────────────────────────────────┐  |
|  │ Check CancelToken -> src.readRange(offset, chunk)                       │  |
|  │   -> BandwidthLimiter::throttle(bytes) (token bucket, injectable clock) │  |
|  │   -> dst.writeRange(<dst>.tfm-part, offset, chunk)                      │  |
|  │   -> update <dst>.tfm-part.meta + progress callback                     │  |
|  └─────────────────────────────────────────────────────────────────────────┘  |
|       │                                                                       |
|       ▼  3. Finalize & Atomic Commit                                          |
|   • Streaming SHA-256 check via ContentHasher::hashFile(<dst>.tfm-part)       |
|   • Mismatch -> delete .tfm-part/.meta, return HashMismatch                   |
|   • Match    -> dst.renameFile(<dst>.tfm-part, <dst>), delete .meta           |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: SyncEngine Transfer Dispatch

```mermaid
flowchart TD
    START["SyncEngine::execPush / execPull"] --> CHECK{"size > maxInlineFileBytes AND channel.supportsChunkedTransfer()?"}
    CHECK -->|No| INLINE["Existing Inline Path (readBytes -> pushFile / pullFile)"]
    CHECK -->|Yes| RESUME["queryResumeOffset() -> inspect .tfm-part + .tfm-part.meta"]
    RESUME --> LOOP["Chunk Loop: readRange -> BandwidthLimiter -> pushChunk / pullChunk + writeRange"]
    LOOP -->|Cancelled / I/O Error| KEEP["Preserve .tfm-part + .meta for Next Resume"]
    LOOP -->|EOF| VERIFY["Streaming SHA-256 Verify"]
    VERIFY -->|Mismatch| CLEAN["Remove .tfm-part + .meta -> Return HashMismatch"]
    VERIFY -->|Match| COMMIT["Atomic renameFile(.tfm-part -> dst) + Remove .meta"]
```

---

## 3. Data Model & API Design

### 3.1 `libs/FileCore/IFileSystem.h` (Chunked Write Seam)

Add backward-compatible virtual method:
```cpp
[[nodiscard]] virtual FileError writeRange(std::string_view path,
                                           std::uint64_t offset,
                                           const std::vector<std::uint8_t>& data,
                                           bool truncate = false);
```
- `LocalFileSystem::writeRange()`: cross-platform binary random-access write (`std::fstream` / POSIX `open`+`lseek`+`write` / Win32 `CreateFileW`+`SetFilePointerEx`+`WriteFile`) creating the file when `truncate == true` or missing, and writing `data` at `offset`.
- `MockFileSystem::writeRange()`: in-memory offset write supporting `setNextError()` fault injection and zero-fill extension when `offset > curSize`.

### 3.2 `libs/FileCore/BandwidthLimiter.{h,cpp}`

Token-bucket pacer with deterministic injectable clock/sleep callbacks:
```cpp
class BandwidthLimiter final {
public:
    explicit BandwidthLimiter(std::uint64_t maxBytesPerSec = 0U) noexcept;

    /// @brief Compute required sleep delay in ms for transferBytes (zero-heap, noexcept).
    [[nodiscard]] std::uint64_t computeDelayMs(std::size_t transferBytes,
                                               std::int64_t nowMs) noexcept;

    /// @brief Throttle using injectable clock & sleep functions (defaults to steady_clock/sleep_for).
    void throttle(std::size_t transferBytes,
                  std::int64_t (*clockMsFn)() = nullptr,
                  void (*sleepMsFn)(std::uint64_t) = nullptr) noexcept;
};
```
- When `maxBytesPerSec == 0`, returns `0` immediately (unlimited).
- Refills bucket proportionally to elapsed ms (`(elapsedMs * maxBytesPerSec) / 1000`, overflow-safe), caps burst at 1 second (`maxBytesPerSec`), and computes exact deficit delay when tokens are insufficient.

### 3.3 `libs/FileCore/StreamingCopier.{h,cpp}`

```cpp
enum class CopyError : std::uint8_t {
    Ok = 0U,
    InvalidArg,
    IoError,
    HashMismatch,
    Canceled
};

struct StreamCopyOptions final {
    std::size_t chunkBytes{256U * 1024U};
    std::uint64_t maxBytesPerSec{0U};
    bool enableResume{true};
    bool verifyHash{true};
};

struct StreamCopyResult final {
    CopyError error{CopyError::Ok};
    std::uint64_t totalBytes{0U};
    std::uint64_t transferredBytes{0U};
    std::uint64_t resumedFromOffset{0U};
    std::size_t chunksTransferred{0U};
};
```
- Checkpoint sidecar `<dst>.tfm-part.meta` stores key=value lines (`size=...`, `sha256=...`, `mtime=...`, `written=...`).
- Validates `partSize == written` (or `partSize <= expectedSize`) before resuming.

### 3.4 `libs/SyncCore/ISyncChannel.h`, `LocalFolderSyncChannel`, `SyncTypes.h`, `SyncEngine`
- Extend `ISyncChannel` with backward-compatible default methods: `supportsChunkedTransfer()`, `queryResumeOffset()`, `pullChunk()`, `pushChunk()`.
- Implement chunked transfer + `.tfm-part` resume in `LocalFolderSyncChannel`.
- Append to `SyncConfig`: `streamChunkBytes`, `maxBandwidthBytesPerSec`, `enableResume`.
- Append to `SyncSummary`: `streamedBytes`, `resumedFiles`.
- Update `SyncEngine::execPush()` & `execPull()` to dispatch files `> config_.maxInlineFileBytes` through chunked streaming + `BandwidthLimiter` when `channel_.supportsChunkedTransfer()` is true.

---

## 4. Step-by-Step Implementation Plan

### Step 1: Implement `IFileSystem::writeRange`, `BandwidthLimiter`, and `StreamingCopier` (`libs/FileCore`)
- **Files:**
  - `libs/FileCore/IFileSystem.h`, `LocalFileSystem.{h,cpp}`, `tests/TestSupport/MockFileSystem.{h,cpp}`
  - `libs/FileCore/BandwidthLimiter.{h,cpp}` & `libs/FileCore/StreamingCopier.{h,cpp}` (registered in `libs/FileCore/CMakeLists.txt`)
  - `tests/FileCoreTests/TestStreamingCopier.cpp` (registered in `tests/FileCoreTests/CMakeLists.txt`)
- **Verify:**
  - `ZeroHeapGuard` verifies 0 heap allocations in `BandwidthLimiter::computeDelayMs()`.
  - Unit tests cover virtual-clock throttling math, full multi-chunk copy, mid-copy cancellation + resume from exact offset (verifying `resumedFromOffset > 0` and fewer bytes transferred on retry), stale checkpoint invalidation when source changes, SHA-256 mismatch cleanup (`.tfm-part` deleted, destination untouched), and `MockFileSystem::setNextError` I/O fault injection.

### Step 2: Integrate Chunked Streaming & Resume into `ISyncChannel`, `LocalFolderSyncChannel`, and `SyncEngine`
- **Files:**
  - `libs/SyncCore/SyncTypes.h` (append `streamChunkBytes`, `maxBandwidthBytesPerSec`, `enableResume` to `SyncConfig`; append `streamedBytes`, `resumedFiles` to `SyncSummary`)
  - `libs/SyncCore/ISyncChannel.h`, `LocalFolderSyncChannel.{h,cpp}`, `SyncEngine.cpp`
  - `docs/protocols/sync_transports_v1.md` (document `.tfm-part` chunked resume contract)
- **Verify:**
  - Extend `tests/SyncCoreTests/TestSyncEngine.cpp`:
    - Large-file sync (`size > maxInlineFileBytes` with small test threshold e.g. `1024` bytes) streams in bounded `256`-byte chunks, verifies SHA-256, commits atomically, and reports `summary.streamedBytes`.
    - Pre-populated partial `.tfm-part` + `.tfm-part.meta` resumes cleanly and increments `summary.resumedFiles`.
    - Corrupted remote chunk triggers `SyncError::HashMismatch` and removes `.tfm-part` without touching existing local file.

### Step 3: CLI (`tfm-cli sync once`) & Qt6 GUI (`FileManagerController` & `SyncFilterDialog`) Integration
- **Files:**
  - `apps/cli/CliTypes.h`, `CliParser.cpp`, `CliApp.cpp`: add `--bandwidth-mbps <N>`, `--chunk-kb <N>`, `--no-resume` to `tfm-cli sync once` and emit `streamedBytes`/`resumedFiles` in JSON output.
  - `libs/FileManagerQt/FileManagerController.{h,cpp}` & `apps/gui-qt/SyncFilterDialog.{h,cpp}`: expose bandwidth limit (MB/s) and resume toggle in `SyncFilterDialog` and forward into `SyncConfig`.
- **Verify:**
  - Extend `tests/CliTuiTests/TestCliParser.cpp`, `TestCliApp.cpp`, and `tests/FileManagerQtTests/TestFileManagerQt.cpp`.

### Step 4: Full Verification & Compliance Gate
- **Checks:**
  - Full `RelWithDebInfo` build with `/W4` + `/WX` (zero warnings).
  - Full CTest suite (100% pass, including `TestFileManagerQt`).
  - All 4 static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`).
  - Mark **Streaming Large-File Copy, Resume & Bandwidth Throttling** as *Done* in [future_features.md](future_features.md).

---

## 5. Risk & Edge-Case Matrix

| Edge Case | Mitigation | Test Coverage |
| :--- | :--- | :--- |
| Interrupted transfer leaves partial `.tfm-part` | Preserves `.tfm-part` + `.meta` on cancel/I/O error; resumes on retry | `TestStreamingCopier` cancel-and-resume test |
| Source file modified before resume retry | Checkpoint compares `size` + `sha256`/`mtime`; mismatch restarts at 0 | `TestStreamingCopier` stale-checkpoint reset test |
| Corrupted chunk / bit-flip during transfer | Streaming `ContentHasher::hashFile()` rejects and deletes `.tfm-part` | `TestStreamingCopier` + `TestSyncEngine` hash-mismatch tests |
| `chunkBytes` set to 0 or > 4 MiB | Clamped to `[4 KiB, 4 MiB]` before allocating chunk buffer | `TestStreamingCopier` chunk-clamp boundary test |
| `maxBytesPerSec == 0` (unlimited) | Fast-path returns `0` ms delay immediately with 0 allocs | `TestStreamingCopier` `ZeroHeapGuard` test |
| Clock moving backward (`nowMs < lastRefillMs`) | Guarded `elapsedMs = (nowMs > lastMs) ? (nowMs - lastMs) : 0` | `TestStreamingCopier` monotonic-clock edge test |
| Existing `.tfm-part` / `.tfm-part.meta` seen by scanner | Excluded from `LocalFolderSyncChannel::scanRecursive` & `SyncEngine::scanDir` | `TestSyncEngine` streaming sync test |
