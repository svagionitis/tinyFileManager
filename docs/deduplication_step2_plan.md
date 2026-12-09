# Step 2: Exact Byte-by-Byte Deduplicator (`libs/FileCore`) — Implementation Plan

> Parent plan: [deduplication_plan.md](deduplication_plan.md) (Step 2) | Prerequisite: [deduplication_step1_plan.md](deduplication_step1_plan.md) (Done)

## 1. Objective

Implement **Mechanism 1 — Exact Byte-by-Byte File Deduplication** (`ExactDuplicateFinder`) in `libs/FileCore` (strictly zero Qt, pure C++17):

- Defaults to **direct streaming byte-by-byte comparison** (FreeFileSync-style: zero hashing, early exit on the first differing byte) with **constant bounded RAM** (64 KiB chunks via `IFileSystem::readRange()`).
- Exposes selectable comparison strategies in `ExactDupOptions` (`DirectByteByByte` [default], `HashThenByteVerify`, and `HashOnly`) so callers can choose pure byte-by-byte streaming or hash-accelerated N-way bucketing.
- Handles **hardlinks** (via `FileStat::sameFileIdentity()`), **0-byte files**, **cooperative cancellation**, **per-file I/O fault isolation**, and **bounded multi-threaded execution** via `TaskScheduler`.

---

## 2. FreeFileSync Findings & Design Integration

Research into FreeFileSync's **"Compare by file content"** mode highlights two complementary trade-offs:

1. **How FreeFileSync works:**
   - Uses **no hashes** (no MD5, SHA-1, SHA-256, or xxHash).
   - Checks file size first, then performs a **direct streaming binary (byte-by-byte) comparison** between the paired files.
   - **Early-exit optimization:** Aborts comparison immediately on the **first differing byte**, avoiding full-file reads whenever two same-size files diverge early.
   - Works best for 1-to-1 pairs or small same-size buckets, and avoids hashing overhead entirely when no digest is needed.
2. **Trade-off for N-way library deduplication:**
   - Across thousands of arbitrary files with the same size, direct pairwise byte comparison is $O(N^2)$, whereas bucketing by partial + full SHA-256 reduces work to $O(N)$.
3. **Design Integration (Configurable Setting, Default = Byte-by-Byte):**
   - Expose `ExactCompareStrategy` in `ExactDupOptions` (and persistable client settings):
     - **`DirectByteByByte` (Default):** Stage 1 size/hardlink bucketing -> direct streaming `compareBytes()` equivalence-class partitioning with immediate early exit on first differing byte (zero hashing unless `GroupHashPolicy::Compute` is requested for confirmed duplicates).
     - **`HashThenByteVerify`:** 4-stage funnel (`Size -> 4 KiB Head/Tail Hash -> Full Streaming SHA-256 -> Streaming Byte-by-Byte Verify`) — $O(N)$ scaling for huge same-size buckets with 100% mathematical byte verification.
     - **`HashOnly`:** 3-stage funnel (`Size -> 4 KiB Head/Tail Hash -> Full Streaming SHA-256`) — fastest when SHA-256 equality suffices.

---

## 3. Architecture & Strategy Pipelines

### ASCII Diagram: Configurable Exact Deduplication Engine

