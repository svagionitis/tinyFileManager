# Implementation Plan: Win32 Custom DACL Tightening (`LocalFileSystem::setPrivateMode`) (*Implemented*)

> Parent roadmap: [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md) (Section 2.8) | Related: [scraper_security_hardening_plan.md](scraper_security_hardening_plan.md)

Detailed plan for replacing the no-op Windows branch in [LocalFileSystem.cpp](../libs/FileCore/LocalFileSystem.cpp) (`setPrivateMode()`) with an explicit, protected NTFS **Discretionary Access Control List (DACL)** granting access solely to the **current process user SID** and **`NT AUTHORITY\SYSTEM`** (and optionally local `BUILTIN\Administrators` — explicit decision below).

This brings Windows file-permission parity with POSIX `chmod 0600` for plaintext secret fallbacks (`ScraperConfigStore`), `trakt_auth.json`, and `http_cache.sqlite` even when stored in shared or non-profile directories.

---

## 1. Current State & Exact Gap

| Component | Current State | Gap |
| :--- | :--- | :--- |
| [LocalFileSystem.cpp](../libs/FileCore/LocalFileSystem.cpp) (`L1005-L1019`) | On POSIX: calls `chmod(path, S_IRUSR \| S_IWUSR)` (`0600`). On Win32: returns `FileError::Ok` as a no-op. | Files saved in shared directories inherit permissive parent ACLs (`Users` / `Everyone` read access). |
| [libs/FileCore/CMakeLists.txt](../libs/FileCore/CMakeLists.txt) | Does not explicitly link `advapi32` on `WIN32`. | Required for `OpenProcessToken`, `GetTokenInformation`, `SetEntriesInAclW`, `SetNamedSecurityInfoW`. |

---

## 2. Target Security Model

### ASCII Diagram: Protected NTFS DACL Replacement

```
+-------------------------------------------------------------------------------+
|               LocalFileSystem::setPrivateMode(path)  [WIN32]                  |
|                                                                               |
|  1. Validate path (hasValidRawPath -> FileError::InvalidPath)                 |
|  2. Open current process token (TOKEN_QUERY, RAII HandleGuard)                |
|  3. Query TokenUser SID (GetTokenInformation -> std::vector<std::uint8_t>)    |
|  4. Create well-known SYSTEM SID (SECURITY_LOCAL_SYSTEM_RID, LocalFree RAII)  |
|  5. Build EXPLICIT_ACCESSW[2]:                                                |
|       • [0] Current user SID : GENERIC_ALL (NO_INHERITANCE)                   |
|       • [1] SYSTEM SID       : GENERIC_ALL (NO_INHERITANCE)                   |
|  6. Build new ACL via SetEntriesInAclW(2, ea, nullptr, &newDacl)              |
|  7. Apply via SetNamedSecurityInfoW(                                          |
|       widePath, SE_FILE_OBJECT,                                               |
|       DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,        |
|       nullptr, nullptr, newDacl, nullptr)                                     |
|     -> Breaks ACE inheritance so parent "Users:RX" ACEs do NOT leak through!  |
|  8. RAII cleanup (LocalFree for newDacl/systemSid, CloseHandle for token)     |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Error Mapping & Fallback Flow

```mermaid
flowchart TD
    IN["setPrivateMode(path)"] --> VAL{"hasValidRawPath(path)?"}
    VAL -->|No| INV["Return FileError::InvalidPath"]
    VAL -->|Yes| OS{"Platform?"}
    OS -->|POSIX| CHMOD["chmod(path, 0600)<br/>mapErrno(errno)"]
    OS -->|Win32| TOK["OpenProcessToken(TOKEN_QUERY)<br/>+ GetTokenInformation(TokenUser)"]
    TOK -->|Fail| MAP["mapWin32Error(err)"]
    TOK -->|Ok| ACL["Build EXPLICIT_ACCESSW[2]<br/>(CurrentUser + SYSTEM)<br/>SetEntriesInAclW()"]
    ACL -->|Fail| MAP
    ACL -->|Ok| APPLY["SetNamedSecurityInfoW(<br/>DACL | PROTECTED_DACL)"]
    APPLY -->|ERROR_SUCCESS| OK["Return FileError::Ok"]
    APPLY -->|FILE_NOT_FOUND /<br/>PATH_NOT_FOUND| NF["Return FileError::NotFound"]
    APPLY -->|ACCESS_DENIED| AD["Return FileError::PermissionDenied"]
    APPLY -->|Other| MAP
