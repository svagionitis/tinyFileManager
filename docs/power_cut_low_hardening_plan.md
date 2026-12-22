# Implementation Plan: Power-Cut Low-Priority Hardening (4.1–4.2)

> Related docs: [power_cut_file_protection_audit.md](power_cut_file_protection_audit.md) | [power_cut_file_protection_plan.md](power_cut_file_protection_plan.md)

## 1. Scope & Problem Summary

With all High-Priority (2.1–2.4) and Medium-Priority (3.1–3.4) gaps resolved, this plan completes the final **2 Low-Priority Hardening items** from Section 4 of [power_cut_file_protection_audit.md](power_cut_file_protection_audit.md):

| Item | Subsystem | Defect | Target Files |
| :-: | :--- | :--- | :--- |
| **4.1** | `FileCore` | `LocalFileSystem::createFileExclusive()` leaves a partially written file on disk if `WriteFile()`/`write()` or `FlushFileBuffers()`/`fsync()` fails | [LocalFileSystem.cpp](../libs/FileCore/LocalFileSystem.cpp#L785-L850) |
| **4.2** | `FileCore` | `RenameJournalStore` validates syntax and path safety but has no `END` sentinel or cryptographic checksum, allowing truncated or bit-flipped journals to pass | [RenameJournal.h](../libs/FileCore/RenameJournal.h), [RenameJournal.cpp](../libs/FileCore/RenameJournal.cpp) |

---

## 2. Target Architecture

### ASCII Diagram: Final Durability Hardening

```
+-------------------------------------------------------------------------------+
|               LOW-PRIORITY POWER-CUT HARDENING (4.1 - 4.2)                    |
|                                                                               |
|  [4.1 createFileExclusive() Partial-File Cleanup]                             |
|    Win32: { WinHandleGuard hFile(CREATE_NEW) -> WriteFile -> FlushFileBuffers }|
|           on error: close handle first -> fs::remove(fpath) -> return error   |
|    POSIX: { PosixFdGuard fd(O_CREAT|O_EXCL)  -> write     -> fsync          } |
|           on error: close fd first     -> fs::remove(fpath) -> return error   |
|           on ok:    syncDir(parent)                                           |
|                                                                               |
|  [4.2 RenameJournal Integrity Footer]                                         |
|    TFM_RENAME_JOURNAL_V1\n                                                    |
|    CREATED=<epochMs>\n                                                        |
|    MOVE\t<fromPath>\t<toPath>\n                                               |
|    END\t<moveCount>\t<64-hex SHA-256 of preceding body bytes>\n               |
|                                                                               |
|    parse() rejects:                                                           |
|      • Missing END footer (truncation)                                        |
|      • Trailing non-empty lines after END                                     |
|      • moveCount != moves.size()                                              |
|      • SHA-256 mismatch (bit flip or tampering)                               |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: `RenameJournalStore::parse()` Integrity Verification

```mermaid
flowchart TD
    IN["Raw Journal Text"] --> CAP{"0 < size <= 512 KiB?"}
    CAP -->|No| REJ["Return false"]
    CAP -->|Yes| LINES["Parse Header + CREATED + MOVE lines<br/>(track body end byte offset)"]

    LINES --> END{"Found END<tab>count<tab>sha256?"}
    END -->|No| REJ
    END -->|Yes| TRAIL{"Any non-empty line after END?"}
    TRAIL -->|Yes| REJ
    TRAIL -->|No| CNT{"count == moves.size()?"}
    CNT -->|No| REJ
    CNT -->|Yes| HASH["ContentHasher SHA-256 over body[0..bodyEnd)"]
    HASH --> EQ{"hex == sha256?"}
    EQ -->|No| REJ
    EQ -->|Yes| OK["Return true"]
```

---

## 3. Detailed Component Design

### 3.1 `LocalFileSystem::createFileExclusive()` Partial-File Cleanup (`libs/FileCore/LocalFileSystem.cpp`)

1. **Win32 (`#if defined(_WIN32)`):**
   - Place `WinHandleGuard hFile` inside an inner scope `{ ... }` and track `FileError writeErr{FileError::Ok};`.
   - If `::WriteFile()` fails -> set `writeErr = mapWin32Error(::GetLastError()); break;`.
   - If `writeErr == FileError::Ok` and `::FlushFileBuffers(hFile.get()) == 0` -> set `writeErr = FileError::SyncFailed;`.
   - After leaving the inner scope (`hFile` is closed so Windows allows deletion):
     ```cpp
     if (writeErr != FileError::Ok) {
         std::error_code rmEc{};
         (void)fs::remove(fpath, rmEc);
         return writeErr;
     }
     ```
2. **POSIX (`#else`):**
   - Same pattern inside `{ PosixFdGuard fdGuard{...}; ... }`: on `write()` or `fsync()` failure, record `writeErr`, exit the scope to close `fdGuard`, unlink `fpath` via `fs::remove(fpath, rmEc)`, and return `writeErr`.
   - Preserve `syncDir(parent)` on the success path.

### 3.2 `RenameJournal` Integrity Sentinel & SHA-256 Checksum (`libs/FileCore/RenameJournal.{h,cpp}`)

1. **Wire Format (version 1 hardened):**
   - `RenameJournalStore::serialize()` computes the SHA-256 digest of the serialized body (`TFM_RENAME_JOURNAL_V1\nCREATED=...\nMOVE\t...\n`) using existing zero-heap `tfm::file::ContentHasher` and appends:
     ```text
     END\t<moves.size()>\t<lowercase-64-hex-sha256>\n
     ```
2. **Strict `RenameJournalStore::parse()` verification:**
   - Track `std::size_t bodyEnd{0U}` as the start offset of the `END\t` line.
   - Normalize `\r\n` -> `\n` when hashing? To guarantee deterministic cross-platform checksums even if CRLF is ever encountered, hash the exact canonical line bytes (or exact raw slice `text.substr(0U, endLineStart)` emitted by `serialize()`, which always uses `\n`). Hashing `text.substr(0U, endLineStart)` directly is O(N), zero-copy, and catches any byte modification (including line-ending corruption) before `END\t`.
   - Parse `END\t<count>\t<hex>`:
     - Reject if `sawEnd` is already true or if any non-empty line appears after `END\t`.
     - Parse `<count>` via `parseU64Strict` and verify `count == outJournal.moves.size()`.
     - Validate `<hex>` via `ContentHash::fromHex(hexPart)` and compare against `ContentHasher` digest of `text.substr(0U, endLineStart)`.
   - Return `sawHeader && sawEnd`.
3. **Existing Test Alignment:**
   - Update `tests/CliTuiTests/TestCliApp.cpp` (`DoctorRecoversPendingRenameJournalAndCleansOrphanTempFiles`) to seed its journal via `RenameJournalStore::save()` (matching `RenameUsesDurableJournalBlocksOnPendingAndDoctorRecovers`) instead of a hand-typed string without an `END` footer.

---

## 4. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Update `LocalFileSystem::createFileExclusive()` partial-file cleanup + `RenameJournalStore::serialize()`/`parse()` SHA-256 `END` sentinel | `TestFileCore` builds with 0 warnings under `/W4` / `-Werror` |
| **2** | Update `TestCliApp.cpp` journal seeding and add edge-case tests in `TestPowerCutProtection.cpp` | `TestFileCore` & `TestCliTui` pass |
| **3** | Run full CTest regression suite, all 4 static compliance checks, and mark Section 4 (4.1–4.2) *Resolved* in [power_cut_file_protection_audit.md](power_cut_file_protection_audit.md) | Full CTest + compliance scripts pass |

---

## 5. Edge-Case & Fault-Injection Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `tests/FileCoreTests/TestPowerCutProtection.cpp` (`RenameJournalIntegritySentinelRejectsTruncationBitFlipAndTrailingGarbage`) | 1. **Valid Round-Trip:** `serialize()` emits `END\t<count>\t<64-hex>`; `parse()` accepts and restores all fields.<br>2. **Truncation (Missing `END`):** stripping the `END\t...` line is rejected (`parse() == false`).<br>3. **Bit-Flip Tampering:** flipping 1 character in a `MOVE` path or `CREATED` timestamp fails SHA-256 verification.<br>4. **Count Mismatch:** altering `<count>` in `END\t<count>\t<hex>` fails verification.<br>5. **Trailing Garbage:** appending an extra `MOVE` or garbage line after `END\t...` fails verification. |
| `tests/FileCoreTests/TestLocalFileSystem.cpp` | Existing `CreateFileExclusiveAndQueryFreeSpace` continues passing cleanly (verifying normal exclusive creation, `AlreadyExists`, missing parent, and invalid path). |
