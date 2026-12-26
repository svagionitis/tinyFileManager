# Implementation Plan: `AsciiUtils::toLowerAsciiCopy()` Deduplication

> Related docs: [codebase_architecture_review.md](codebase_architecture_review.md)

## 1. Problem Statement

Multiple translation units across `FileCore`, `MediaCore`, and `ScraperCore` re-implement the exact same locale-independent ASCII lowercasing helper:

| File | Local Helper |
| :--- | :--- |
| [RenamerEngine.cpp](../libs/FileCore/RenamerEngine.cpp#L54) | `toLower...` |
| [MediaLibraryIndexer.cpp](../libs/MediaCore/MediaLibraryIndexer.cpp#L78) | `toLower...` |
| [MissingSetMovieDetector.cpp](../libs/MediaCore/MissingSetMovieDetector.cpp#L21) | `lowerAsciiStr(std::string_view)` |
| [MovieSetGrouper.cpp](../libs/MediaCore/MovieSetGrouper.cpp#L33) | `lowerAscii(std::string_view)` |
| [ActorThumbCache.cpp](../libs/ScraperCore/ActorThumbCache.cpp#L61) | `lowerAscii...(std::string_view)` |
| [TmdbScraper.cpp](../libs/ScraperCore/TmdbScraper.cpp#L34) | `lowerAsciiCol(std::string_view)` |

(Plus inline byte-by-byte comparator loops such as `MemoryCatalogStore::listMovieSets()`.)

---

## 2. Target Design

Add a single canonical copy helper to [AsciiUtils.h](../libs/FileCore/AsciiUtils.h) and [AsciiUtils.cpp](../libs/FileCore/AsciiUtils.cpp), **without** modifying any existing `noexcept` zero-heap helpers:

```cpp
/// @brief Return a lowercase ASCII copy of text without locale dependence (CERT STR37-C).
/// @param[in] text Input view (safe for negative signed char values).
/// @return New std::string with bytes in ['A', 'Z'] converted to ['a', 'z'].
[[nodiscard]] std::string toLowerAsciiCopy(std::string_view text);
```

Implementation in `libs/FileCore/AsciiUtils.cpp`:
```cpp
std::string toLowerAsciiCopy(std::string_view text) {
    std::string out{};
    out.reserve(text.size());
    for (const char ch : text) {
        out.push_back(toLowerAscii(ch));
    }
    return out;
}
```

### Header Hygiene
- Include `<string>` directly in `libs/FileCore/AsciiUtils.h` (strict IWYU).
- Existing zero-heap fast-path callers continue using `toLowerAscii(char)`, `equalsIgnoreCase()`, and `endsWithIgnoreCase()` with zero behavior or allocation change.

---

## 3. Migration Scope (Completed)

All 5 identical local wrapper functions were **removed** and replaced directly with `tfm::file::toLowerAsciiCopy(...)`:
1. `libs/MediaCore/MediaLibraryIndexer.cpp` (`toLowerStr` removed)
2. `libs/MediaCore/MissingSetMovieDetector.cpp` (`lowerAsciiStr` removed)
3. `libs/MediaCore/MovieSetGrouper.cpp` (`lowerAscii` removed)
4. `libs/ScraperCore/ActorThumbCache.cpp` (`toLowerAsciiKey` removed)
5. `libs/ScraperCore/TmdbScraper.cpp` (`lowerAsciiCol` removed)

`libs/FileCore/RenamerEngine.cpp::toLowerKey()` was kept separate because it also normalizes `'\\'` -> `'/'`.

---

## 4. Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | *(Done)* Add `toLowerAsciiCopy()` in `libs/FileCore/AsciiUtils.{h,cpp}` | `FileCore` compiles cleanly with 0 warnings |
| **2** | *(Done)* Remove all 5 local wrapper functions and call `tfm::file::toLowerAsciiCopy(...)` directly | `MediaCore` & `ScraperCore` compile cleanly with 0 warnings |
| **3** | *(Done)* Add `ToLowerAsciiCopyHandlesEdgesAndHighBits` in `tests/FileCoreTests/TestFileValueObjects.cpp` | `TestFileCore` **100/100**, `TestMediaCore` **140/140**, `TestScraperCore` **60/60** pass |
