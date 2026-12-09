# Step 1: `IFileSystem::readRange` & Hardlink `FileStat` — Implementation Plan

> Parent plan: [deduplication_plan.md](deduplication_plan.md) (Step 1) | Baseline: [deduplication_step0_baseline.md](deduplication_step0_baseline.md) (111/111 Core, 112/112 Qt6 green)

## 1. Objective

Enable constant-memory streaming reads and OS-level hardlink detection in `libs/FileCore` (strictly zero Qt) without breaking any existing `IFileSystem` or `FileStat` callers:

1. **Additive `IFileSystem::readRange()` seam:** Read arbitrary `[offset, offset + maxBytes)` slices with bounded RAM so Step 2 (`ExactDuplicateFinder`) and `ContentHasher::hashFile()` can hash and byte-compare multi-GB files in 64 KiB chunks.
2. **Additive `FileStat` hardlink identity (`deviceId`, `fileId`):** Expose OS volume/inode identity (`st_dev`/`st_ino` on POSIX, `dwVolumeSerialNumber`/`nFileIndex` on Win32) appended at the end of `FileStat` so existing aggregate initializers (`FileStat{size, mtime, isDir}`) remain valid.
3. **Streaming `ContentHasher::hashFile()`:** Replace full-file `readBytes()` with 64 KiB `readRange()` streaming while preserving exact error, cancellation, and zero-heap core (`update`/`finalize`) invariants.

---

## 2. Architecture & Data Flow

### ASCII Diagram: Constant-Memory Streaming Read & Hardlink Identity

```text
+-------------------------------------------------------------------------------+
|                 STEP 1: STREAMING RANGE READ & HARDLINK IDENTITY              |
|                                                                               |
|  [Caller: ContentHasher::hashFile / Future ExactDuplicateFinder]              |
|        |                                                                      |
|        | 1. stat(path) -> FileStat { sizeBytes, mtimeMs, isDirectory,         |
|        |                             deviceId, fileId }                       |
|        | 2. loop: readRange(path, offset, 64 KiB, chunkBuf)                   |
|        v                                                                      |
|  [IFileSystem Seam (libs/FileCore/IFileSystem.h)]                             |
|        • Default virtual readRange() slices readBytes() for legacy mocks      |
|        |                                                                      |
|        +----------------------------------+---------------------------------+ |
|        |                                  |                                 | |
|        v                                  v                                 v |
|  [LocalFileSystem: POSIX]      [LocalFileSystem: Win32]      [MockFileSystem] |
|  • stat: ::stat -> st_dev/ino  • stat: GetFileInfoByHandle   • auto fileId    |
|  • readRange: open(O_RDONLY|   • readRange: CreateFileW +    • createHardlink |
|    O_CLOEXEC) + pread loop       SetFilePointerEx + ReadFile • mid-stream     |
|    (handles EINTR/short read)    loop (WinHandleGuard RAII)    fault inject   |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: `readRange()` Control & Guard Flow

```mermaid
flowchart TD
    IN["readRange(path, offset, maxBytes, outBytes)"] --> G1{"hasValidRawPath(path)?"}
    G1 -->|No| E_INV["Return FileError::InvalidPath"]
    G1 -->|Yes| G2{"maxBytes <= maxReadBytes_?"}
    G2 -->|No| E_CAP["Return FileError::IoError"]
    G2 -->|Yes| ST["stat(path, st)"]
    ST -->|Error| E_ST["Propagate FileError"]
    ST -->|isDirectory| E_INV
    ST -->|Regular File| G3{"maxBytes == 0 || offset >= st.sizeBytes?"}
    G3 -->|Yes| OK_EOF["outBytes.clear(); Return FileError::Ok"]
    G3 -->|No| READ["Bounded pread / ReadFile loop for min(maxBytes, size - offset)"]
    READ -->|I/O Error| E_IO["outBytes.clear(); Return FileError::IoError"]
    READ -->|Done| OK["Return FileError::Ok (outBytes populated)"]
