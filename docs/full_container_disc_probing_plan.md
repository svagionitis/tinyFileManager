# Full Container & Disc Probing (FFmpeg + GStreamer, Programmatic & CLI + Builtin) — Implementation Plan

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [protocols/catalog_schema.md](protocols/catalog_schema.md)

---

## 1. Scope & Goals

Close the Media Probing gap identified in [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) (`Section 2.6`) while maintaining **Tier 1 zero-Qt**, **cross-platform Windows/Linux**, **zero `std::regex`**, and **optional native library** invariants:

1. **Full Container Coverage:** MP4/MOV, MKV/WebM, **AVI**, **MPEG-TS / M2TS**, **WMV / ASF**, **FLV**, and **ISO / BDMV / VIDEO_TS** optical disc structures.
2. **Rich Technical Metadata (`TechInfo`):**
   - Frame rate (`frameRateFps`, e.g. `23.976`, `25.0`, `29.97`, `59.94`, `60.0`)
   - Overall container bitrate (`overallBitrateKbps`)
   - Display aspect ratio (`aspectRatio`, e.g. `1.778`, `2.39`, `1.333`)
   - 3D stereoscopic format (`Stereo3DFormat`: `None`, `Sbs`, `Tab`, `FrameSequential`, `Anaglyph`, `Mvc`)
   - Optical disc structure (`DiscFormat`: `None`, `Bdmv`, `VideoTs`, `IsoImage`, plus resolved `discMainStream`)
3. **Dual-Engine, Dual-Mode Backend Matrix (FFmpeg + GStreamer, Both Programmatic & Non-Programmatic CLI):**
   - **Programmatic FFmpeg (`NativeFfmpegProbe`):** In-process `libavformat` / `libavcodec` / `libavutil` (`TFM_ENABLE_FFMPEG`).
   - **Non-Programmatic FFmpeg (`ExternalFfmpegProbe`):** Subprocess `ffprobe -print_format json` via `ProcessPipe` + bounded `ConfigJsonReader`.
   - **Programmatic GStreamer (`NativeGStreamerProbe`):** In-process `GstDiscoverer` (`libgstpbutils-1.0`, `TFM_ENABLE_GSTREAMER`).
   - **Non-Programmatic GStreamer (`ExternalGStreamerProbe`):** Subprocess `gst-discoverer-1.0 -v` via `ProcessPipe` + bounded line parser.
   - **Zero-Dependency Builtin Fallback (`BuiltinMediaProbe`):** Extended binary header parser covering MP4, MKV, AVI, FLV, WMV/ASF, TS/M2TS, and ISO 9660/UDF — works offline, in unit tests on `MockFileSystem`, and when neither FFmpeg nor GStreamer is installed.

---

## 2. Architecture & Backend Cascade

### ASCII Architecture Diagram

```text
+-------------------------------------------------------------------------------+
|                    MULTI-BACKEND MEDIA & DISC PROBE ENGINE                    |
|                                                                               |
|  [Callers: MediaLibraryIndexer / FileManagerController / tfm-cli probe]       |
|        |                                                                      |
|        v                                                                      |
|  [CompositeMediaProbe (IMediaProbe)]  <-- MediaProbeBackend enum              |
|        |                                                                      |
|        +--> [DiscProbeHelper]                                                 |
|        |      • BDMV/   -> resolve largest BDMV/STREAM/*.m2ts (+ SSIF -> MVC) |
|        |      • VIDEO_TS/ -> resolve main VTS_XX_1.VOB title set              |
|        |      • *.iso   -> detect ISO 9660 / UDF signature                    |
|        |                                                                      |
|        +--> Backend Cascade (Auto mode, or explicit backend selection):       |
|               1. NativeFfmpegProbe     (Programmatic: libavformat/libavcodec) |
|               2. NativeGStreamerProbe  (Programmatic: GstDiscoverer pbutils)  |
|               3. ExternalFfmpegProbe   (CLI: ffprobe JSON via ProcessPipe)    |
|               4. ExternalGStreamerProbe(CLI: gst-discoverer-1.0 ProcessPipe)  |
|               5. BuiltinMediaProbe     (Zero-dep binary headers: MP4/MKV/AVI/ |
|                                         FLV/WMV/TS/M2TS/ISO)                  |
|        |                                                                      |
|        v                                                                      |
|  [TechInfo Post-Normalizer]                                                   |
|    • Compute DAR from (width/height) if missing                               |
|    • Compute overallBitrateKbps from (fileSize * 8 / durationMs) if missing   |
|    • Preserve DiscFormat / discMainStream / SSIF MVC 3D flags                 |
+-------------------------------------------------------------------------------+
```