```text
+-------------------------------------------------------------------------------+
|               EXACT BYTE-BY-BYTE DEDUPLICATION (libs/FileCore)                |
|                                                                               |
|  ExactDupInput[] (or ExactDuplicateFinder::fromScanResults(ScanRootResult[])) |
|        |                                                                      |
|        v                                                                      |
|  [Stage 1: Size Bucketing & Hardlink Filter — 0 Disk I/O]                     |
|   • Skip directories & duplicate fullPaths                                    |
|   • EmptyFilePolicy: SkipEmpty vs GroupEmpty                                  |
|   • Filter size < minFileBytes                                                |
|   • HardlinkPolicy::SkipSameInode -> collapse same (deviceId, fileId)         |
|   • Drop size buckets with < 2 files                                          |
|        |                                                                      |
|        +-----------------------------------------+                            |
|        |                                         |                            |
|        v (Default: DirectByteByByte)             v (HashThenByteVerify /      |
|  [FreeFileSync-Style Direct Byte Stream]            HashOnly)                 |
|   • Streaming 64 KiB readRange + memcmp         [Stage 2: Partial 4 KiB       |
|   • Early exit on FIRST differing byte            Head + Tail SHA-256]        |
|   • Partition bucket into exact byte             | (parallel TaskScheduler)   |
|     equivalence classes                          v                            |
|   • Zero hashing by default; optional           [Stage 3: Full Streaming      |
|     GroupHashPolicy::Compute on confirmed         SHA-256 (64 KiB chunks)]    |
|     duplicate groups                             |                            |
|        |                                         v (if HashThenByteVerify)    |
|        |                                        [Stage 4: Streaming 64 KiB    |
|        |                                          memcmp Byte Verification]   |
|        +--------------------+--------------------+                            |
|                             v                                                 |
|  ExactDupReport (groups sorted by wastedBytes desc, skipped faults, metrics)  |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Strategy & Fault Decision Flow

```mermaid
flowchart TD
    IN["ExactDupInput[]"] --> S1["Stage 1: Size Bucket + Hardlink Dedup"]
    S1 --> Z{"Size == 0?"}
    Z -->|SkipEmpty| DROP["Drop"]
    Z -->|GroupEmpty & count >= 2| G0["Emit Verified 0-Byte Group"]
    S1 --> B1{"Bucket size >= 2?"}
    B1 -->|No| DROP
    B1 -->|Yes| STRAT{"ExactCompareStrategy"}

    STRAT -->|DirectByteByByte Default| D1["Streaming 64 KiB compareBytes (Early Exit)"]
    D1 -->|I/O Fault| SKIP["Record in report.skipped"]
    D1 -->|Class >= 2| D2{"GroupHashPolicy == Compute?"}
    D2 -->|Yes| D3["Compute SHA-256 for Representative"]
    D2 -->|No| OUT_B["Emit ExactDupGroup (byteVerified=true)"]
    D3 --> OUT_B

    STRAT -->|HashThenByteVerify / HashOnly| SM{"size <= 2 * partialSlice?"}
    SM -->|Yes| S3["Stage 3: Streaming Full SHA-256"]
    SM -->|No| S2["Stage 2: Partial Head+Tail SHA-256"]
    S2 -->|I/O Fault| SKIP
    S2 -->|Bucket >= 2| S3
    S2 -->|Singleton| DROP
    S3 -->|I/O Fault| SKIP
    S3 -->|Singleton| DROP
    S3 -->|Bucket >= 2| VM{"Strategy == HashThenByteVerify?"}
    VM -->|No HashOnly| OUT_H["Emit ExactDupGroup (byteVerified=false)"]
    VM -->|Yes| S4["Stage 4: Streaming 64 KiB memcmp Partition"]
    S4 -->|Class >= 2| OUT_B
    S4 -->|Singleton| DROP