```

---

## 3. Detailed File-by-File Changes

### 3.1 `libs/FileCore/FileTypes.h`
- Append two fields at the end of `FileStat` (preserving aggregate initialization in `tests/FileManagerQtTests/TestFileManagerQt.cpp:218,221`):
  ```cpp
  std::uint64_t deviceId{0U};    ///< Volume/device identifier (0 if unavailable).
  std::uint64_t fileId{0U};      ///< OS inode or file index within device (0 if unavailable).
  ```
- Add `noexcept` helper methods on `FileStat` (function names `< 30` chars):
  - `[[nodiscard]] bool hasFileIdentity() const noexcept;` (`deviceId != 0U && fileId != 0U`)
  - `[[nodiscard]] bool sameFileIdentity(const FileStat& other) const noexcept;`

### 3.2 `libs/FileCore/IFileSystem.h`
- Add `#include <cstddef>` (strict IWYU for `std::size_t`).
- Add virtual `readRange()` with backward-compatible default implementation:
  ```cpp
  [[nodiscard]] virtual FileError readRange(std::string_view path,
                                            std::uint64_t offset,
                                            std::size_t maxBytes,
                                            std::vector<std::uint8_t>& outBytes) const;
  ```
- Default behavior: clears `outBytes`, validates path/non-directory via `stat()`, delegates to `readBytes()`, and slices `[offset, min(offset + maxBytes, full.size()))` (returning `FileError::Ok` with empty `outBytes` when `maxBytes == 0U` or `offset >= full.size()`).

### 3.3 `libs/FileCore/LocalFileSystem.{h,cpp}`
- **Header:** Declare `readRange()` override with `/// @copydoc IFileSystem::readRange`.
- **RAII Guard (POSIX):** Add `PosixFdGuard` closing `int fd` in destructor (`::close(fd)` when `fd >= 0`).
- **`stat()`:** Populate `outStat.deviceId` and `outStat.fileId`:
  - **POSIX:** `::stat(fpath.c_str(), &stBuf)` -> `static_cast<std::uint64_t>(stBuf.st_dev)` / `stBuf.st_ino`.
  - **Win32:** `CreateFileW` (with `FILE_FLAG_BACKUP_SEMANTICS`, `0U` access, `WinHandleGuard`) + `::GetFileInformationByHandle` -> `dwVolumeSerialNumber` and `(nFileIndexHigh << 32U) | nFileIndexLow`.
  - Also populate `deviceId`/`fileId` in POSIX `listDirFast()` where `::fstatat()` already fills `stBuf` at zero extra syscall cost.
- **`readRange()`:**
  - Guard `hasValidRawPath`, `maxBytes <= maxReadBytes_`, `stat` non-directory, and `maxBytes == 0U || offset >= st.sizeBytes`.
  - Compute `toRead = min(maxBytes, static_cast<std::size_t>(st.sizeBytes - offset))`.
  - **POSIX:** `::open(fpath.c_str(), O_RDONLY | O_CLOEXEC)` + `::pread()` loop handling `EINTR` and partial reads until `toRead` or EOF (`0`).
  - **Win32:** `::CreateFileW(..., GENERIC_READ, ...)` + `::SetFilePointerEx()` + `::ReadFile()` loop until `toRead` or EOF (`0`).

### 3.4 `libs/FileCore/ContentHasher.cpp`
- Upgrade `ContentHasher::hashFile()` to stream via `fs.readRange(path, offset, kChunkBytes, chunkBuf)` with `kChunkBytes = 64U * 1024U`:
  - Check `cancel.isCanceled()` before each chunk -> return `FileError::IoError`.
  - On first chunk, `readRange(path, 0U, kChunkBytes, chunkBuf)` handles empty files (`chunkBuf.empty()` -> valid empty SHA-256 `e3b0c44...`), missing files (`FileError::NotFound`), and directories (`FileError::InvalidPath`).
  - Feed `hasher.update(chunkBuf.data(), chunkBuf.size())` and advance `offset += static_cast<std::uint64_t>(chunkBuf.size())`.
  - Stop when `chunkBuf.size() < kChunkBytes` (EOF reached without an extra read call).