### Mermaid Architecture Diagram

```mermaid
flowchart TD
    CALL["Indexer / Controller / tfm-cli probe"] --> COMP["CompositeMediaProbe"]
    COMP --> DISC["DiscProbeHelper<br/>(BDMV / VIDEO_TS / ISO)"]
    DISC --> MODE{"MediaProbeBackend"}

    MODE -->|Auto / NativeFfmpeg| NFF["NativeFfmpegProbe<br/>(libavformat in-process)"]
    MODE -->|Auto / NativeGStreamer| NGS["NativeGStreamerProbe<br/>(GstDiscoverer in-process)"]
    MODE -->|Auto / ExternalFfmpeg| EFF["ExternalFfmpegProbe<br/>(ffprobe JSON subprocess)"]
    MODE -->|Auto / ExternalGStreamer| EGS["ExternalGStreamerProbe<br/>(gst-discoverer-1.0 subprocess)"]
    MODE -->|Auto / BuiltinOnly| BI["BuiltinMediaProbe<br/>(MP4/MKV/AVI/FLV/WMV/TS/ISO)"]

    NFF & NGS & EFF & EGS & BI --> NORM["TechInfo Post-Normalizer<br/>(FPS, DAR, Bitrate, 3D, Disc)"]
    NORM --> OUT["TechInfo + MediaBadgeFormatter"]
```

---

## 3. Domain Model & Serialization Extensions

### 3.1 New Enums (`libs/MediaCore/MediaValueObjects.h`)

- **`Stereo3DFormat : std::uint8_t`:**
  - `None = 0U`, `Sbs` (Side-by-Side), `Tab` (Top-and-Bottom / Over-Under), `FrameSequential`, `Anaglyph`, `Mvc` (Blu-ray 3D H.264 MVC).
- **`DiscFormat : std::uint8_t`:**
  - `None = 0U`, `Bdmv` (Blu-ray folder), `VideoTs` (DVD folder), `IsoImage` (ISO 9660 / UDF image).
- **`MediaProbeBackend : std::uint8_t`** (in `IMediaProbe.h`):
  - `Auto = 0U`, `NativeFfmpeg`, `NativeGStreamer`, `ExternalFfmpeg`, `ExternalGStreamer`, `BuiltinOnly`.

### 3.2 Extended `TechInfo` (`libs/MediaCore/MediaEntities.h`)

Additively extend `TechInfo` with default-initialized fields (zero breaking changes):
- `double frameRateFps{0.0};` — Video frame rate in frames per second (finite, `>= 0.0`).
- `std::uint32_t overallBitrateKbps{0U};` — Overall container bitrate in kbps.
- `double aspectRatio{0.0};` — Display Aspect Ratio (DAR, e.g. `1.778`, `2.39`).
- `Stereo3DFormat stereo3D{Stereo3DFormat::None};` — Stereoscopic 3D layout.
- `DiscFormat discFormat{DiscFormat::None};` — Optical disc container format.
- `std::string discMainStream{};` — Resolved main stream path inside `BDMV` / `VIDEO_TS` (empty for single files).

