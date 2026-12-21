# Implementation Plan: Win32 Write-Through `renameFile()`

> Related docs: [power_cut_file_protection_audit.md](power_cut_file_protection_audit.md) | [power_cut_file_protection_plan.md](power_cut_file_protection_plan.md)

## 1. Problem Statement

Gap **2.3** in [power_cut_file_protection_audit.md](power_cut_file_protection_audit.md) identifies that [LocalFileSystem::renameFile()](../libs/FileCore/LocalFileSystem.cpp#L866-L900) calls `std::filesystem::rename(src, dst, ec)` on Windows instead of `MoveFileExW(..., MOVEFILE_WRITE_THROUGH)`.

- MSVC's `std::filesystem::rename()` calls `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING)` **without** `MOVEFILE_WRITE_THROUGH`.
- On Windows (NTFS/ReFS), without `MOVEFILE_WRITE_THROUGH`, the OS may return before the directory metadata update is flushed to stable storage.
- Every caller that promotes or renames files through `IFileSystem::renameFile()` — `StreamingCopier`, `SyncEngine`, `LocalFolderSyncChannel`, `RenamerEngine`, and `RenameJournalStore::recover()` — therefore bypasses write-through durability on Windows.

---

## 2. Target Architecture

### ASCII Diagram: Platform-Specific `LocalFileSystem::renameFile()` Flow

```
+-------------------------------------------------------------------------------+
|               LocalFileSystem::renameFile(fromPath, toPath)                   |
|                                                                               |
|  1. Validate raw paths (reject empty / NUL) -> FileError::InvalidPath         |
|  2. Verify source exists (fs::exists)       -> FileError::NotFound            |
|                                                                               |
|  [Windows (_WIN32)]                        [POSIX (!defined(_WIN32))]         |
|   • Check fs::is_directory(src)             • std::filesystem::rename()       |
|   • File:  MOVEFILE_REPLACE_EXISTING |      • syncDir(dstParent)              |
|            MOVEFILE_WRITE_THROUGH           • if srcParent != dstParent:      |
|   • Dir:   MOVEFILE_WRITE_THROUGH               syncDir(srcParent)            |
|            (no REPLACE_EXISTING per Win32)                                    |
|   • Failure: mapWin32Error(GetLastError())                                    |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Win32 `renameFile()` Decision Flow

```mermaid
flowchart TD
    START["renameFile(fromPath, toPath)"] --> VALID{"Valid paths?"}
    VALID -->|No| INV["Return InvalidPath"]
    VALID -->|Yes| EXISTS{"Source exists?"}
    EXISTS -->|No| NF["Return NotFound"]
    EXISTS -->|Yes| PLAT{"Platform"}

    PLAT -->|POSIX| PREN["fs::rename + syncDir(dstParent) + syncDir(srcParent)"]
    PLAT -->|Win32| ISDIR{"Source is directory?"}

    ISDIR -->|No| WFILE["MoveFileExW(src, dst, REPLACE_EXISTING | WRITE_THROUGH)"]
    ISDIR -->|Yes| WDIR["MoveFileExW(src, dst, WRITE_THROUGH)"]

    WFILE --> WOK{"ok != 0?"}
    WDIR --> WOK
    WOK -->|Yes| OK["Return Ok"]
    WOK -->|No| WERR["Return mapWin32Error(GetLastError())"]
```

---

## 3. Detailed Component Design

### 3.1 `LocalFileSystem::renameFile()` (`libs/FileCore/LocalFileSystem.cpp`)

1. **Path validation & existence check (unchanged):**
   - Reject empty or NUL-containing `fromPath` / `toPath` with `FileError::InvalidPath`.
   - Convert via `toFsPath()` (UTF-8 -> `std::filesystem::path`).
   - Verify `fs::exists(src, ec)` -> return `FileError::NotFound` if missing.
2. **Win32 branch (`#if defined(_WIN32)`):**
   - Determine `const bool srcIsDir{fs::is_directory(src, ec) && !ec};`.
   - Build flags explicitly:
     ```cpp
     const DWORD flags{srcIsDir
                           ? static_cast<DWORD>(MOVEFILE_WRITE_THROUGH)
                           : static_cast<DWORD>(MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)};
     ```
     - **Why omit `MOVEFILE_REPLACE_EXISTING` for directories:** Win32 `MoveFileExW` forbids `MOVEFILE_REPLACE_EXISTING` when moving a directory over an existing directory (and returns `ERROR_ACCESS_DENIED`). Omitting it preserves expected `AlreadyExists` semantics for directory collisions while retaining `MOVEFILE_WRITE_THROUGH`.
   - Call `::MoveFileExW(src.c_str(), dst.c_str(), flags)`.
   - If `ok == 0`, return `mapWin32Error(::GetLastError())`.
3. **Win32 error mapping (`mapWin32Error` in `libs/FileCore/LocalFileSystem.cpp`):**
   - Keep existing mappings (`ERROR_FILE_NOT_FOUND` / `ERROR_PATH_NOT_FOUND` -> `NotFound`, `ERROR_ACCESS_DENIED` -> `PermissionDenied`, `ERROR_FILE_EXISTS` / `ERROR_ALREADY_EXISTS` -> `AlreadyExists`).
   - Add `ERROR_INVALID_NAME` / `ERROR_BAD_PATHNAME` -> `FileError::InvalidPath` so malformed Windows paths map deterministically instead of generic `IoError`.
4. **POSIX branch (`#else`):**
   - Preserve existing `fs::rename(src, dst, ec)` + `syncDir(dstParent)` + cross-directory `syncDir(srcParent)` unchanged.
5. **Consistency with `atomicReplace()`:**
   - Update `atomicReplace()` on `_WIN32` to return `mapWin32Error(::GetLastError())` instead of hardcoded `FileError::IoError` (non-breaking improvement for diagnostic accuracy).

---

## 4. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Update `mapWin32Error()`, `atomicReplace()`, and `LocalFileSystem::renameFile()` in [LocalFileSystem.cpp](../libs/FileCore/LocalFileSystem.cpp) | `TestFileCore` compiles with 0 warnings under `/W4` / `-Werror` |
| **2** | Add edge-case integration tests in [TestLocalFileSystem.cpp](../tests/FileCoreTests/TestLocalFileSystem.cpp) | All new and existing `TestLocalFileSystem` & `TestPowerCutProtection` tests pass |
| **3** | Run full CTest regression suite, static compliance scripts, and mark Section 2.3 *Resolved* in [power_cut_file_protection_audit.md](power_cut_file_protection_audit.md) | Full CTest + `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict` pass |

---

## 5. Edge-Case & Fault-Injection Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `tests/FileCoreTests/TestLocalFileSystem.cpp` (`RenameFileWriteThroughOverwriteCrossDirAndErrors`) | 1. **Overwrite Existing Destination:** `renameFile(src, dst)` atomically replaces an existing `dst` file and preserves `src` payload bytes.<br>2. **Cross-Directory Move:** `renameFile(dirA/file, dirB/file)` moves across sibling directories cleanly.<br>3. **UTF-8 Non-ASCII Paths:** `renameFile` with accented UTF-8 filenames (`Amélie.mkv` -> `Café.mkv`) succeeds on Win32 `MoveFileExW` and POSIX.<br>4. **Directory Rename:** `renameFile(dirA, dirB)` renames a directory containing files without hitting Win32 `MOVEFILE_REPLACE_EXISTING` error.<br>5. **Error Boundaries:** missing source -> `FileError::NotFound`; missing destination parent directory -> `FileError::NotFound`; empty or NUL path -> `FileError::InvalidPath`. |