```

---

## 4. Public API & Settings Design (`libs/FileCore/ExactDuplicateFinder.{h,cpp}`)

All function names strictly `< 30` chars, enums instead of booleans, explicit `<cstdint>`/`<cstddef>`, `[[nodiscard]]`, full Doxygen:

- **Enums (Settings):**
  - `enum class ExactCompareStrategy : std::uint8_t { DirectByteByByte = 0U, HashThenByteVerify, HashOnly };`
  - `enum class GroupHashPolicy : std::uint8_t { Skip = 0U, Compute };` *(applies in `DirectByteByByte` mode)*
  - `enum class EmptyFilePolicy : std::uint8_t { SkipEmpty = 0U, GroupEmpty };`
  - `enum class HardlinkPolicy : std::uint8_t { SkipSameInode = 0U, IncludeSameInode };`
  - `enum class DupStage : std::uint8_t { SizeBucketing = 0U, PartialHash, FullHash, ByteVerify, Done };`
- **Configuration (`ExactDupOptions`):**
  - `ExactCompareStrategy strategy{ExactCompareStrategy::DirectByteByByte};` **(Default: Byte-by-Byte)**
  - `GroupHashPolicy groupHash{GroupHashPolicy::Skip};`
  - `EmptyFilePolicy emptyPolicy{EmptyFilePolicy::SkipEmpty};`
  - `HardlinkPolicy hardlinkPolicy{HardlinkPolicy::SkipSameInode};`
  - `std::uint64_t minFileBytes{1U};`
  - `std::size_t partialSliceBytes{4096U};` (clamped `[64U, 1 MiB]`)
  - `std::size_t streamChunkBytes{65536U};` (clamped `[4 KiB, 4 MiB]`)
  - `std::uint32_t parallelOps{1U};` (clamped via `ScanSettings::clampParallelOps`)
- **Settings Persistence & Name Helpers:**
  - `[[nodiscard]] std::string_view compareStrategyName(ExactCompareStrategy strategy) noexcept;` (`"byte"`, `"hash-verify"`, `"hash"`)
  - `[[nodiscard]] bool parseCompareStrategy(std::string_view text, ExactCompareStrategy& outStrategy) noexcept;`
  - Integrate `exactCompareStrategy` (default `DirectByteByByte`) into `ScanSettings` (`load`/`save` key `exact_compare_strategy=byte|hash-verify|hash`, preserving backward compatibility when absent in existing config files!).
- **Records:**
  - `ExactDupInput { std::string rootDir{}; RelativePath relativePath; FileStat stat{}; }`
  - `ExactDupItem { std::string rootDir{}; RelativePath relativePath; std::string fullPath{}; FileStat stat{}; }`
  - `ExactDupGroup { FileSize fileSize{}; std::optional<ContentHash> sha256{}; bool byteVerified{false}; std::vector<ExactDupItem> items{}; [[nodiscard]] std::uint64_t wastedBytes() const noexcept; }`
  - `ExactDupSkip { std::string fullPath{}; FileError error{FileError::IoError}; }`
  - `ExactDupProgress { DupStage stage{}; std::uint64_t completed{0U}; std::uint64_t total{0U}; std::uint64_t bytesRead{0U}; }`
  - `ExactDupReport { std::vector<ExactDupGroup> groups{}; std::vector<ExactDupSkip> skipped{}; std::uint64_t filesScanned{0U}; std::uint64_t filesHashedPartial{0U}; std::uint64_t filesHashedFull{0U}; std::uint64_t filesByteVerified{0U}; std::uint64_t hardlinksSkipped{0U}; std::uint64_t totalWastedBytes{0U}; }`
- **Entry Points (`class ExactDuplicateFinder final`):**
  - `[[nodiscard]] static std::vector<ExactDupInput> fromScanResults(const std::vector<ScanRootResult>& results);`
  - `[[nodiscard]] static FileError compareBytes(const IFileSystem& fs, std::string_view pathA, std::string_view pathB, std::size_t chunkBytes, const CancelToken& cancel, bool& outEqual);`
  - `[[nodiscard]] static FileError partitionByBytes(const IFileSystem& fs, const std::vector<ExactDupItem>& candidates, std::size_t chunkBytes, const CancelToken& cancel, std::vector<std::vector<ExactDupItem>>& outClasses, std::vector<ExactDupSkip>& outSkipped);`
  - `[[nodiscard]] static FileError find(const IFileSystem& fs, const std::vector<ExactDupInput>& inputs, const ExactDupOptions& options, const CancelToken& cancel, ExactDupReport& outReport, ExactDupProgressFn progressFn = {});`

---

## 5. CMake & Test Matrix

### CMake Updates
- `libs/FileCore/CMakeLists.txt`: Add `ExactDuplicateFinder.h`, `ExactDuplicateFinder.cpp`.
- `tests/FileCoreTests/CMakeLists.txt`: Add `TestExactDuplicateFinder.cpp`.
- `libs/FileCore/ScanSettings.{h,cpp}`: Add `exactCompareStrategy` setting (default `DirectByteByByte`) with atomic `save`/`load` round-trip.

### Test Cases (`tests/FileCoreTests/TestExactDuplicateFinder.cpp` & `TestScanSettings.cpp`)

| Test Case | Coverage Focus (MC/DC, Boundaries, Faults, Concurrency) |
| :--- | :--- |
| `DirectByteByByteDefaultSkipsHashingAndEarlyExits` | Default options (`ExactCompareStrategy::DirectByteByByte`, `GroupHashPolicy::Skip`): verifies `filesHashedPartial == 0`, `filesHashedFull == 0`, `byteVerified == true`, `sha256 == std::nullopt`, early-exit on differing first chunk, and `GroupHashPolicy::Compute` populates `sha256` on confirmed groups. |
| `HashStrategiesPruneSizePartialAndFullHash` | Tests both `HashThenByteVerify` (`byteVerified == true`) and `HashOnly` (`byteVerified == false`): unique sizes (0 hashes), same size + diff head/tail (pruned at Stage 2), same head+tail + diff middle byte (pruned at Stage 3), exact multi-chunk duplicates. |
| `HandlesEmptyFilesHardlinksAndMinSize` | MC/DC across `EmptyFilePolicy` (`SkipEmpty` vs `GroupEmpty`), `HardlinkPolicy` (`SkipSameInode` vs `IncludeSameInode` via `MockFileSystem::createHardlink`), `minFileBytes` threshold, duplicate input paths, and directories skipped. |
| `CompareBytesAndCollisionPartitionSplit` | Direct `compareBytes()` tests (equal multi-chunk, differing first/middle/last byte, differing sizes, missing file, canceled); `partitionByBytes()` with 3 same-size files (2 identical + 1 differing mid-file) proving exact equivalence-class splitting. |
| `IsolatesMidStreamIoFaultsAndCancellation` | Injects `MockFileSystem::setReadRangeFault` in `DirectByteByByte` and `HashThenByteVerify` modes -> verifies fault recorded in `report.skipped` while healthy duplicates still succeed; verifies cancellation returns `FileError::IoError`. |
| `ParallelMultiRootMatchesSingleThreadOrder` | Runs `fromScanResults()` across 2 roots with `parallelOps = 4` vs `parallelOps = 1` across strategies -> verifies deterministic group & item ordering and TSan/ASan cleanliness. |
| `ScanSettingsPersistsExactCompareStrategy` | Round-trips `exact_compare_strategy` (`byte`, `hash-verify`, `hash`) in `TestScanSettings.cpp` and verifies missing/unknown values default safely to `DirectByteByByte`. |

---

## 6. Verifiable Execution Steps (`Step -> verify: [check]`)

| Substep | Action | Verification Check |
| :--- | :--- | :--- |
| **2.1** | Create `libs/FileCore/ExactDuplicateFinder.{h,cpp}`, add `ExactCompareStrategy` setting to `ScanSettings.{h,cpp}`, and register in `libs/FileCore/CMakeLists.txt`. | `FileCore` compiles with zero warnings under `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror` and zero Qt. |
| **2.2** | Create `tests/FileCoreTests/TestExactDuplicateFinder.cpp`, add strategy persistence test in `TestScanSettings.cpp`, and register in `tests/FileCoreTests/CMakeLists.txt`. | All new test suites pass across all 3 strategies (`DirectByteByByte`, `HashThenByteVerify`, `HashOnly`). |
| **2.3** | Run full Core CTest (`build`), Qt6 CTest (`build-qt`), Clang ASan on `TestFileCore`, and static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`). | 100% green across Core, Qt6, sanitizers, and static compliance scripts. |