### 3.3 `MediaBadgeFormatter` & `CatalogSnapshotCodec` (`TFMSNAP1`)
- Add `stereo3DLabel(Stereo3DFormat)` (`"3D MVC"`, `"3D SBS"`, `"3D TAB"`, `"3D"`, `""`) and `discLabel(DiscFormat)` (`"BDMV"`, `"DVD"`, `"ISO"`, `""`) as `noexcept` zero-heap helpers in [MediaBadgeFormatter.h](../libs/MediaCore/MediaBadgeFormatter.h).
- Persist the 6 new `TechInfo` fields in `CatalogSnapshotCodec` (`TFMSNAP1` version bump `1 -> 2` with v1 reader compatibility or updated spec in [catalog_schema.md](protocols/catalog_schema.md)).

---

## 4. Detailed Backend Specifications

### 4.1 `BuiltinMediaProbe` Container Extensions (`libs/MediaCore/BuiltinMediaProbe.{h,cpp}`)
All parsers operate on bounded byte buffers (`kMaxProbeBytes = 256 KiB`), explicit `static_cast` conversions (CERT INT31-C), zero `std::regex`, and internal recursion depth caps (`<= 16`):

| Container | Detection Signature | Extracted Fields |
| :--- | :--- | :--- |
| **MP4 / MOV** (existing + enhanced) | `ftyp` / `moov` | Add `frameRateFps` (`stts` sample delta), `aspectRatio` (`pasp` SAR * width / height), `overallBitrateKbps`. |
| **MKV / WebM** (existing + enhanced) | `0x1A 0x45 0xDF 0xA3` (EBML) | Add `frameRateFps` (`DefaultDuration` `0x23E383`), `aspectRatio` (`DisplayWidth`/`DisplayHeight` `0x54B0`/`0x54BA`), `StereoMode` (`0x53B8` -> `Stereo3DFormat`), `overallBitrateKbps`. |
| **AVI** | `RIFF` + 4B size + `AVI ` | `avih` (`dwMicroSecPerFrame` -> `frameRateFps`, `dwTotalFrames` -> `durationMs`, `dwWidth`/`dwHeight`, `dwMaxBytesPerSec` -> `overallBitrateKbps`); `strh`/`strf` (`vids` FourCC, `auds` channels & sample rate). |
| **FLV** | `FLV\x01` + flags | AMF0 `onMetaData` script tag: `duration`, `width`, `height`, `framerate`, `videodatarate`, `audiodatarate`, `videocodecid`, `audiocodecid`, `audiosamplerate`, `stereo`. |
| **WMV / ASF** | 16-byte ASF Header Object GUID `30 26 B2 75 ...` | File Properties Object (`playDuration`, `maxBitrate`); Stream Properties Objects (`Video Media` width/height/FourCC, `Audio Media` channels/sampleRate/codec). |
| **MPEG-TS / M2TS** | Repeated `0x47` sync bytes at stride `188` (TS) or `192` at offset `4` (BDAV M2TS) | PAT (`PID 0`) -> PMT stream table: video stream type (`0x1B` H.264, `0x24` HEVC, `0x02` MPEG-2, `0x20` MVC -> `Stereo3DFormat::Mvc`) + audio stream types (`0x81` AC-3, `0x82` DTS, `0x83` TrueHD, `0x84` E-AC-3, `0x0F` AAC). |
| **ISO 9660 / UDF** | `CD001` or `BEA01`/`NSR02`/`NSR03` at offset `0x8001` (read via bounded `IFileSystem::readRange()`) | `container = "iso"`, `discFormat = DiscFormat::IsoImage`. |

### 4.2 `DiscProbeHelper` (`libs/MediaCore/DiscProbeHelper.{h,cpp}`)
- Pure `IFileSystem` logic (testable on `MockFileSystem` and `LocalFileSystem`, zero path traversal):
  - **`BDMV`:** Checks `<path>/BDMV/STREAM` (or `<path>/STREAM` if caller passed `BDMV/`). Finds largest `.m2ts` stream as `discMainStream`, sets `discFormat = DiscFormat::Bdmv`, and checks `<path>/BDMV/STREAM/SSIF` non-empty -> sets `stereo3D = Stereo3DFormat::Mvc`.
  - **`VIDEO_TS`:** Checks `<path>/VIDEO_TS` (or `<path>` ending in `VIDEO_TS`). Selects largest `VTS_XX_1.VOB` (skipping `VIDEO_TS.VOB` and `*_0.VOB` menus), sets `discFormat = DiscFormat::VideoTs` and `discMainStream`.
  - **`.iso`:** Detects `.iso` extension or ISO 9660/UDF signature at `0x8001` via bounded `readRange()`.

