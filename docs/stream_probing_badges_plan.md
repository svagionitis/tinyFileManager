# Detailed Implementation Plan: Extended Stream Probing & Badges

> Parent roadmap: [future_features.md](future_features.md) | NFO spec: [nfo_schema.md](protocols/nfo_schema.md)

## 1. Objective & Architectural Constraints

Expand `BuiltinMediaProbe` (`libs/MediaCore`) to extract multi-track container metadata (video HDR/bit-depth, embedded audio languages/codecs/channel layouts, embedded subtitle languages/codecs) from MKV/WebM (EBML) and MP4/MOV (ISO BMFF) using bounded O(1) range reads, format deterministic media badges, expose new renamer tokens, and surface badges across `tfm-cli`, `tfm-tui`, and `tfm-gui`.

### Non-Negotiable Invariants
- **Tier 1 Zero-Qt & Zero-Dependency Core:** All container parsing, badge classification, and renamer token expansion live in pure C++17 (`libs/MediaCore`, `libs/FileCore`) with zero Qt includes and zero mandatory external libraries.
- **Bounded O(1) Memory & Safe Untrusted Parsing:**
  - Replace full-file `IFileSystem::readBytes()` in `BuiltinMediaProbe::probe()` with bounded `IFileSystem::readRange()` (head 256 KiB + optional tail 256 KiB for non-faststart MP4 `moov` boxes).
  - Enforce `kMaxBoxDepth = 16` inside recursive `parseMp4Range` / `parseEbmlRange` and cap `kMaxStreamsPerKind = 64` per container to prevent memory/stack DoS.
  - Zero `std::regex`; strict `static_cast` (MISRA Rule 7.0.6 / CERT INT31-C); locale-independent ASCII helpers (CERT STR37-C); zero heap allocations in `noexcept` badge classifiers (CERT ERR55-CPP).
- **Backward Compatibility:**
  - Existing `TechInfo` fields (`durationMs`, `container`, `videoCodec`, `audioCodec`, `width`, `height`, `sampleRateHz`, `bitrateKbps`, `audioChannels`) remain populated with identical semantics from the primary video/audio streams.
  - `MediaScanSettings::probeMediaOnScan` defaults to `false` so existing scan speed and characterization tests are unaffected.
  - `RenameMetadata` new fields default to empty strings; existing templates behave identically.

---

## 2. System Architecture

### ASCII Diagram: End-to-End Stream Probing & Badge Pipeline

