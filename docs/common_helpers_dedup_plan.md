# Implementation Plan: Consolidate Common Helpers (`JsonValue`, `AsciiUtils`, `PathJoin`, `ConfigJsonWriter`)

> Related docs: [codebase_architecture_review.md](codebase_architecture_review.md), [json_lite_promotion_plan.md](json_lite_promotion_plan.md)

## 1. Problem Statement

Following the promotion of `JsonLite` to `FileCore`, four small helpers remain duplicated across multiple files:

1. **Optional typed JSON field readers** — duplicated across [AppConfig.cpp](../libs/MediaCore/AppConfig.cpp) (local lambdas `readStr`/`readBool`/`readU32`), [ModuleConfigs.cpp](../libs/MediaCore/ModuleConfigs.cpp) (`readStrField`..`readStrArrayField`), and inline `node.find(...)` blocks in [UiViewPrefs.cpp](../libs/MediaCore/UiViewPrefs.cpp), [PostProcessRunner.cpp](../libs/MediaCore/PostProcessRunner.cpp), and [ExternalFfmpegProbe.cpp](../libs/MediaCore/ExternalFfmpegProbe.cpp).
2. **Atomic JSON save boilerplate** — `UiViewPrefs::save()` and `PostProcessStore::save()` repeat `createDirs` + byte-vector copy + `fs.writeAtomic()` instead of reusing `ConfigJsonWriter::writeAtomicJson()`.
3. **`joinPath` / `joinRootRel`** — duplicated in 5+ files: `apps/cli/CliApp.cpp`, `libs/FileCore/RenamerEngine.cpp`, `libs/MediaCore/ModuleConfigs.cpp`, `libs/MediaCore/PostProcessRunner.cpp`, `libs/ScraperCore/ActorThumbCache.cpp`, and `libs/FileManagerQt/FileManagerControllerHelpers.h`.
4. **`trimAscii`** — duplicated in **7** files: `libs/FileCore/ScanSettings.cpp`, `libs/MediaCore/BulkMetadataEditor.cpp`, `libs/MediaCore/ExternalGStreamerProbe.cpp`, `libs/MediaCore/LibraryWorkspace.cpp`, `libs/MediaCore/MediaFilter.cpp`, `libs/MediaCore/MediaScanSettings.cpp`, and `libs/MediaCore/UiViewPrefs.cpp`.

---

## 2. Target Architecture

### ASCII Diagram: Single Canonical Home per Helper

```
+-------------------------------------------------------------------------------+
|  libs/FileCore/  (zero internal deps, zero Qt)                                |
|                                                                               |
|   JsonLite.{h,cpp}  ->  JsonValue optional-field readers:                     |
|     • readStr(key, dst) / readBool(key, dst)                                  |
|     • readU32(key, dst) / readU64(key, dst) / readI64(key, dst)               |
|     • readStrArr(key, dst, maxItems)                                          |
|                                                                               |
|   AsciiUtils.{h,cpp} -> trimAsciiView(sv) / trimAscii(sv)  (zero-heap view!)  |
|   FileTypes.{h,cpp}  -> joinRelPath(a, b)                  (pure string join) |
+-------------------------------------------------------------------------------+
           ▲                                           ▲
           │                                           │
+-------------------------------+       +---------------------------------------+
|  libs/MediaCore/              |       |  ScraperCore / Cli / FileManagerQt    |
|   • ConfigJsonWriter::        |       |   • Replace local joinPath /          |
|     writeAtomicJson() reused  |       |     joinRootRel with joinRelPath()    |
|     by UiViewPrefs::save()    |       |     (preserving empty-arg semantics)  |
|     & PostProcessStore::save()|       +---------------------------------------+
|   • Delete local trimAscii,   |
|     joinPath, read*Field      |
+-------------------------------+
```

### Mermaid Diagram: Deduplication Targets

```mermaid
flowchart TD
    JV["FileCore/JsonLite.{h,cpp}<br/>JsonValue::readStr/Bool/U32/U64/I64/StrArr"]
    AU["FileCore/AsciiUtils.{h,cpp}<br/>trimAsciiView() / trimAscii()"]
    JP["FileCore/FileTypes.{h,cpp}<br/>joinRelPath()"]
    CW["MediaCore/ConfigJson.{h,cpp}<br/>ConfigJsonWriter::writeAtomicJson()"]

    M1["AppConfig.cpp &amp; ModuleConfigs.cpp"] --> JV
    M2["UiViewPrefs.cpp &amp; PostProcessRunner.cpp"] --> JV & CW
    M3["7 trimAscii copies"] --> AU
    M4["5 joinPath copies + joinRootRel"] --> JP
```

---

## 3. Detailed Component Design

### 3.1 `JsonValue` Optional Field Readers (`libs/FileCore/JsonLite.{h,cpp}`)