### 4.3 Programmatic FFmpeg (`libs/MediaCore/NativeFfmpegProbe.{h,cpp}`)
- Implements `IMediaProbe` + `isAvailable()` + `backendName() == "native-ffmpeg"`.
- Under `#if defined(TFM_HAS_FFMPEG)`:
  - Opens container via `avformat_open_input()` with RAII `AVFormatContext` deleter (no raw `delete`).
  - Calls `avformat_find_stream_info()`.
  - Extracts `format_name`, `duration` (`AV_TIME_BASE`), `bit_rate` -> `overallBitrateKbps`.
  - Iterates `nb_streams` (bounded by `kMaxStreamsPerKind`):
    - **Video:** `codec_id` name, `width`, `height`, `avg_frame_rate` / `r_frame_rate` -> `frameRateFps`, `av_guess_sample_aspect_ratio()` -> DAR `aspectRatio`, pixel format bit depth, HDR (`color_trc` PQ/HLG, `AV_PKT_DATA_DOVI_CONF`, `AV_PKT_DATA_DYNAMIC_HDR10_PLUS`), 3D (`AV_PKT_DATA_STEREO3D` -> `Stereo3DFormat`).
    - **Audio:** codec, language metadata tag, title, `sample_rate`, `bit_rate`, channel count, disposition (`default`, `forced`), Atmos detection.
    - **Subtitle:** codec, language, title, disposition (`default`, `forced`, `hearing_impaired`).
- When `TFM_HAS_FFMPEG` is not defined: compiles cleanly as an unavailable stub returning `ProbeError::UnsupportedFormat`.

### 4.4 Non-Programmatic FFmpeg (`libs/MediaCore/ExternalFfmpegProbe.{h,cpp}`)
- Implements `IMediaProbe` + `isAvailable()` + `backendName() == "ffprobe"` + static `parseFfprobeJson(std::string_view jsonText, TechInfo& outInfo)` (directly unit-testable on canned `ffprobe` JSON fixtures without requiring `ffprobe` installed!).
- Resolves binary path from optional `AppConfig::ffmpegPath` sibling `ffprobe(.exe)` or `ProcessPipe::findExecutable("ffprobe")`.
- Executes argv-only (zero shell):
  `ffprobe -v quiet -print_format json -show_format -show_streams <path>`
  with bounded stdout capture (`512 KiB`) and timeout (`15s`).
- Parses JSON strictly via `ConfigJsonReader` (zero `std::regex`, depth `<= 16`), extracting `format` (`format_name`, `duration`, `bit_rate`) and `streams[]` (`codec_type`, `codec_name`, `width`, `height`, `avg_frame_rate`, `r_frame_rate`, `display_aspect_ratio`, `sample_aspect_ratio`, `pix_fmt`, `color_transfer`, `side_data_list` for Dolby Vision / HDR10+ / `Stereo 3D`, `channels`, `sample_rate`, `tags.language`, `tags.title`, `disposition`).