```
+-------------------------------------------------------------------------------+
|                   EXTENDED STREAM PROBING & BADGES PIPELINE                   |
|                                                                               |
|  Media File (MKV / WebM / MP4 / MOV / FLAC / MP3)                             |
|       │                                                                       |
|       ▼  IFileSystem::readRange(0, 256 KiB) [+ tail 256 KiB if MP4 moov]      |
|  [Tier 1: BuiltinMediaProbe (libs/MediaCore)]                                 |
|   • EBML (MKV): Tracks -> TrackEntry (Video+Colour+DV, Audio+Ch, Subtitle)    |
|   • ISO BMFF (MP4): moov -> trak -> mdhd/hdlr/stsd (colr,hvcC,av1C,dvcC,ac-3) |
|   • Strict bounds: kMaxBoxDepth=16, kMaxStreamsPerKind=64, 0 std::regex       |
|       │                                                                       |
|       ▼  TechInfo (legacy fields + videoBitDepth/hdrFormat + audio/sub list)  |
|  [Tier 1: MediaBadgeFormatter (libs/MediaCore)]  (noexcept 0-heap helpers)    |
|   • Badges: [4K] [DV|HDR10+|HDR10|HLG] [10-bit] [HEVC] [TrueHD 7.1] [EN/EL]   |
|   • fillRenameMeta() -> RenameMetadata (${hdr}, ${bitdepth}, ${audiocodec},   |
|                         ${audiochannels}, ${audiolangs}, ${sublangs})         |
|   • NfoCodec <fileinfo><streamdetails> read/write (optional, additive)        |
|       │                                                                       |
|       ├───────────────────────┬────────────────────────┐                      |
|       ▼                       ▼                        ▼                      |
|  [tfm-cli]               [tfm-tui]                [FileManagerQt + tfm-gui]   |
|  • `tfm-cli probe`       • Colored badge strip    • MovieTableModel &         |
|    (table / --json)        in Movies/Files view     MediaFilesModel Badges    |
|  • `rename --probe`      • Detail footer tracks   • BadgeDelegate pill paint  |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Component Dependencies

```mermaid
flowchart TD
    FS["IFileSystem::readRange()"] --> PROBE["BuiltinMediaProbe (EBML + ISO BMFF)"]
    PROBE --> TECH["TechInfo (HdrFormat, AudioStreamInfo[], SubtitleStreamInfo[])"]
    TECH --> BADGE["MediaBadgeFormatter (0-heap noexcept classifiers)"]
    TECH --> NFO["NfoCodec (<fileinfo><streamdetails>)"]
    BADGE --> RENAME["RenamerEngine (${hdr}, ${bitdepth}, ${audiocodec}, ${audiochannels}, ${audiolangs}, ${sublangs})"]
    BADGE --> CLI["tfm-cli probe & rename --probe"]
    BADGE --> TUI["tfm-tui TrueColor Badge Strip"]
    BADGE --> QT["MovieTableModel / MediaFilesModel + BadgeDelegate"]
```

---

## 3. Data Model & API Design (Tier 1)

### 3.1 `libs/MediaCore/MediaValueObjects.h` & `MediaEntities.h`

Add strongly-typed stream metadata structs while keeping all existing `TechInfo` fields intact:

```cpp
enum class HdrFormat : std::uint8_t {
    Sdr = 0U,
    Hdr10,       ///< SMPTE ST 2084 (PQ) + BT.2020.
    Hdr10Plus,   ///< PQ + SMPTE ST 2094-40 dynamic metadata.
    Hlg,         ///< ARIB STD-B67 Hybrid Log-Gamma.
    DolbyVision  ///< dvcC / dvvC / Matroska BlockAdditionMapping.
};

struct AudioStreamInfo final {
    std::string codec{};       ///< Raw or canonical codec (e.g. "A_TRUEHD", "ec-3").
    std::string language{};    ///< Normalized ISO 639-2/BCP-47 lowercase (e.g. "eng", "ell").
    std::string title{};       ///< Optional track name (capped at 128 bytes).
    std::uint32_t sampleRateHz{0U};
    std::uint32_t bitrateKbps{0U};
    std::uint8_t channels{0U};
    bool isDefault{false};
    bool isForced{false};
    bool hasAtmos{false};
};

struct SubtitleStreamInfo final {
    std::string codec{};       ///< e.g. "S_TEXT/UTF8", "S_HDMV/PGS", "tx3g".
    std::string language{};    ///< Normalized lowercase language code.
    std::string title{};       ///< Optional track name (capped at 128 bytes).
    bool isDefault{false};
    bool isForced{false};
    bool isHearingImpaired{false};
};
```

Extend `TechInfo` additively:
- `std::uint8_t videoBitDepth{0U};` (`8`, `10`, `12`, or `0` if unknown)
- `HdrFormat hdrFormat{HdrFormat::Sdr};`
- `std::vector<AudioStreamInfo> audioStreams{};`
- `std::vector<SubtitleStreamInfo> subtitleStreams{};`

### 3.2 `libs/MediaCore/MediaBadgeFormatter.{h,cpp}`

Zero-heap `noexcept` classification primitives (CERT ERR55-CPP) plus formatted badge list builder:

```cpp
enum class BadgeCategory : std::uint8_t {
    Resolution = 0U, ///< 4K, 1440p, 1080p, 720p, 576p, 480p, SD
    DynamicRange,    ///< DV, HDR10+, HDR10, HLG, 10-bit, 12-bit
    VideoCodec,      ///< AV1, HEVC, AVC, VP9, MPEG2
    AudioCodec,      ///< Atmos, TrueHD, DTS-HD, DTS, EAC3, AC3, Opus, FLAC, AAC, MP3
    AudioChannels,   ///< 7.1, 5.1, 2.1, 2.0, 1.0
    AudioLanguage,   ///< EN, EL, JA, FR, ...
    SubtitleCount    ///< SUB: EN, EL (or SUB: 3)
};