All methods treat a **missing key as a no-op returning `true`**, and return `false` if the key is present with the wrong type or out of range (matching existing `AppConfig.cpp` and `ModuleConfigs.cpp` behavior):

```cpp
[[nodiscard]] bool readStr(std::string_view key, std::string& dst) const;
[[nodiscard]] bool readBool(std::string_view key, bool& dst) const noexcept;
[[nodiscard]] bool readU32(std::string_view key, std::uint32_t& dst) const noexcept;
[[nodiscard]] bool readU64(std::string_view key, std::uint64_t& dst) const noexcept;
[[nodiscard]] bool readI64(std::string_view key, std::int64_t& dst) const noexcept;
[[nodiscard]] bool readStrArr(std::string_view key,
                              std::vector<std::string>& dst,
                              std::size_t maxItems = 4096U) const;
```

- Delete local lambdas in `AppConfig.cpp` and `read*Field` free functions in `ModuleConfigs.cpp`.
- Simplify field checks in `UiViewPrefs.cpp`, `PostProcessRunner.cpp`, and `ExternalFfmpegProbe.cpp` where they match optional-field semantics.

### 3.2 Reuse `ConfigJsonWriter::writeAtomicJson()` (`libs/MediaCore/`)

- Replace the manual `createDirs` + `std::vector<std::uint8_t>` copy + `fs.writeAtomic()` blocks in:
  - `UiViewPrefs::save()` (`libs/MediaCore/UiViewPrefs.cpp`)
  - `PostProcessStore::save()` (`libs/MediaCore/PostProcessRunner.cpp`)
- Note: check empty-path behavior — `writeAtomicJson()` returns `FileError::InvalidPath` on empty path, which is strictly safer.

### 3.3 `trimAsciiView` / `trimAscii` (`libs/FileCore/AsciiUtils.{h,cpp}`)

- Add to `libs/FileCore/AsciiUtils.{h,cpp}` (locale-independent, CERT STR37-C, zero-heap view variant):
  ```cpp
  [[nodiscard]] std::string_view trimAsciiView(std::string_view s) noexcept;
  [[nodiscard]] std::string trimAscii(std::string_view s);
  ```
- Remove the 7 duplicate local `trimAscii` definitions and call `tfm::file::trimAscii` / `trimAsciiView` directly.
- Before deleting each local copy, verify its whitespace set (`' '`, `'\t'`, `'\r'`, `'\n'`) matches so behavior stays identical.

### 3.4 `joinRelPath` (`libs/FileCore/FileTypes.{h,cpp}`)

- Add a minimal, non-empty-safe helper in `libs/FileCore/FileTypes.{h,cpp}` (or note exact empty-arg differences before replacing each site):
  - `ModuleConfigs.cpp::joinPath(dir, file)`: appends `/` if `dir` non-empty and doesn't end in `/` or `\`.
  - `PostProcessRunner.cpp::joinPath(a, b)`: trims trailing slashes from `a` and leading slashes from `b`, returns the non-empty side if one is empty.
  - `FileManagerControllerHelpers.h::joinRootRel(root, rel)`: returns `rel` when `root` or `rel` is empty!
- **Important:** Preserve `joinRootRel`'s empty-`rel` returning `""` behavior (do not conflate it blindly with `joinPath` without keeping that guard at call sites or giving `joinRootRel` its own 4-line check).

---

## 4. Safety & Compliance Invariants

- **Zero Qt in `FileCore`, `MediaCore`, `ScraperCore`.**
- **CERT STR37-C & ERR55-CPP:** `trimAsciiView()` is `noexcept` and zero-heap; no `<cctype>` on `char`.
- **Function names `< 30` chars**, strict `<cstdint>`/`<cstddef>` IWYU, `{}` on all `if`.
- **No test erosion:** All existing `FileCore`, `MediaCore`, `ScraperCore`, `CliTui`, and `FileManagerQt` tests must pass unchanged.

---

## 5. Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `readStr`/`readBool`/`readU32`/`readU64`/`readI64`/`readStrArr` to `JsonValue` + unit tests in `TestJsonLite.cpp` | `TestFileCore` passes `100%` |
| **2** | Replace local field readers in `AppConfig`, `ModuleConfigs`, `UiViewPrefs`, `PostProcessRunner`, `ExternalFfmpegProbe`; reuse `writeAtomicJson()` | `TestMediaCore` passes `100%` |
| **3** | Add `trimAsciiView`/`trimAscii` to `AsciiUtils` + unit tests; remove 7 duplicate local copies | `TestFileCore` + `TestMediaCore` pass `100%` |
| **4** | Add `joinRelPath` helper (preserving `joinRootRel` empty-`rel` semantics) + unit tests; consolidate compatible `joinPath` sites | Full targeted builds + tests pass `100%` |
| **5** | Static checks (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_relative_paths.py --strict`) | `0` errors, `0` warnings |