### 4.5 Programmatic GStreamer (`libs/MediaCore/NativeGStreamerProbe.{h,cpp}`)
- Implements `IMediaProbe` + `isAvailable()` + `backendName() == "native-gstreamer"`.
- Under `#if defined(TFM_HAS_GSTREAMER)`:
  - Links `gstreamer-pbutils-1.0` (`<gst/pbutils/pbutils.h>`).
  - Initializes GStreamer once (`std::call_once`), creates `GstDiscoverer` with 15s timeout, converts file path to `file://` URI (`gst_filename_to_uri()`), calls `gst_discoverer_discover_uri()` with RAII `GObject`/`GstCaps` unref guards.
  - Extracts `gst_discoverer_info_get_duration()`, container caps name, `GstDiscovererVideoInfo` (`width`, `height`, `framerate_num/denom`, `par_num/denom` -> DAR, `bitrate`, `depth`, caps `multiview-mode` -> `Stereo3DFormat`, `colorimetry` -> `HdrFormat`), `GstDiscovererAudioInfo` (`channels`, `sample_rate`, `bitrate`, `language`), and `GstDiscovererSubtitleInfo` (`language`, caps codec).
- When `TFM_HAS_GSTREAMER` is not defined: compiles cleanly as an unavailable stub.

### 4.6 Non-Programmatic GStreamer (`libs/MediaCore/ExternalGStreamerProbe.{h,cpp}`)
- Implements `IMediaProbe` + `isAvailable()` + `backendName() == "gst-discoverer"` + static `parseDiscovererOutput(std::string_view text, TechInfo& outInfo)` (directly unit-testable on canned `gst-discoverer-1.0` output fixtures!).
- Resolves binary path from `AppConfig::gstreamerPath` sibling `gst-discoverer-1.0(.exe)` or `ProcessPipe::findExecutable("gst-discoverer-1.0")`.
- Executes argv-only: `gst-discoverer-1.0 -v <path>` with bounded stdout (`512 KiB`) and 15s timeout.
- Parses structured sections (`Topology:`, `container:`, `video:`, `audio:`, `subtitles:`, `Properties:`, `Duration:`, `Width:`, `Height:`, `Frame rate:`, `Pixel aspect ratio:`, `Bitrate:`, `Channels:`, `Sample rate:`, `Language code:`, `multiview-mode`) with a hand-written bounded line parser (zero `std::regex`).

### 4.7 `CompositeMediaProbe` (`libs/MediaCore/CompositeMediaProbe.{h,cpp}`)
- Owns all 5 probe backends behind `IMediaProbe`, configured by `MediaProbeBackend` and optional custom binary paths (`ffprobePath`, `gstDiscovererPath`).
- Resolves `BDMV` / `VIDEO_TS` disc folders via `DiscProbeHelper` before delegating the resolved main stream to the active backend cascade.
- Applies `TechInfo` post-normalization (computes `aspectRatio` from `width / height` if zero, computes `overallBitrateKbps` from file size and `durationMs` if zero, merges SSIF `Stereo3DFormat::Mvc` and `DiscFormat`).
- Provides `parseProbeBackend(slug, out)` and `probeBackendName(backend)` (`noexcept`, zero-heap).

---

## 5. Step-by-Step Implementation Plan

### Step 1: Domain Model, Badges & CMake Discovery
- Add `Stereo3DFormat` and `DiscFormat` to [MediaValueObjects.h](../libs/MediaCore/MediaValueObjects.h) and `MediaProbeBackend` to [IMediaProbe.h](../libs/MediaCore/IMediaProbe.h).
- Extend `TechInfo` in [MediaEntities.h](../libs/MediaCore/MediaEntities.h) with `frameRateFps`, `overallBitrateKbps`, `aspectRatio`, `stereo3D`, `discFormat`, `discMainStream`.
- Add `stereo3DLabel()` and `discLabel()` to [MediaBadgeFormatter.h](../libs/MediaCore/MediaBadgeFormatter.h) & `.cpp` and emit 3D/disc badges in `buildBadges()`.
- Update `cmake/FindMediaDeps.cmake` to also locate `gstreamer-pbutils-1.0` when `TFM_ENABLE_GSTREAMER=ON`.
- Update `CatalogSnapshotCodec` (`TFMSNAP1`) and [catalog_schema.md](protocols/catalog_schema.md) to persist the new `TechInfo` fields cleanly.
- **Verify:** `MediaCore` builds cleanly with zero warnings; existing `TestBuiltinMediaProbe` and `TestMediaBadgeFormatter` pass unchanged.