```

---

## 3. Design Decisions & Edge Cases

1. **No `BUILTIN\Administrators` ACE?**
   - Restricting strictly to `CurrentUser` + `NT AUTHORITY\SYSTEM` matches POSIX `0600` intent (`root` + owner). Administrators can still take ownership if needed for recovery, while avoiding granting passive read access to every admin account.
2. **FAT32 / exFAT / SMB volumes without NTFS ACL support:**
   - `SetNamedSecurityInfoW()` may return `ERROR_INVALID_FUNCTION` or `ERROR_NOT_SUPPORTED` on non-NTFS volumes.
   - **Decision:** Return `FileError::IoError` (or document explicitly) so security-critical callers (`ScraperConfigStore`) know the file is **not** ACL-protected rather than silently assuming privacy.
3. **Symlink / reparse point check:**
   - `SetNamedSecurityInfoW` follows links by default. On Win32, verify attributes or note that callers (`ScraperConfigStore`, `TraktAuthStore`) always pass newly written regular file paths.
4. **RAII & zero raw `new`/`delete`:**
   - `LocalFreeDeleter` for `PACL` (returned by `SetEntriesInAclW`) and `PSID` (allocated by `AllocateAndInitializeSid` -> `FreeSid`).
   - `WinHandleGuard` for `HANDLE` (returned by `OpenProcessToken`).
   - `std::vector<std::uint8_t>` for `TOKEN_USER` buffer (never fixed stack size assumptions).
5. **Wide-path support:**
   - Use existing `toFsPath(path)` (`std::filesystem::path` -> `.wstring()`) so UTF-8 / non-ASCII Windows paths and long paths work identically to other `LocalFileSystem` methods.
6. **CMake linkage:**
   - Add `target_link_libraries(FileCore PRIVATE advapi32)` inside `if(WIN32)` in [libs/FileCore/CMakeLists.txt](../libs/FileCore/CMakeLists.txt).

---

## 4. Verifiable Implementation Steps

Each step follows `Step -> verify: [check]`:

1. **Update `libs/FileCore/CMakeLists.txt`:**
   - Link `PRIVATE advapi32` on `WIN32`.
   - Verify: Windows CMake configure/link resolves `SetNamedSecurityInfoW`, `SetEntriesInAclW`, `OpenProcessToken`.
2. **Implement Win32 `setPrivateMode()` in [LocalFileSystem.cpp](../libs/FileCore/LocalFileSystem.cpp):**
   - Guard under `#if defined(_WIN32)` with `<aclapi.h>` / `<sddl.h>` (after `<windows.h>`).
   - Use RAII deleters (`CloseHandle`, `FreeSid`, `LocalFree`), `PROTECTED_DACL_SECURITY_INFORMATION`, and explicit `mapWin32Error()`.
   - Verify: compiles cleanly under MSVC `/W4 /WX` and leaves Linux/POSIX behavior unchanged.
3. **Add Win32 DACL verification test (`tests/FileCoreTests/`):**
   - Under `#if defined(_WIN32)`: create temp file, call `setPrivateMode()`, read back DACL via `GetNamedSecurityInfoW()`, assert `SE_DACL_PROTECTED` control bit is set, assert ACE count == `2`, and assert ACEs match current user SID and `SYSTEM` SID only.
   - Verify missing file returns `FileError::NotFound`, empty/`..` returns `FileError::InvalidPath`, and POSIX tests still pass on Linux.
4. **Full compliance & regression gate:**
   - Verify: full `ctest --test-dir build --output-on-failure`, `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.

---

## 5. Edge-Case & Security Test Matrix

| Platform | Case | Expected Result |
| :--- | :--- | :--- |
| **Win32** | Regular NTFS file in shared temp dir | `FileError::Ok`; `SE_DACL_PROTECTED` set; ACEs contain only `CurrentUser` + `SYSTEM` |
| **Win32** | Parent directory has inherited `Users:RX` ACE | Inherited ACE removed from target file DACL |
| **Win32** | UTF-8 path with non-ASCII chars | Succeeds cleanly via `toFsPath(path).wstring()` |
| **Win32** | Missing file | Returns `FileError::NotFound` |
| **Win32** | Empty or `..` traversal path | Returns `FileError::InvalidPath` |
| **POSIX** | Regular file | Unchanged `chmod 0600` behavior (`ScraperSecurityTest.LocalFileSystemSetsPosix0600Mode`) |

---

## 6. Out of Scope / Deferred

- **Directory-level recursive ACL rewriting:** `setPrivateMode()` targets individual sensitive files only.
- **SACL / auditing policy changes:** Requires `SeSecurityPrivilege`; out of scope.
- **Cross-volume FAT32/exFAT ACL emulation:** Not supported by the filesystem.