- Zero changes to `ContentHasher::update()` / `finalize()` (still `noexcept`, 0 heap).

### 3.5 `tests/TestSupport/MockFileSystem.{h,cpp}`
- Add `std::uint64_t deviceId{1U};` and `std::uint64_t fileId{0U};` to `FileNode`, assigned monotonically on `writeAtomic()`.
- Add `createHardlink(std::string_view existingPath, std::string_view linkPath)` creating a second path entry sharing the same `(deviceId, fileId)` and content.
- Add `setReadRangeFault(std::string_view path, std::uint64_t minOffset, FileError err)` for mid-stream I/O fault injection tests.
- Override `readRange()` directly (slicing in-memory `FileNode::data` without copying the full vector, respecting `setReadRangeFault`).

---

## 4. Test Matrix (MC/DC, Boundary & Fault Injection)

| Test Suite | Test Cases | Coverage Focus |
| :--- | :--- | :--- |
| `TestLocalFileSystem.cpp` | `ReadRangeSlicesOffsetsEofAndRejectsInvalidInputs` | Offset `0`, middle slice, tail slice, `offset == size` (empty Ok), `offset > size` (empty Ok), `maxBytes == 0` (empty Ok), `maxBytes > maxReadBytes` (`IoError`), directory (`InvalidPath`), missing (`NotFound`), NUL byte (`InvalidPath`). |
| `TestLocalFileSystem.cpp` | `StatPopulatesFileIdentityAndDetectsHardlinks` | Creates real OS hardlink (`std::filesystem::create_hard_link`), verifies `statA.hasFileIdentity()`, `statA.sameFileIdentity(statB) == true`, and distinct file returns `false`. |
| `TestContentHasher.cpp` | `HashFileStreamsMultiChunkAndHandlesEmptyFile` | 0-byte file (`e3b0c44...`), exact 64 KiB boundary (`65536` bytes), multi-chunk (`150000` bytes = 3 chunks) verified against single-shot `ContentHasher::update`. |
| `TestContentHasher.cpp` | `HashFilePropagatesMidStreamIoFaultAndCancel` | Injects `MockFileSystem::setReadRangeFault` at offset `65536` (2nd chunk) -> verifies `FileError::IoError` returned; verifies cancellation before and between chunks. |
| `TestContentHasher.cpp` | `UpdateAndFinalizePerformZeroHeapAllocations` | Existing `ZeroHeapGuard` regression lock unchanged. |

---

## 5. Verifiable Execution Steps (`Step -> verify: [check]`)

| Substep | Action | Verification Check |
| :--- | :--- | :--- |
| **1.1** | Update `FileTypes.h` (`FileStat` identity fields + helpers) and `IFileSystem.h` (`readRange` default method). | Compiles cleanly with zero warnings across Core & Qt6 (including `TestFileManagerQt` aggregate init). |
| **1.2** | Implement `LocalFileSystem::stat` identity (POSIX + Win32) and `LocalFileSystem::readRange` (POSIX `pread` + Win32 `ReadFile`). | `TestLocalFileSystem` passes all new `readRange` and real hardlink tests. |
| **1.3** | Update `MockFileSystem` (`readRange`, `deviceId`/`fileId`, `createHardlink`, `setReadRangeFault`) and upgrade `ContentHasher::hashFile()` to chunked `readRange` streaming. | `TestContentHasher` passes multi-chunk, empty-file, boundary, cancellation, and mid-stream fault-injection tests. |
| **1.4** | Run full Core CTest (`build`), Qt6 CTest (`build-qt`), ASan/UBSan (`scripts/ci_sanitize_runner.sh`), and all static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`). | 100% green across Core, Qt6, sanitizers, and static scripts with zero warnings. |