### Step 2: Extend `BuiltinMediaProbe` & Add `DiscProbeHelper`
- Add AVI, FLV, WMV/ASF, MPEG-TS/M2TS, and ISO 9660/UDF header parsers + MP4/MKV FPS/DAR/3D/bitrate extraction to [BuiltinMediaProbe.cpp](../libs/MediaCore/BuiltinMediaProbe.cpp).
- Create co-located `libs/MediaCore/DiscProbeHelper.h` and `libs/MediaCore/DiscProbeHelper.cpp` for `BDMV` (+ `SSIF` MVC 3D) and `VIDEO_TS` resolution.
- **Verify:** Synthetic binary header tests for AVI, FLV, WMV, TS, M2TS, ISO, BDMV, and VIDEO_TS pass on `MockFileSystem`.

### Step 3: Implement Programmatic & CLI FFmpeg Probes (`NativeFfmpegProbe`, `ExternalFfmpegProbe`)
- Create `libs/MediaCore/NativeFfmpegProbe.{h,cpp}` (`TFM_HAS_FFMPEG` guarded, RAII deleters).
- Create `libs/MediaCore/ExternalFfmpegProbe.{h,cpp}` (`ProcessPipe` + `ConfigJsonReader` `parseFfprobeJson()`).
- **Verify:** Compiles cleanly both with and without `TFM_HAS_FFMPEG`; canned `ffprobe` JSON fixture tests pass (including HDR, Atmos, 3D SBS/TAB/MVC, rational FPS `24000/1001`, DAR `16:9`, malformed JSON rejection).

### Step 4: Implement Programmatic & CLI GStreamer Probes (`NativeGStreamerProbe`, `ExternalGStreamerProbe`)
- Create `libs/MediaCore/NativeGStreamerProbe.{h,cpp}` (`TFM_HAS_GSTREAMER` guarded, `GstDiscoverer` with RAII unref guards).
- Create `libs/MediaCore/ExternalGStreamerProbe.{h,cpp}` (`ProcessPipe` + `parseDiscovererOutput()`).
- **Verify:** Compiles cleanly both with and without `TFM_HAS_GSTREAMER`; canned `gst-discoverer-1.0 -v` fixture tests pass (including `multiview-mode=side-by-side`, rational FPS, PAR->DAR, audio/subtitle tracks, malformed text rejection).

### Step 5: Implement `CompositeMediaProbe`, Config & CLI Wiring
- Create `libs/MediaCore/CompositeMediaProbe.{h,cpp}` orchestrating `DiscProbeHelper` + 5-backend cascade + `TechInfo` post-normalization.
- Register all new `.h`/`.cpp` files in `libs/MediaCore/CMakeLists.txt`.
- Wire `probeBackend` into `AppConfig` (`config.json`), `MediaLibraryIndexer` (optional probe seam), and `tfm-cli probe <path> [--backend <slug>]`.
- Update [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) Section 2.6 to record full container & disc probing as implemented.
- **Verify:** `TestMediaCore`, `TestCliTui`, and `TestFileManagerQt` compile and pass.

