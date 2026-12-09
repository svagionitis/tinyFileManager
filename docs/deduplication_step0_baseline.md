# Step 0: Baseline Verification & Blast-Radius Audit Plan

> Parent plan: [deduplication_plan.md](deduplication_plan.md) (Step 0 — Baseline)

## 1. Objective

Establish a verified green build, test, and static-compliance baseline and lock in the exact blast radius of every shared seam touched by Steps 1–6 before editing any production or test file.

---

## 2. Blast-Radius Audit Map (Pre-Edit)

### Seam 1: `IFileSystem` & `FileStat` (`libs/FileCore/IFileSystem.h`, `libs/FileCore/FileTypes.h`)
- **Subclasses (2):**
  - `libs/FileCore/LocalFileSystem.{h,cpp}`
  - `tests/TestSupport/MockFileSystem.{h,cpp}`
- **Direct Consumers (11 modules):**
  - `libs/FileCore`: `ContentHasher`, `FileScanner`, `RenamerEngine`, `ScanSettings`
  - `libs/MediaCore`: `BuiltinMediaProbe`, `DataSourceRegistry`, `MediaLibraryIndexer`, `MediaScanSettings`
  - `libs/SyncCore`: `LocalFolderSyncChannel`, `SyncEngine`, `SyncStateDb`
  - `libs/FileManagerQt`: `FileManagerController`
  - `apps/cli`: `CliApp`
- **Compatibility Invariants to Preserve:**
  - `IFileSystem::readRange()` **must** have a default virtual implementation delegating to `readBytes()` so `MockFileSystem` and any external mocks stay source-compatible.
  - `FileStat` additions (`deviceId{0U}`, `fileId{0U}`) **must** be appended at the end with default member initializers so existing aggregate initializers (e.g., `tests/FileManagerQtTests/TestFileManagerQt.cpp:218,221`: `FileStat{2048U, 1700000000000, false}`) compile cleanly with `-Werror`.

### Seam 2: `ContentHasher` (`libs/FileCore/ContentHasher.{h,cpp}`)
- **Callers:** `FileScanner` (`FileContent` compare), `SyncEngine`, `LocalFolderSyncChannel`, `CliApp`, `TestContentHasher.cpp`, `TestSync*.cpp`.
- **Compatibility Invariants to Preserve:**
  - `update()` and `finalize()` remain `noexcept` with **zero heap allocations** (CERT ERR55-CPP).
  - `hashFile()` signature and error semantics (`FileError::Ok`, `FileError::NotFound`, `FileError::IoError` on cancel) remain unchanged when upgraded from `readBytes()` to chunked `readRange()`.

### Seam 3: `ICatalogStore` & `SqliteCatalogStore` (`libs/MediaCore/`)
- **Subclasses (2):**
  - `libs/MediaCore/SqliteCatalogStore.{h,cpp}` (currently `kCurrentSchemaVersion = 2U`)
  - `libs/MediaCore/MemoryCatalogStore.{h,cpp}`
- **Test Targets:** `tests/MediaCoreTests/TestCatalogStore.cpp`.
- **Compatibility Invariants to Preserve:**
  - Any new fingerprint cache methods on `ICatalogStore` must be implemented in both `SqliteCatalogStore` and `MemoryCatalogStore`.
  - Migration `v2 -> v3` must be idempotent (`CREATE TABLE IF NOT EXISTS file_fingerprints ...`) and preserve all existing v1/v2 tables and FTS5 triggers.

---

## 3. Verifiable Execution Steps (`Step -> verify: [check]`)

| Substep | Action | Command / Check | Pass Criterion |
| :--- | :--- | :--- | :--- |
| **0.1 Clean Baseline Build & Full CTest (Core)** | Configure and build with `-DWARNINGS_AS_ERRORS=ON -DENABLE_HARDENING=ON -DTFM_BUILD_TESTS=ON` and run full CTest suite. | `./scripts/build.sh` | Exit code `0`; 100% of CTest targets pass; zero compiler warnings. |
| **0.2 Qt6 Build & CTest Check (if Qt6 installed)** | Check if Qt6 is available in the environment and, if present, run baseline with `-DTFM_ENABLE_QT=ON` to cover `TestFileManagerQt` (which aggregate-initializes `FileStat`). | `TFM_ENABLE_QT=ON BUILD_DIR=build-qt ./scripts/build.sh` | Exit code `0` and `TestFileManagerQt` passes, or record Qt6 absent. |
| **0.3 Static Compliance Baseline** | Run repository verification scripts to confirm clean pre-edit state. | `python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict`<br>`python3 scripts/verify_function_lengths.py libs tests`<br>`python3 scripts/verify_type_conversions.py libs tests` | All scripts exit `0` with 0 errors. |
| **0.4 Sanitizer & Decoder Environment Probe** | Check availability of `clang-tidy`, ASan/UBSan/TSan, `ffmpeg`, and `gst-launch-1.0` on the host so Step 4 & Step 7 test expectations are known upfront. | `which ffmpeg gst-launch-1.0 clang-tidy` | Record installed tool versions (informational; missing decoders do not fail baseline). |
| **0.5 Baseline Sign-Off Record** | Capture exact test count, passing targets, and environment capabilities before beginning Step 1. | Summary report | Ready to proceed to Step 1 (`IFileSystem::readRange` & `FileStat`). |

---

## 4. Non-Goals for Step 0

- Zero edits to production code, CMake files, or existing tests.
- No new source files added to `libs/`, `apps/`, or `tests/`.