struct MediaBadge final {
    BadgeCategory category{BadgeCategory::Resolution};
    std::string label{};
};
```

- **Zero-heap `noexcept` static functions** (returning `std::string_view`, verified by `ZeroHeapGuard` tests):
  - `resolutionLabel(std::uint32_t width, std::uint32_t height) noexcept`
  - `hdrLabel(HdrFormat fmt) noexcept`
  - `channelLayoutLabel(std::uint8_t channels) noexcept`
  - `videoCodecLabel(std::string_view rawCodec) noexcept`
  - `audioCodecLabel(std::string_view rawCodec, bool hasAtmos = false) noexcept`
  - `shortLangLabel(std::string_view isoCode) noexcept` (maps common ISO 639-2/T/B codes like `eng`->`EN`, `ell`/`gre`->`EL`, `jpn`->`JA`, `fra`/`fre`->`FR`, `deu`/`ger`->`DE`, `spa`->`ES`, `ita`->`IT`, `por`->`PT`, `rus`->`RU`, `zho`/`chi`->`ZH`, `kor`->`KO`, `und`->`""`).
- **Allocating convenience helpers:**
  - `buildBadges(const TechInfo& info)` -> ordered `std::vector<MediaBadge>`
  - `formatBadgeSummary(const TechInfo& info)` -> compact single-line string (e.g., `"4K | HDR10 | HEVC | EAC3 5.1 | EN, EL | SUB: EN"`)
  - `fillRenameMeta(const TechInfo& info, tfm::file::RenameMetadata& ioMeta)` -> populates empty `resolution`, `codec`, `hdr`, `bitDepth`, `audioCodec`, `audioChannels`, `audioLangs`, `subLangs` without overwriting caller-supplied overrides.

---

## 4. Container Parsing Specification (`BuiltinMediaProbe`)

### 4.1 Bounded Range I/O (`BuiltinMediaProbe::probe`)
1. Query `fs.stat(path, st)` and read head chunk via `fs.readRange(path, 0U, kMaxProbeBytes, head)` (fallback to `readBytes` only if `stat` fails? No: `readRange` is implemented on both `LocalFileSystem` and `MockFileSystem`).
2. Run `probeBytes(head.data(), head.size(), outInfo)`.
3. **Non-faststart MP4 tail fallback:** If container is `"mp4"` and `outInfo.durationMs == 0U && outInfo.width == 0U && outInfo.audioStreams.empty()` and `st.sizeBytes > kMaxProbeBytes`, read the last `kMaxProbeBytes` via `fs.readRange(path, st.sizeBytes - kMaxProbeBytes, kMaxProbeBytes, tail)`, scan for a valid `moov` box header in `tail`, and parse that sub-range.
4. Keep `probeBytes(data, len, outInfo)` deterministic and pure in-memory for fuzzing and unit tests.

### 4.2 Matroska / WebM (EBML) Track Extraction
Track a stack-local `MkvTrackDraft` whenever entering `TrackEntry` (`0xAE`):

| EBML Element | ID | Handling |
| :--- | :--- | :--- |
| `TrackType` | `0x83` | `1`=Video, `2`=Audio, `17`=Subtitle |
| `CodecID` | `0x86` | ASCII string (max 64 bytes) |
| `Language` | `0x22B59C` | ISO 639-2B string (default `"eng"` per Matroska spec when omitted) |
| `LanguageBCP47` | `0x22B59D` | Overrides `Language` if present (max 32 bytes) |
| `Name` | `0x536E` | Track title (max 128 bytes); checks `"SDH"`/`"CC"`/`"HI"`/`"Atmos"` tokens |
| `FlagDefault` | `0x88` | Default `true` (1) per Matroska spec |
| `FlagForced` | `0x55AA` | Default `false` (0) |
| `FlagHearingImpaired` | `0x55AB` | Sets `SubtitleStreamInfo::isHearingImpaired` |
| `Video` -> `Colour` | `0x55B0` | Descend: `BitsPerChannel` (`0x55B2`), `TransferCharacteristics` (`0x55BA`: `16`->`Hdr10`, `18`->`Hlg`), `Primaries` (`0x55BB`: `9`=BT.2020) |
| `BlockAdditionMapping` | `0x41E4` | Descend: `BlockAddIDType` (`0x41E7`) == `0x64766343` (`dvcC`) or `0x64767643` (`dvvC`) -> `HdrFormat::DolbyVision` |
| `Audio` | `0xE1` | Descend: `Channels` (`0x9F`, default 1), `SamplingFrequency` (`0xB5`, 4/8-byte IEEE float), `BitDepth` (`0x6264`) |

On exiting `TrackEntry` (`0xAE`): commit video track to `outInfo` (first video track sets `width`, `height`, `videoCodec`, `videoBitDepth`, `hdrFormat`), push audio track to `outInfo.audioStreams` (capped at `kMaxStreamsPerKind = 64`), push subtitle track to `outInfo.subtitleStreams` (capped at 64). Also mirror the default/first audio track into legacy `outInfo.audioCodec`, `outInfo.audioChannels`, and `outInfo.sampleRateHz`.

### 4.3 MP4 / MOV (ISO BMFF) Track Extraction
Track a stack-local `Mp4TrackDraft` whenever entering `trak`:

| Box FourCC | Parent | Handling |
| :--- | :--- | :--- |
| `mdhd` | `mdia` | Unpack 15-bit ISO-639-2/T language code at offset 20 (v0) or 32 (v1): 3x 5-bit letters `+ 0x60`. |
| `hdlr` | `mdia` | Handler type at payload offset 8..11: `"vide"`, `"soun"`, `"subt"`/`"sbtl"`/`"text"`. |
| `stsd` | `stbl` | Skip 8-byte FullBox header (version/flags + entry count), iterate sample entries (bounded). |
| Video entry (`avc1`/`avc3`/`hvc1`/`hev1`/`av01`/`vp09`) | `stsd` | Set `videoCodec`; extract width/height (offsets 24..27) if `tkhd` was 0; parse child boxes starting at offset 78: `colr` (`nclx` transfer=16 -> `Hdr10`, 18 -> `Hlg`), `dvcC`/`dvvC` -> `DolbyVision`, `hvcC` (byte 17 `bitDepthLumaMinus8 + 8`), `av1C` (bit depth flags), `vpcC` (bit depth nibble). |
| Audio entry (`mp4a`/`ac-3`/`ec-3`/`Opus`/`fLaC`/`dtsc`/`dtsh`/`mlpa`) | `stsd` | Set audio codec; extract `channels` (be16 at offset 16) and `sampleRateHz` (be32 >> 16 at offset 24); inspect `dec3`/`dac3` sub-box for AC-3/E-AC-3 channel/LFE/Atmos JOC flag (`complexity_index_type_a`). |
| Subtitle entry (`tx3g`/`wvtt`/`stpp`/`c608`) | `stsd` | Record subtitle track with `mdhd` language. |

---

## 5. Step-by-Step Implementation Plan

### Step 1: Extend `TechInfo` & Implement `BuiltinMediaProbe` Multi-Track Parsing
- **Files:**
  - `libs/MediaCore/MediaValueObjects.h` (`HdrFormat` enum + `toString(HdrFormat)`)
  - `libs/MediaCore/MediaEntities.h` (`AudioStreamInfo`, `SubtitleStreamInfo`, extended `TechInfo`)
  - `libs/MediaCore/BuiltinMediaProbe.h` (`kMaxStreamsPerKind = 64`)
  - `libs/MediaCore/BuiltinMediaProbe.cpp` (bounded `readRange` + MP4 tail fallback, MKV `TrackEntry`/`Colour`/`Audio`/`Subtitle`/`DolbyVision`, MP4 `mdia`/`mdhd`/`hdlr`/`stsd`/`colr`/`hvcC`/`av1C`/`dvcC`/audio/subtitle)
- **Verify:**
  - Existing `TestBuiltinMediaProbe` tests pass unchanged (characterization lock).
  - New unit tests in `tests/MediaCoreTests/TestBuiltinMediaProbe.cpp` cover synthetic MKV (4K HEVC 10-bit HDR10 + DolbyVision + TrueHD 7.1 eng + EAC3 5.1 ell + PGS/SRT subs) and MP4 (faststart + non-faststart tail `moov`, `hvcC` 10-bit, `colr` HLG/PQ, `dvcC`, `ec-3` 5.1, `tx3g` sub, packed `mdhd` language).
  - MC/DC & fuzz boundary tests: truncated boxes, depth > 16 (`DepthLimitExceeded`), > 64 tracks (capped cleanly), invalid `Language` bytes, NaN/Inf `SamplingFrequency`.

### Step 2: Implement `MediaBadgeFormatter`, `RenamerEngine` Tokens & NFO `<streamdetails>`
- **Files:**
  - `libs/MediaCore/MediaBadgeFormatter.h` & `libs/MediaCore/MediaBadgeFormatter.cpp` (new co-located pair registered in `libs/MediaCore/CMakeLists.txt`)
  - `libs/FileCore/RenamerEngine.h` & `libs/FileCore/RenamerEngine.cpp` (add `hdr`, `bitDepth`, `audioCodec`, `audioChannels`, `audioLangs`, `subLangs` to `RenameMetadata` and `${hdr}`, `${bitdepth}`, `${audiocodec}`, `${audiochannels}`, `${audiolangs}`, `${sublangs}` to `renderTemplate`)
  - `libs/MediaCore/MediaScanSettings.{h,cpp}` & `libs/MediaCore/MediaLibraryIndexer.cpp` (add opt-in `bool probeMediaOnScan{false}` to populate `MediaFile::tech` during indexing)
  - `libs/MediaCore/NfoCodec.cpp` & `docs/protocols/nfo_schema.md` (optional `<fileinfo><streamdetails>` read/write for `<video>`, `<audio>`, `<subtitle>`)
- **Verify:**
  - New `tests/MediaCoreTests/TestMediaBadgeFormatter.cpp`: zero-heap `ZeroHeapGuard` verification on all `noexcept` classifiers, full resolution/HDR/codec/channel/language matrix, `fillRenameMeta()` override preservation.
  - Extend `tests/FileCoreTests/TestRenamerEngine.cpp` with new token rendering, empty-SDR omission, and sanitization tests.
  - Extend `tests/MediaCoreTests/TestNfoCodec.cpp` with `<fileinfo><streamdetails>` round-trip test.

### Step 3: CLI, TUI & Qt6 GUI Integration
- **CLI (`apps/cli`):**
  - `CliTypes.h`, `CliParser.cpp`, `CliApp.{h,cpp}`:
    - Add `tfm-cli probe <file> [--json]` outputting container, video (resolution, codec, bit depth, HDR), audio tracks, subtitle tracks, and badge summary.
    - Add `--probe` flag to `tfm-cli rename` to auto-populate `RenameMetadata` from `BuiltinMediaProbe` + `MediaBadgeFormatter::fillRenameMeta()`.
- **TUI (`apps/tui`):**
  - `TuiApp.cpp`: Display compact TrueColor badge pills (`4K`, `HDR10`, `HEVC`, `5.1`, `EN`) in the Movies/Files detail strip using `Color.h` / `CellStyle`.
- **Tier 2 (`libs/FileManagerQt`) & Tier 3 (`apps/gui-qt`):**
  - `MovieTableModel.{h,cpp}` & `MediaFilesModel.{h,cpp}`: Add `kColBadges` column (display text = `formatBadgeSummary(tech)`, `Qt::UserRole + 1` = structured badge string list for custom painting) while preserving existing column indices (`kColTitle..kColWatched` / `kColKind..kColModified`) or appending at the end so no existing index-based tests break.
  - `apps/gui-qt/BadgeDelegate.{h,cpp}`: Lightweight `QStyledItemDelegate` painting rounded color-coded pills (`4K`/`2160p`, `DV`/`HDR10`/`HLG`, `HEVC`/`AV1`, `7.1`/`5.1`, `EN`/`EL`) adapted to Light/Dark theme.
  - `apps/gui-qt/MainWindow.{h,cpp}`: Attach `BadgeDelegate` to the Badges column of movie and media-file tables, and render a badge summary strip in the right-hand detail panel.
- **Verify:**
  - Extend `tests/CliTuiTests/TestCliParser.cpp` and `tests/CliTuiTests/TestCliApp.cpp` with `probe <file>` (text + `--json` + missing/unsupported file error) and `rename --probe`.
  - Extend `tests/FileManagerQtTests/TestFileManagerQt.cpp` to verify `MovieTableModel` and `MediaFilesModel` badge column data and `Qt::UserRole` sorting preservation.

### Step 4: Full Verification, Sanitizer & Compliance Gate
- **Checks:**
  - Full `RelWithDebInfo` build with `/W4` + `/WX` (and `-Wall -Wextra -pedantic -Werror` on Linux).
  - Full CTest suite (100% pass, including `TestFileManagerQt`).
  - MSVC ASan run on `TestMediaCore`, `TestFileCore`, `TestCliTui`, `TestFuzzRegression`.
  - All 4 static compliance scripts:
    - `verify_iwyu_cstdint.py --strict`
    - `verify_function_lengths.py libs apps tests`
    - `verify_type_conversions.py libs apps tests`
    - `verify_relative_paths.py --strict`
  - Mark item in [future_features.md](future_features.md) as *Done* once all gates pass.

---

## 6. Risk & Edge-Case Matrix

| Edge Case | Mitigation | Test Coverage |
| :--- | :--- | :--- |
| 20+ GB MKV/MP4 probed during scan | `IFileSystem::readRange()` capped at 256 KiB head (+ 256 KiB tail for MP4) | `MockFileSystem` large-offset range test |
| Crafted deeply nested EBML/MP4 boxes | `depth > kMaxBoxDepth (16)` inside recursive parsers | `TestBuiltinMediaProbe` + `TestFuzzRegression` |
| Track-bomb container (10,000 tracks) | `kMaxStreamsPerKind = 64` hard cap per stream type | Synthetic 100-track EBML/MP4 test |
| Non-faststart MP4 (`moov` at EOF) | Bounded tail `readRange()` scan for `moov` box | Synthetic `ftyp` + `mdat` + trailing `moov` test |
| Missing `Language` in MKV TrackEntry | Default to `"eng"` per Matroska specification | MKV default-language test |
| Non-ASCII / NUL bytes in track names | Strip control bytes, cap title at 128 bytes, ASCII-only `toLowerAscii` | Malformed track-name fuzz test |
| Heap allocation in `noexcept` badge helpers | `std::string_view` lookup tables only; verified via `ZeroHeapGuard` | `TestMediaBadgeFormatter` zero-heap test |
| Breaking existing table column indices | Append `kColBadges` as final column; preserve all existing column constants | `TestFileManagerQt` regression check |
