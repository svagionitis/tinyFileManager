# Implementation Plan: Multi-Episode Files (`S01E01E02` & Multi-Block NFO)

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [protocols/nfo_schema.md](protocols/nfo_schema.md) | [batch_tv_nfo_rename_plan.md](batch_tv_nfo_rename_plan.md)

## 1. Problem Statement

Section **2.2 (TV Show & Episode Management — Multi-Episode Files)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L87) notes two gaps:
1. [FileClassifier::parseEpisodeTag()](../libs/FileCore/FileClassifier.h#L60-L61) extracts only a single `EpisodeTag { season, episode }` from filenames such as `Show.S01E01E02.mkv`, `Show.S01E01-E03.mkv`, or `Show.1x01x02.mkv`.
2. [NfoCodec::parseEpisodeNfo() / writeEpisodeNfo()](../libs/MediaCore/NfoCodec.h#L93-L104) handle only a single `<episodedetails>` root block per `.nfo` file instead of Kodi-standard multi-block `<episodedetails>...</episodedetails><episodedetails>...</episodedetails>`.

---

## 2. Target Architecture

### ASCII Diagram: Multi-Episode Filename & NFO Pipeline

```
+-------------------------------------------------------------------------------+
|  libs/FileCore/FileClassifier.{h,cpp}  (Zero Heap, noexcept, Zero Regex)      |
|                                                                               |
|   parseMultiEp(fileName, std::array<EpisodeTag, 16>& out, std::size_t& count) |
|     - "Show.S01E01E02.mkv"   -> [(1,1), (1,2)]                                |
|     - "Show.S01E01-E03.mkv"  -> [(1,1), (1,2), (1,3)]  (bounded range <= 16)  |
|     - "Show.S01E01-02.mkv"   -> [(1,1), (1,2)]                                |
|     - "Show.1x01x02.mkv"     -> [(1,1), (1,2)]                                |
|     - "Show.S01E01.mkv"      -> [(1,1)]                                       |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  libs/MediaCore/NfoCodec.{h,cpp}  (Additive Multi-Block API)                  |
|                                                                               |
|   parseMultiEpNfo(xml, std::vector<Episode>& outEps) -> XmlError              |
|     - Scans consecutive <episodedetails>...</episodedetails> blocks           |
|     - Delegates each block to existing parseEpisodeNfo()                      |
|     - Hard cap: kMaxMultiEpisodes = 64U                                       |
|                                                                               |
|   writeMultiEpNfo(std::vector<Episode>& eps, NfoWriteOpts opts) -> string     |
|     - Emits single <?xml ...?> header followed by concatenated                |
|       <episodedetails>...</episodedetails> blocks (Kodi multi-ep spec)        |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Multi-Episode Round-Trip Flow

```mermaid
flowchart TD
    FN["Filename (e.g. Show.S01E01-E03.mkv)"] --> CLS["FileClassifier::parseMultiEp()<br/>(Zero-Heap, &lt;= 16 Tags)"]
    CLS --> TAGS["[(1,1), (1,2), (1,3)]"]
    EPS["std::vector&lt;Episode&gt;"] --> WR["NfoCodec::writeMultiEpNfo()"]
    WR --> XML["Single XML Proleg + Multiple<br/>&lt;episodedetails&gt; Blocks"]
    XML --> RD["NfoCodec::parseMultiEpNfo()"]
    RD --> OUT["std::vector&lt;Episode&gt; (Round-Tripped)"]
```

---

## 3. Detailed Component Design

### 3.1 `FileClassifier::parseMultiEp()` (`libs/FileCore/FileClassifier.{h,cpp}`)

```cpp
static constexpr std::size_t kMaxMultiEp{16U};

[[nodiscard]] static bool parseMultiEp(
    std::string_view fileName,
    std::array<EpisodeTag, kMaxMultiEp>& outTags,
    std::size_t& outCount) noexcept;
```

- **Zero heap, `noexcept`, zero `std::regex`** (CERT ERR55-CPP).
- Supports:
  - Repeated `E`/`e`: `S01E01E02E03` -> `(1,1), (1,2), (1,3)`
  - Explicit range with optional `E`: `S01E01-E03`, `S01E01-03` -> `(1,1), (1,2), (1,3)` (only when `end > start` and range length fits within `kMaxMultiEp`)
  - Repeated `x`/`X`: `1x01x02` -> `(1,1), (1,2)`
  - Single episode falls back to existing `parseEpisodeTag()` behavior.
- Existing `parseEpisodeTag()` remains completely untouched for zero regression risk.

### 3.2 `NfoCodec::parseMultiEpNfo()` & `writeMultiEpNfo()` (`libs/MediaCore/NfoCodec.{h,cpp}`)

```cpp
static constexpr std::size_t kMaxMultiEpBlocks{64U};

[[nodiscard]] static XmlError parseMultiEpNfo(std::string_view xml,
                                              std::vector<Episode>& outEps);

[[nodiscard]] static std::string writeMultiEpNfo(const std::vector<Episode>& eps,
                                                 const NfoWriteOpts& opts = {});
```

- `writeMultiEpNfo()` emits `<?xml version="1.0" encoding="UTF-8" standalone="yes"?>\n` once, then serializes each `Episode` using `writeEpisodeNfo()` (stripping redundant XML declarations from subsequent blocks).
- `parseMultiEpNfo()` locates each `<episodedetails` ... `</episodedetails>` span (case-insensitive ASCII tag check, bounded by `kMaxMultiEpBlocks = 64U`), parses each block with `parseEpisodeNfo()`, and returns `XmlError::Ok` if at least one block parsed cleanly (`XmlError::MalformedSyntax` if none or unclosed block).
- Existing single-episode `parseEpisodeNfo()` and `writeEpisodeNfo()` remain untouched.

### 3.3 Safety & Compliance Invariants

- **Zero heap on `parseMultiEp()`:** Fixed `std::array<EpisodeTag, 16U>` output, `noexcept` (CERT ERR55-CPP).
- **Hard caps:** `kMaxMultiEp = 16U` (prevents `S01E01-E9999` amplification), `kMaxMultiEpBlocks = 64U` (bounds NFO block count).
- **Zero `std::regex`**, **zero Qt**, CERT STR37-C (`AsciiUtils`), strict `<cstdint>`/`<cstddef>` IWYU.

---

## 4. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `parseMultiEp()` in `libs/FileCore/FileClassifier.{h,cpp}` | `TestFileCore` compiles with 0 warnings |
| **2** | Add `parseMultiEpNfo()` & `writeMultiEpNfo()` in `libs/MediaCore/NfoCodec.{h,cpp}` | `TestMediaCore` compiles with 0 warnings |
| **3** | Add unit, zero-heap, and round-trip tests in `TestFileClassifierZeroHeap.cpp` and `TestNfoCodec.cpp` | All multi-ep filename, range cap, NFO round-trip, and malformed XML tests pass |
| **4** | Update [protocols/nfo_schema.md](protocols/nfo_schema.md) note and mark row *Implemented* in [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L87) | Compliance checks + tests pass |

---

## 5. Edge-Case Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestFileClassifierZeroHeap.cpp` | 1. `S01E01E02`, `S01E01-E03`, `S01E01-02`, `1x01x02`, single `S02E05`.<br>2. Huge range `S01E01-E9999` capped safely to `kMaxMultiEp`.<br>3. Inverted range `S01E05-E02` stops at `(1,5)`.<br>4. Zero heap allocations verified under `ZeroHeapGuard`. |
| `TestNfoCodec.cpp` | 1. `writeMultiEpNfo()` -> `parseMultiEpNfo()` round-trips 2+ episodes preserving season, episode, title, plot, aired.<br>2. Single XML declaration header at top of output (no duplicate `<?xml?>` per block).<br>3. Empty vector returns empty string; unclosed `<episodedetails>` returns `XmlError::MalformedSyntax`. |
