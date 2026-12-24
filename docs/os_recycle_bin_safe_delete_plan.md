# Implementation Plan: OS Recycle Bin / Safe Delete

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [power_cut_file_protection_audit.md](power_cut_file_protection_audit.md) | [client_feature_parity.md](client_feature_parity.md)

## 1. Problem Statement

Section **2.8 (Qt6 Desktop UI Workflows — OS Recycle Bin / Safe Delete)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L160) notes that file deletion currently calls [IFileSystem::removeFile()](../libs/FileCore/IFileSystem.h#L155) directly (e.g., [FileManagerController::removeSelectedDuplicates()](../libs/FileManagerQt/FileManagerController.cpp#L1430-L1448)), permanently unlinking files with no OS Trash / Recycle Bin recovery path.

---

## 2. Target Architecture

### ASCII Diagram: Layered Safe-Delete & Trash Architecture

```
+-------------------------------------------------------------------------------+
|  Tier 3 (Clients)                                                             |
|    tfm-gui (MainWindow)      tfm-cli (dup/clean)      tfm-tui (DupSafeDelete) |
|      [Move to Trash]           --trash (default)        [t] Trash / [D] Perm  |
|      [Delete Permanently]      --permanent                                    |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  Tier 2 (Qt6 Adapter) — libs/FileManagerQt                                    |
|    FileManagerController::removeSelectedDuplicates(DeleteMode)                |
|      - Default: DeleteMode::MoveToTrash (falls back cleanly on MockFS)        |
|      - Explicit: DeleteMode::Permanent -> IFileSystem::removeFile()           |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  Tier 1 (Zero Qt) — libs/FileCore                                             |
|    enum class DeleteMode : std::uint8_t { MoveToTrash, Permanent }            |
|    OsTrash (FreeDesktop Trash 1.0 + Win32 SHFileOperationW)                   |
|      - IFileSystem::moveToTrash(path) default virtual (returns IoError)       |
|      - LocalFileSystem::moveToTrash(path) -> Win32 Recycle Bin / XDG Trash    |
|      - MockFileSystem::moveToTrash(path) -> records trashed paths in-memory   |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Safe-Delete Execution Flow

```mermaid
flowchart TD
    REQ["Delete Request (path, DeleteMode)"] --> VAL{"Valid path?<br/>(non-empty, no NUL)"}
    VAL -->|No| ERR["Return FileError::InvalidPath"]
    VAL -->|Yes| MODE{"DeleteMode"}
    MODE -->|Permanent| RM["IFileSystem::removeFile(path)"]
    MODE -->|MoveToTrash| TRASH["IFileSystem::moveToTrash(path)"]
    TRASH --> OS{"Driver"}
    OS -->|Win32| WIN["SHFileOperationW(FO_DELETE, FOF_ALLOWUNDO)"]
    OS -->|POSIX| XDG["FreeDesktop Trash 1.0<br/>write .trashinfo -> rename to files/"]
    OS -->|MockFS| MOCK["Remove entry and record in trashedPaths()"]
```

---

## 3. Detailed Component Design

### 3.1 `DeleteMode` & `IFileSystem::moveToTrash()` (`libs/FileCore/IFileSystem.h`)

- Add `enum class DeleteMode : std::uint8_t { MoveToTrash = 0U, Permanent };` in `FileTypes.h`.
- Add a **non-breaking** virtual method with a default implementation on `IFileSystem`:

```cpp
/// @brief Move a file or directory to the OS Recycle Bin / Trash.
/// @param[in] path Existing local path to move to Trash.
/// @return FileError::Ok on success, InvalidPath on unsafe input, or IoError if unsupported.
[[nodiscard]] virtual FileError moveToTrash(std::string_view path);
```

Default returns `FileError::IoError` so external `IFileSystem` implementations continue compiling unchanged.

### 3.2 Cross-Platform Trash Helper (`libs/FileCore/OsTrash.{h,cpp}`)

Zero Qt, zero `std::regex`, zero shell spawning:

- **Input validation:** Reject empty paths, strings containing `\0`, or relative paths containing `..` traversal components.
- **FreeDesktop.org Trash Spec 1.0 (`moveToXdgTrash()`):**
  - Resolves target root: `$XDG_DATA_HOME/Trash` (if set and non-empty), else `$HOME/.local/share/Trash`.
  - Creates `files/` and `info/` subdirectories if missing.
  - Collision-safe unique name: uses original basename; appends `_1`, `_2`, ... (bounded `kMaxCollisionTries = 1000U`) if either `files/<name>` or `info/<name>.trashinfo` already exists.
  - Atomically writes `info/<unique>.trashinfo` with percent-encoded `Path=<absPath>` and UTC ISO `DeletionDate=YYYY-MM-DDTHH:MM:SS` via `fs.writeAtomic()`.
  - Moves payload via `fs.renameFile(path, files/<unique>)`; if rename fails, removes the `.trashinfo` file so no orphan metadata remains.
  - Because it operates strictly over `IFileSystem`, every FreeDesktop edge case is 100% unit-testable on both Windows and Linux with `MockFileSystem`.
- **Windows (`#ifdef _WIN32`, `moveToWin32Trash()`):**
  - Converts UTF-8 path to UTF-16 via `MultiByteToWideChar(CP_UTF8, ...)`, normalizes `/` to `\`, appends required double-NUL terminator.
  - Calls `SHFileOperationW` with `FO_DELETE` and `FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT`.
  - Returns `FileError::Ok` on return code `0` and `!fAnyOperationsAborted`; otherwise maps to `FileError::IoError`.
- **`LocalFileSystem::moveToTrash()`:** Delegates to `moveToWin32Trash()` on Windows and `moveToXdgTrash(*this, path, ...)` on POSIX.
- **`MockFileSystem::moveToTrash()`:** Validates path, removes the entry from in-memory map, and records it in `trashedPaths()` (so existing unit tests never touch the real OS Recycle Bin).

### 3.3 Tier 2 Adapter (`libs/FileManagerQt/FileManagerController.{h,cpp}`)

- Update `removeSelectedDuplicates(tfm::file::DeleteMode mode = tfm::file::DeleteMode::MoveToTrash)`.
  - `MoveToTrash` calls `fs_.moveToTrash(path)` and reports `"Moved %1 duplicate file(s) to Trash"`.
  - `Permanent` calls `fs_.removeFile(path)` and reports `"Deleted %1 duplicate file(s)"`.
- Backward-compatible for existing zero-arg callers and tests.

### 3.4 Tier 3 Clients (`apps/gui-qt`, `apps/cli`, `apps/tui`)

- **`apps/gui-qt/MainWindow.cpp`:** Duplicate safe-delete confirmation uses `QMessageBox` with `Move to Trash` (default), `Delete Permanently`, and `Cancel`.
- **`apps/cli` (`CliTypes.h`, `CliParser.cpp`, `CliApp.cpp`):** Add `--trash` (default) / `--permanent` flags on duplicate-delete operations if exposed.
- **`apps/tui` (`TuiActions.cpp`):** Default duplicate safe-delete to `DeleteMode::MoveToTrash`, preserving `'D'` confirmation flow.

---

## 4. Safety & Compliance Invariants

- **Zero shell/command injection:** Never invoke `rm`, `powershell`, `gio trash`, or `osascript` via shell strings; use `SHFileOperationW` (Win32) or direct `IFileSystem` FreeDesktop moves (POSIX).
- **Zero orphaned `.trashinfo`:** Roll back `.trashinfo` if moving payload into `files/` fails.
- **No `std::regex`:** Percent-encoding uses explicit byte loop with `AsciiUtils` (`isAsciiAlpha`, `isAsciiDigit`).
- **Explicit enum over bool:** Use `DeleteMode::{MoveToTrash, Permanent}`, never `bool permanent`.
- **Zero Qt in Tier 1:** `OsTrash.{h,cpp}` lives in `libs/FileCore`.
- **Test isolation:** `MockFileSystem::moveToTrash()` is strictly in-memory so CI/unit tests never pollute the host Recycle Bin.

---

## 5. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `DeleteMode` to `libs/FileCore/FileTypes.h` and virtual `moveToTrash()` to `IFileSystem.h` | Existing libraries compile unchanged |
| **2** | Add `libs/FileCore/OsTrash.{h,cpp}` (registered in `libs/FileCore/CMakeLists.txt`), wire `LocalFileSystem::moveToTrash()` and `MockFileSystem::moveToTrash()` | `TestFileCore` compiles with 0 warnings |
| **3** | Add unit & edge-case tests in `tests/FileCoreTests/TestOsTrash.cpp` | All FreeDesktop Trash 1.0, collision, rollback, encoding, and invalid-path tests pass |
| **4** | Update `FileManagerController::removeSelectedDuplicates(DeleteMode)` and `MainWindow` confirmation dialog | `TestFileManagerQt` and `tfm-gui` build cleanly |
| **5** | Add Qt test verifying `MoveToTrash` vs `Permanent` routing on `MockFileSystem` | Full CTest + static compliance checks pass |
| **6** | Mark row *Implemented* in [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L160) | `verify_relative_paths.py --strict` passes |

---

## 6. Edge-Case & Characterization Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `tests/FileCoreTests/TestOsTrash.cpp` | 1. Valid file moved to `files/<name>` with compliant `.trashinfo` (`[Trash Info]`, `Path=`, `DeletionDate=`).<br>2. Percent-encoding of spaces, `#`, `%`, UTF-8 bytes in `Path=`.<br>3. Name collision generates `_1`, `_2` suffix without overwriting earlier trashed files.<br>4. Rename fault injection rolls back `.trashinfo` cleanly (zero orphans).<br>5. Missing source file, empty path, NUL byte, and `..` traversal rejected.<br>6. `DeleteMode::Permanent` vs `DeleteMode::MoveToTrash` routing on `MockFileSystem`. |
| `tests/FileManagerQtTests/TestFileManagerQt.cpp` | 1. `removeSelectedDuplicates(DeleteMode::MoveToTrash)` invokes `moveToTrash()` and populates `fs.trashedPaths()`.<br>2. `removeSelectedDuplicates(DeleteMode::Permanent)` invokes `removeFile()` and leaves `fs.trashedPaths()` empty. |
