# Implementation Plan: POSIX `createDirs()` Directory Sync

> Related docs: [power_cut_file_protection_audit.md](power_cut_file_protection_audit.md) | [power_cut_file_protection_plan.md](power_cut_file_protection_plan.md)

## 1. Problem Statement

Gap **2.4** in [power_cut_file_protection_audit.md](power_cut_file_protection_audit.md) identifies that [LocalFileSystem::createDirs()](../libs/FileCore/LocalFileSystem.cpp#L1010-L1018) calls `std::filesystem::create_directories()` without invoking `syncDir()` on POSIX filesystems.

- On POSIX filesystems (ext4, XFS, Btrfs), creating nested directories (`a/b/c`) writes new directory entries into the pre-existing parent directory and each newly created intermediate directory.
- Without `fsync()` on the pre-existing parent and each newly created directory, a power cut can discard the newly created directory chain even if files later written inside the leaf directory were `fsync()`ed via `writeAtomic()`.

---

## 2. Target Architecture

### ASCII Diagram: POSIX `LocalFileSystem::createDirs()` Sync Sequence

```
+-------------------------------------------------------------------------------+
|               LocalFileSystem::createDirs(path) — POSIX PATH                  |
|                                                                               |
|  Example: "/mnt/media" exists; call createDirs("/mnt/media/Movies/Dune/")     |
|                                                                               |
|  1. Validate raw path (non-empty, no NUL) -> FileError::InvalidPath           |
|  2. Normalize trailing slash -> target = "/mnt/media/Movies/Dune"             |
|  3. Walk upward (bounded <= 256 levels) while !fs::exists(cur):               |
|       createdDirs = [ "/mnt/media/Movies/Dune", "/mnt/media/Movies" ]         |
|       existingParent = "/mnt/media"                                           |
|  4. std::filesystem::create_directories(target, ec)                           |
|       • On error -> return mapErrorCode(ec)                                   |
|  5. If !createdDirs.empty():                                                  |
|       a. syncDir("/mnt/media")             (commits "Movies" entry)           |
|       b. syncDir("/mnt/media/Movies")      (commits "Dune" entry)             |
|       c. syncDir("/mnt/media/Movies/Dune") (commits leaf dir metadata)        |
|       • Propagate first non-Ok FileError (e.g. SyncFailed)                    |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: `createDirs()` Control Flow

```mermaid
flowchart TD
    START["createDirs(path)"] --> VALID{"Valid raw path?"}
    VALID -->|No| INV["Return InvalidPath"]
    VALID -->|Yes| PLAT{"Platform"}

    PLAT -->|Win32| WIN["fs::create_directories(target, ec) -> mapErrorCode(ec)"]
    PLAT -->|POSIX| WALK["Walk upward from normalized target<br/>while !fs::exists(cur) (cap 256)"]

    WALK --> MKDIR["fs::create_directories(target, ec)"]
    MKDIR --> MOK{"ec == 0?"}
    MOK -->|No| MERR["Return mapErrorCode(ec)"]
    MOK -->|Yes| ANY{"createdDirs non-empty?"}

    ANY -->|No| OK["Return Ok (no-op, 0 fsyncs)"]
    ANY -->|Yes| SYNCP["syncDir(existingParent or '.')"]
    SYNCP --> SYNCL["For each createdDir (shallowest -> deepest):<br/>syncDir(dir)"]
    SYNCL --> SOK{"All syncDir == Ok?"}
    SOK -->|Yes| OK
    SOK -->|No| SERR["Return sync error"]
```

---

## 3. Detailed Component Design

### 3.1 `LocalFileSystem::createDirs()` (`libs/FileCore/LocalFileSystem.cpp`)

1. **Path validation:**
   - Reject empty or NUL-containing `path` with `FileError::InvalidPath` (unchanged).
2. **Win32 branch (`#if defined(_WIN32)`):**
   - Preserve `fs::create_directories(toFsPath(path), ec)` -> `mapErrorCode(ec)` unchanged (NTFS metadata journaling handles directory persistence; `LocalFileSystem::syncDir()` on Win32 only verifies existence).
3. **POSIX branch (`#else`):**
   - Normalize trailing separators so `parent_path()` ascends cleanly:
     - Convert `fs::path target{toFsPath(path).lexically_normal()};`.
     - Strip any trailing empty filename component (e.g., `/a/b/` -> `/a/b`) while preserving root `/`.
   - Collect missing directory components iteratively (zero recursion, explicit bound `constexpr std::size_t kMaxDepth{256U};`):
     - Starting at `fs::path cur{target};`, while `!cur.empty() && (createdDirs.size() < kMaxDepth)`:
       - Check `fs::exists(cur, existEc)`. If it exists (or `existEc`), stop — `cur` is `existingParent`.
       - Push `cur` to `createdDirs`.
       - Compute `const fs::path parent{cur.parent_path()};`. If `parent == cur`, clear `cur` and break (reached root).
       - Set `cur = parent;`.
   - Call `(void)fs::create_directories(target, ec);`. If `ec`, return `mapErrorCode(ec)`.
   - If `!createdDirs.empty()`:
     - Sync `existingParent` (or `"."` if `existingParent.empty()`, covering relative paths like `"sub/dir"`).
     - Iterate `createdDirs` in reverse (shallowest newly created directory to deepest leaf) and call `syncDir(dir.u8string())`, returning immediately on any non-`Ok` error.
   - Note: `syncDir()` already treats `EINVAL` / `EROFS` on virtual/network filesystems as `FileError::Ok`, so `tmpfs` or read-only-parent bind mounts will not spuriously fail.

---

## 4. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Implement POSIX directory-chain collection and `syncDir()` loop in [LocalFileSystem.cpp](../libs/FileCore/LocalFileSystem.cpp) | `TestFileCore` compiles cleanly with 0 warnings under `/W4` / `-Werror` |
| **2** | Add edge-case unit tests in [TestLocalFileSystem.cpp](../tests/FileCoreTests/TestLocalFileSystem.cpp) | `TestLocalFileSystem` passes on Windows and POSIX |
| **3** | Run full CTest regression suite, static compliance scripts, and mark Section 2.4 *Resolved* in [power_cut_file_protection_audit.md](power_cut_file_protection_audit.md) | Full CTest + all 4 compliance scripts pass |

---

## 5. Edge-Case & Fault-Injection Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `tests/FileCoreTests/TestLocalFileSystem.cpp` (`CreateDirsNestedTrailingSlashIdempotentAndErrors`) | 1. **Deep Nested Creation:** `createDirs(tmp + "/a/b/c/d")` creates all 4 levels cleanly and returns `FileError::Ok`.<br>2. **Trailing Slash Normalization:** `createDirs(tmp + "/trail/sub/")` succeeds and creates the directory.<br>3. **Idempotent Re-Creation:** calling `createDirs()` on an already-existing directory returns `FileError::Ok`.<br>4. **Non-ASCII UTF-8 Directory Names:** `createDirs(tmp + "/Caf\xC3\xA9/Am\xC3\xA9lie")` creates and verifies directories.<br>5. **Existing-File Collision:** calling `createDirs()` where an existing regular file sits at the target path returns a non-`Ok` error without destroying the file.<br>6. **Invalid Paths:** empty string and embedded NUL return `FileError::InvalidPath`. |
