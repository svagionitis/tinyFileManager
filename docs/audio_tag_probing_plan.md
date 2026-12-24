# Implementation Plan: Audio Tag Probing (ID3 & Vorbis Comments)

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [full_container_disc_probing_plan.md](full_container_disc_probing_plan.md) | [media_probe_ui_presentation_plan.md](media_probe_ui_presentation_plan.md)

## 1. Problem Statement

Section **2.6 (Media Probing, FFmpeg & Post-Processing — Full Container & Disc Probing)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L131) is *Implemented* for container and disc technical probing (`AVI`, `TS/M2TS`, `WMV`, `FLV`, `ISO`, `BDMV`, `VIDEO_TS`, FPS, bitrate, aspect ratio, 3D).

The single remaining gap listed in that row is **Audio tag probing (ID3v1/ID3v2 and Vorbis comments)** for MP3, FLAC, and Ogg/Opus music files.

---

## 2. Target Architecture

### ASCII Diagram: Zero-Dependency Audio Tag Parser

```
+-------------------------------------------------------------------------------+
|  libs/MediaCore/AudioTagReader.{h,cpp}  (Zero Qt, Zero Regex)                 |
|                                                                               |
|   readTags(IFileSystem&, path) / parseBytes(data, len)                        |
|         |                                                                     |
|         |-- "ID3" magic --------> parseId3v2()  (v2.2 / v2.3 / v2.4 frames)   |
|         |-- "fLaC" magic -------> parseFlacVorbis() (block type 4)            |
|         |-- "OggS" magic -------> parseOggVorbis() (0x03vorbis / OpusTags)    |
|         +-- tail 128B "TAG" ----> parseId3v1()  (ID3v1 / v1.1 fallback)       |
|                                                                               |
|   Output: AudioTags { title, artist, album, albumArtist, genre, year,         |
|                       track, disc, comment, lyrics }                          |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  MediaLibraryIndexer::indexMusic() (Optional Enrichment)                      |
|    - Populates empty Song fields from AudioTags                               |
|    - Existing NFO / user-edited metadata always takes precedence              |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Format Dispatch & Precedence

```mermaid
flowchart TD
    FILE["Audio File Header (<= 256 KiB)"] --> HDR{"Magic Bytes"}
    HDR -->|ID3| V2["parseId3v2() (v2.2/v2.3/v2.4)"]
    HDR -->|fLaC| FLAC["parseFlacVorbis() (Block Type 4)"]
    HDR -->|OggS| OGG["parseOggVorbis() (vorbis / OpusTags)"]
    HDR -->|Other| V1["parseId3v1() (Tail 128B 'TAG')"]
    V2 & FLAC & OGG & V1 --> TAGS["AudioTags"]
    TAGS --> IDX["MediaLibraryIndexer::indexMusic() (Fill Empty Fields)"]
```

---

## 3. Detailed Component Design

### 3.1 `AudioTags` & `AudioTagReader` (`libs/MediaCore/AudioTagReader.{h,cpp}`)

```cpp
struct AudioTags final {
    std::string title{};
    std::string artist{};
    std::string album{};
    std::string albumArtist{};
    std::string genre{};
    std::string comment{};
    std::string lyrics{};
    std::uint16_t year{0U};
    std::uint16_t trackNumber{0U};
    std::uint16_t trackTotal{0U};
    std::uint16_t discNumber{0U};
    std::uint16_t discTotal{0U};