### Step 6: Edge-Case, Fuzz/Malformed, MC/DC & Regression Unit Tests
- Add `tests/MediaCoreTests/TestFullMediaProbing.cpp` (registered in `tests/MediaCoreTests/CMakeLists.txt`):
  - **Builtin binary containers:** valid + truncated + overflowing + zero-size headers for AVI, FLV, WMV/ASF, MPEG-TS (188 B), BDAV M2TS (192 B + MVC 3D), ISO 9660/UDF, and MKV `StereoMode` + `DefaultDuration`.
  - **Disc folder resolution:** `BDMV/STREAM/` largest `.m2ts` selection + `SSIF/` MVC 3D flag, `VIDEO_TS/VTS_01_1.VOB` skipping `VIDEO_TS.VOB` / `VTS_01_0.VOB`, empty/missing disc folder error handling.
  - **FFprobe JSON parser:** full multi-stream JSON (4K HDR10+/DV, Atmos, 3D SBS/TAB, `24000/1001` FPS, `16:9` DAR, `overallBitrateKbps`), unknown fields, malformed/truncated/deep (`> 16`) JSON rejection.
  - **GStreamer Discoverer text parser:** full `gst-discoverer-1.0 -v` output (`multiview-mode`, `Frame rate: 24000/1001`, `Pixel aspect ratio: 1/1`, audio/subtitle streams), truncated/empty output rejection.
  - **Composite cascade & live-smoke test:** explicit `BuiltinOnly`, fallback from unavailable native stub -> CLI -> Builtin, and optional live probe verification when `ffprobe` or `gst-discoverer-1.0` is present on `PATH`.
  - **Zero-heap badge tests:** `stereo3DLabel()`, `discLabel()`, `probeBackendName()`, `parseProbeBackend()` verified under `ZeroHeapGuard`.
- **Verify:** Full `RelWithDebInfo` build (0 warnings), full CTest suite (100% pass), and all 4 static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`).

---

## 6. Affected Files Summary

| File | Action | Purpose |
| :--- | :--- | :--- |
| `libs/MediaCore/MediaValueObjects.h` | Modify | Add `Stereo3DFormat`, `DiscFormat` |
| `libs/MediaCore/IMediaProbe.h` | Modify | Add `MediaProbeBackend` |
| `libs/MediaCore/MediaEntities.h` | Modify | Extend `TechInfo` (FPS, overallBitrate, DAR, 3D, disc) |
| `libs/MediaCore/MediaBadgeFormatter.{h,cpp}` | Modify | Add `stereo3DLabel`, `discLabel` & badge emission |
| `libs/MediaCore/CatalogSnapshotCodec.cpp` | Modify | Persist extended `TechInfo` fields |
| `libs/MediaCore/BuiltinMediaProbe.{h,cpp}` | Modify | Add AVI, FLV, WMV/ASF, TS/M2TS, ISO & MP4/MKV FPS/DAR/3D |
| `libs/MediaCore/DiscProbeHelper.{h,cpp}` | Create | `BDMV` (+ `SSIF` MVC) and `VIDEO_TS` main-stream resolver |
| `libs/MediaCore/NativeFfmpegProbe.{h,cpp}` | Create | Programmatic `libavformat`/`libavcodec` probe |
| `libs/MediaCore/ExternalFfmpegProbe.{h,cpp}` | Create | CLI `ffprobe` JSON subprocess probe + parser |
| `libs/MediaCore/NativeGStreamerProbe.{h,cpp}` | Create | Programmatic `GstDiscoverer` (`libgstpbutils-1.0`) probe |
| `libs/MediaCore/ExternalGStreamerProbe.{h,cpp}` | Create | CLI `gst-discoverer-1.0` subprocess probe + parser |
| `libs/MediaCore/CompositeMediaProbe.{h,cpp}` | Create | 5-backend cascade, disc resolution & post-normalization |
| `libs/MediaCore/AppConfig.{h,cpp}` | Modify | Persist `probeBackend` preference in `config.json` |
| `libs/MediaCore/CMakeLists.txt` & `cmake/FindMediaDeps.cmake` | Modify | Register new files & discover `gstreamer-pbutils-1.0` |
| `apps/cli/CliParser.{h,cpp}` & `apps/cli/CliApp.cpp` | Modify | Add `tfm-cli probe <path> [--backend <slug>]` |
| `tests/MediaCoreTests/TestFullMediaProbing.cpp` | Create | Container, disc, ffprobe JSON, GStreamer text & cascade tests |
| `tests/MediaCoreTests/CMakeLists.txt` | Modify | Register `TestFullMediaProbing.cpp` |
| `docs/protocols/catalog_schema.md` | Modify | Document extended `TechInfo` fields in `TFMSNAP1` |
| `docs/tinymediamanager_gap_analysis.md` | Modify | Mark Full Container & Disc Probing as implemented |