    [[nodiscard]] bool empty() const noexcept;
};
```

#### Frame & Comment Mapping
| Field | ID3v2.3 / v2.4 | ID3v2.2 | Vorbis / Opus Comment |
| :--- | :--- | :--- | :--- |
| `title` | `TIT2` | `TT2` | `TITLE` |
| `artist` | `TPE1` | `TP1` | `ARTIST` |
| `album` | `TALB` | `TAL` | `ALBUM` |
| `albumArtist` | `TPE2` | `TP2` | `ALBUMARTIST` |
| `genre` | `TCON` | `TCO` | `GENRE` |
| `year` | `TDRC` / `TYER` | `TYE` | `DATE` / `YEAR` |
| `track` (`N[/M]`) | `TRCK` | `TRK` | `TRACKNUMBER` / `TRACK` |
| `disc` (`N[/M]`) | `TPOS` | `TPA` | `DISCNUMBER` / `DISC` |
| `comment` | `COMM` | `COM` | `COMMENT` / `DESCRIPTION` |
| `lyrics` | `USLT` | `ULT` | `LYRICS` |

#### Text Encoding Decoding
- `0x00` (ISO-8859-1): ASCII passed through; bytes `0x80..0xFF` encoded as 2-byte UTF-8.
- `0x01` (UTF-16 with BOM) / `0x02` (UTF-16BE): decoded safely into UTF-8 (handles surrogate pairs).
- `0x03` (UTF-8): copied with embedded NUL trimming.
- Track/disc strings parse leading digits and optional `/total` without exceptions or `std::regex`.

### 3.2 `MediaLibraryIndexer::indexMusic()` Integration

- Probe `AudioTagReader::readTags(fs, fullPath, tags)` when indexing audio files (`mp3`, `flac`, `ogg`, `opus`) if `settings.probeMediaOnScan` is enabled.
- Fill only empty `Song` fields (`title`, `artistName`, `albumTitle`, `year`, `trackNumber`, `discNumber`, `genres`, `lyrics`) so existing NFO values and user edits are never overwritten.

---

## 4. Safety & Compliance Invariants

- **Hard bounds:** `kMaxHeaderBytes = 256U * 1024U`, `kMaxFrames = 256U`, `kMaxComments = 256U`, `kMaxValueLen = 4096U`.
- **Integer overflow safety:** Validate every `offset + size` against remaining buffer length (`size <= remaining`), never wrap `std::size_t`.
- **Malformed synchsafe check:** Reject ID3v2 header size bytes with bit `0x80` set.
- **Zero `std::regex`**, **zero Qt**, **CERT STR37-C** (`AsciiUtils` for key comparison), strict `<cstdint>`/`<cstddef>` IWYU, `{}` on all `if`, function names `< 30` chars.

---

## 5. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `libs/MediaCore/AudioTagReader.{h,cpp}` and register in `libs/MediaCore/CMakeLists.txt` | Compiles cleanly with 0 warnings |
| **2** | Add unit & fuzz-edge tests in `tests/MediaCoreTests/TestAudioTagReader.cpp` | ID3v1/v1.1, ID3v2.2/v2.3/v2.4, FLAC/Ogg Vorbis, OpusTags, encoding, and truncation tests pass |
| **3** | Wire optional empty-field enrichment in `MediaLibraryIndexer::indexMusic()` | Existing `TestMediaLibraryIndexer` & `TestMusicAndSongs` pass unchanged |
| **4** | Run full CTest, static compliance checks, and mark gap *None* in [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L131) | Full CTest + compliance checks pass |

---

## 6. Edge-Case & Fuzz Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestAudioTagReader.cpp` | 1. ID3v2.3 UTF-16LE/BE BOM frames (`TIT2`, `TPE1`, `TALB`, `TYER`, `TRCK` `"3/12"`, `TPOS` `"1/2"`).<br>2. ID3v2.4 synchsafe frame sizes + `TDRC` `"2021-05-14"`.<br>3. ID3v2.2 3-char frame IDs (`TT2`, `TP1`, `TYE`).<br>4. ID3v1.1 128-byte tail record with track byte at offset 126.<br>5. FLAC `METADATA_BLOCK_VORBIS_COMMENT` with case-insensitive keys + `DISCNUMBER` + `LYRICS`.<br>6. Ogg Vorbis (`\x03vorbis`) and `OpusTags` headers.<br>7. Truncated headers, invalid synchsafe bytes, oversized comment count (> `256`), empty/non-audio buffers fail safely without crash or out-of-bounds read. |
