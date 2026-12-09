# Step 4: Media Decoder Seam & Decoders (`libs/MediaCore`) — Implementation Plan

> Parent plan: [deduplication_plan.md](deduplication_plan.md) (Step 4) | Prerequisites: [deduplication_step0_baseline.md](deduplication_step0_baseline.md), [deduplication_step1_plan.md](deduplication_step1_plan.md), [deduplication_step2_plan.md](deduplication_step2_plan.md), [deduplication_step3_plan.md](deduplication_step3_plan.md)

## 1. Objective

Bridge raw compressed media files (MP4/MKV/AVI/MOV video; MP3/FLAC/AAC/Opus/WAV audio) to the pure C++17 zero-heap `PerceptualHash` engine from Step 3 while preserving **zero Qt** and **zero mandatory build dependencies**:

1. **`IMediaDecoder` seam (`libs/MediaCore/IMediaDecoder.h`):** Abstract interface for extracting 32x32 grayscale video frames and 11,025 Hz mono `s16le` PCM audio, plus `MediaDecoderBackend` selection (`Auto`, `Ffmpeg`, `GStreamer`, `FfmpegCli`, `GStreamerCli`, `BuiltinOnly`).
2. **Programmatic In-Process C-API Backends (CMake opt-in, default `OFF`):**
   - **`NativeFfmpegDecoder`** (`-DTFM_ENABLE_FFMPEG=ON`, `TFM_HAS_FFMPEG=1`): direct `libavformat` / `libavcodec` / `libswscale` / `libswresample` decoding with RAII custom-deleter guards and zero subprocess overhead.
   - **`NativeGStreamerDecoder`** (`-DTFM_ENABLE_GSTREAMER=ON`, `TFM_HAS_GSTREAMER=1`): direct `gstreamer-1.0` / `gstreamer-app-1.0` (`appsink`) programmatic pipeline with `std::call_once` initialization and RAII `GstObject`/`GstSample` guards.
3. **Zero-Build-Dep Subprocess Pipe Fallbacks (always built):**
   - **`ProcessPipe` (`libs/MediaCore/ProcessPipe.{h,cpp}`):** Shared cross-platform POSIX (`fork`/`execvp`/`pipe`/`poll`) + Win32 (`CreateProcessW`/anonymous pipe) runner with strict argument arrays (zero shell invocation), NUL-byte rejection, wall-clock timeout, `CancelToken` kill/reap, and hard stdout byte cap.
   - **`ExternalFfmpegDecoder` & `ExternalGStreamerDecoder`:** Runtime CLI adapters invoking `ffmpeg` or `gst-launch-1.0` via `ProcessPipe`.
4. **`BuiltinWavDecoder` (`libs/MediaCore/BuiltinWavDecoder.{h,cpp}`):** Always-available pure C++17 RIFF/WAVE PCM reader supporting 8/16-bit PCM, multi-channel mono downmix, and linear resampling to 11,025 Hz via `IFileSystem::readRange()`.
5. **`MediaFingerprinter` (`libs/MediaCore/MediaFingerprinter.{h,cpp}`):** High-level orchestrator combining `IMediaDecoder` (preferring native C-API -> CLI pipe -> `BuiltinWavDecoder`) + `PerceptualHash` into compact `MediaFingerprint` records ready for Step 5 (`MediaDuplicateFinder` + SQLite v3 cache).

---

## 2. Architecture & Decoder Hierarchy

### ASCII Diagram: Native C-API + CLI Pipe + Builtin `IMediaDecoder` Architecture

```text
+-------------------------------------------------------------------------------+
|               MEDIA DECODER SEAM & FINGERPRINTER (libs/MediaCore)             |
|                     (Strictly Zero Qt; Native C-API Opt-In)                   |
|                                                                               |
|  [MediaFingerprinter]                                                         |
|   • createDecoder(backend, ffmpegPath, gstPath)                               |
|     Auto order: NativeFfmpeg -> NativeGStreamer -> ExternalFfmpeg             |
|                 -> ExternalGStreamer -> BuiltinOnly                           |
|   • fingerprintVideo(decoder, path, durationMs, cancel)                       |
|     - Computes N=16 normalized timestamps (10%..85%) -> pHash + dHash         |
|   • fingerprintAudio(fs, extDecoder, path, durationMs, cancel)                |
|     - Fast path: BuiltinWavDecoder for RIFF/WAVE via IFileSystem::readRange   |
|     - Compressed: decoder.decodeAudioPcm(11025 Hz mono) -> computeAudioFp     |
|        |                                                                      |
|        v                                                                      |
|  [IMediaDecoder Seam]                                                         |
|        |                                                                      |
|        +----------------------------+----------------------------+            |
|        | (Programmatic In-Process)  | (Runtime CLI Fallback)     | (Offline)  |
|        v                            v                            v            |
|  [NativeFfmpegDecoder]      [ExternalFfmpegDecoder]      [BuiltinWavDecoder]  |
|  • -DTFM_ENABLE_FFMPEG=ON   • ProcessPipe("ffmpeg")      • Pure C++17 WAV     |
|  • libavformat/libavcodec   • -ss + scale=32:32,gray     • 8/16-bit PCM       |
|  • sws_scale / swr_convert  • -ac 1 -ar 11025 s16le      • Linear resample    |
|  • RAII AV* deleter guards                                 to 11,025 Hz mono  |
|                             [ExternalGStreamerDecoder]                        |
|  [NativeGStreamerDecoder]   • ProcessPipe("gst-launch")                       |
|  • -DTFM_ENABLE_GSTREAMER   • decodebin -> GRAY8 32x32                        |
|  • gstreamer-1.0 + appsink  • decodebin -> S16LE 11025                        |
|  • RAII Gst* unref guards              |                                      |
|                                        v                                      |
|                             [ProcessPipe (POSIX + Win32)]                     |
|                              • argv[] / CreateProcessW (ZERO shell!)          |
|                              • Timeout + CancelToken kill/reap + byte cap     |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Backend Resolution & Decoding Flow

```mermaid
flowchart TD
    REQ["MediaFingerprinter::createDecoder(backend)"] --> B{"MediaDecoderBackend"}

    B -->|Auto| N1{"TFM_HAS_FFMPEG?"}
    N1 -->|Yes| NF["NativeFfmpegDecoder (libav* in-process)"]
    N1 -->|No| N2{"TFM_HAS_GSTREAMER?"}
    N2 -->|Yes| NG["NativeGStreamerDecoder (GStreamer appsink)"]
    N2 -->|No| C1{"ffmpeg in PATH?"}
    C1 -->|Yes| EF["ExternalFfmpegDecoder (ProcessPipe)"]
    C1 -->|No| C2{"gst-launch-1.0 in PATH?"}
    C2 -->|Yes| EG["ExternalGStreamerDecoder (ProcessPipe)"]
    C2 -->|No| NONE["nullptr (BuiltinWavDecoder + Metadata Fallback)"]

    B -->|Ffmpeg| F1{"TFM_HAS_FFMPEG?"}
    F1 -->|Yes| NF
    F1 -->|No| EF

    B -->|GStreamer| G1{"TFM_HAS_GSTREAMER?"}
    G1 -->|Yes| NG
    G1 -->|No| EG

    B -->|FfmpegCli| EF
    B -->|GStreamerCli| EG
    B -->|BuiltinOnly| NONE
```

---

## 3. Detailed File-by-File Design

### 3.1 CMake Opt-In Options (`CMakeLists.txt`, `cmake/Dependencies.cmake`, `libs/MediaCore/CMakeLists.txt`)
- Root `CMakeLists.txt`:
  - `option(TFM_ENABLE_FFMPEG "Enable programmatic in-process FFmpeg (libav*) decoder" OFF)`
  - `option(TFM_ENABLE_GSTREAMER "Enable programmatic in-process GStreamer (appsink) decoder" OFF)`
- `cmake/Dependencies.cmake`:
  - When `TFM_ENABLE_FFMPEG=ON`: `find_package(PkgConfig REQUIRED)` -> `pkg_check_modules(TFM_FFMPEG REQUIRED IMPORTED_TARGET libavformat libavcodec libavutil libswscale libswresample)`.
  - When `TFM_ENABLE_GSTREAMER=ON`: `find_package(PkgConfig REQUIRED)` -> `pkg_check_modules(TFM_GSTREAMER REQUIRED IMPORTED_TARGET gstreamer-1.0 gstreamer-app-1.0)`.
- `libs/MediaCore/CMakeLists.txt`:
  - Link `PkgConfig::TFM_FFMPEG` (`PRIVATE`, `TFM_HAS_FFMPEG=1` `PUBLIC`) and/or `PkgConfig::TFM_GSTREAMER` (`PRIVATE`, `TFM_HAS_GSTREAMER=1` `PUBLIC`).
  - Third-party include paths remain `SYSTEM` (`IMPORTED_TARGET`) so C library headers never trigger `-Werror`.

### 3.2 `libs/MediaCore/IMediaDecoder.h`
- `enum class MediaDecoderBackend : std::uint8_t { Auto = 0U, Ffmpeg, GStreamer, FfmpegCli, GStreamerCli, BuiltinOnly };`
- `enum class DecodeError : std::uint8_t { Ok = 0U, Unavailable, UnsupportedFormat, IoError, MalformedStream, Timeout, Canceled, OutputLimitExceeded };`
- `enum class MediaFpKind : std::uint8_t { VideoPhash = 2U, AudioSubband = 3U };` *(aligned with SQLite schema v3 `fp_kind`)*
- `struct VideoFrame32 final { std::uint64_t timestampMs{0U}; std::array<std::uint8_t, kVideoHashPixels> gray{}; };`
- `struct AudioPcmBuffer final { std::uint32_t sampleRateHz{kAudioSampleRateHz}; std::uint64_t durationMs{0U}; std::vector<std::int16_t> samples{}; };`
- `class IMediaDecoder`:
  - `[[nodiscard]] virtual bool isAvailable() const noexcept = 0;`
  - `[[nodiscard]] virtual std::string_view backendName() const noexcept = 0;`
  - `[[nodiscard]] virtual DecodeError decodeVideoFrames(std::string_view path, const std::vector<std::uint64_t>& timestampsMs, const tfm::file::CancelToken& cancel, std::vector<VideoFrame32>& outFrames) const = 0;`
  - `[[nodiscard]] virtual DecodeError decodeAudioPcm(std::string_view path, std::uint32_t maxDurationSec, const tfm::file::CancelToken& cancel, AudioPcmBuffer& outPcm) const = 0;`
- `noexcept` zero-heap helpers: `decoderBackendName()`, `parseDecoderBackend()`.

### 3.3 `libs/MediaCore/NativeFfmpegDecoder.{h,cpp}` (Programmatic `libav*`)
- Always compiles (when `TFM_HAS_FFMPEG` is not defined, `isAvailable()` returns `false` and decode methods return `DecodeError::Unavailable` cleanly — zero `#ifdef` clutter for callers!).
- When `TFM_HAS_FFMPEG=1`:
  - RAII deleter structs (`AvFormatDeleter`, `AvCodecCtxDeleter`, `AvFrameDeleter`, `AvPacketDeleter`, `SwsDeleter`, `SwrDeleter`) wrapped in `std::unique_ptr` (zero raw `new`/`delete`, zero leaks).
  - Rejects paths containing NUL bytes (`'\0'`).
  - **Video (`decodeVideoFrames`):**
    - `avformat_open_input` -> `avformat_find_stream_info` -> `av_find_best_stream(AVMEDIA_TYPE_VIDEO)`.
    - For each `tsMs` in `timestampsMs`: check `cancel.isCanceled()`, `av_seek_frame(fmt, streamIdx, targetPts, AVSEEK_FLAG_BACKWARD)`, flush codec buffers (`avcodec_flush_buffers`), read packets (bounded by `kMaxPacketsPerSeek = 512U` to prevent runaway decode on corrupt files), convert decoded `AVFrame` via `sws_scale` to `AV_PIX_FMT_GRAY8` `32x32` into `VideoFrame32::gray`.
  - **Audio (`decodeAudioPcm`):**
    - `avformat_open_input` -> `av_find_best_stream(AVMEDIA_TYPE_AUDIO)`.
    - Configure `SwrContext` (`AV_CH_LAYOUT_MONO`, `AV_SAMPLE_FMT_S16`, `11025 Hz`) -> loop packets checking `cancel.isCanceled()`, resample into `outPcm.samples`, stop cleanly once `maxDurationSec * 11025U` samples collected.

### 3.4 `libs/MediaCore/NativeGStreamerDecoder.{h,cpp}` (Programmatic `GStreamer 1.0`)
- Always compiles (when `TFM_HAS_GSTREAMER` is not defined, `isAvailable()` returns `false` and decode methods return `DecodeError::Unavailable`).
- When `TFM_HAS_GSTREAMER=1`:
  - Thread-safe one-time `std::call_once` invoking `gst_init(nullptr, nullptr)`.
  - RAII `GstElementGuard` (sets `GST_STATE_NULL` + `gst_object_unref`), `GstSampleGuard`, `GstMapGuard` (zero leaks, zero raw `new`/`delete`).
  - Rejects paths containing NUL bytes (`'\0'`).
  - **Video (`decodeVideoFrames`):**
    - Programmatically builds `filesrc` -> `decodebin` -> `videoconvert` -> `videoscale` -> `capsfilter(video/x-raw,format=GRAY8,width=32,height=32)` -> `appsink(sync=false, max-buffers=2)` (connecting `decodebin` `pad-added` dynamically with `g_signal_connect` — never passes raw path strings through `gst_parse_launch` to prevent pipeline-injection!).
    - Transitions to `GST_STATE_PAUSED`, seeks to each `tsMs * GST_MSECOND` via `gst_element_seek_simple(..., GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_KEY_UNIT)`, pulls preroll/sample via `gst_app_sink_try_pull_preroll` / `gst_app_sink_try_pull_sample` with bounded timeout & `CancelToken` checks, copies exact `1024` bytes into `VideoFrame32::gray`.
  - **Audio (`decodeAudioPcm`):**
    - Programmatically builds `filesrc` -> `decodebin` -> `audioconvert` -> `audioresample` -> `capsfilter(audio/x-raw,format=S16LE,channels=1,rate=11025)` -> `appsink(sync=false, max-buffers=8)`.
    - Pulls buffers in a loop checking `cancel.isCanceled()` and timeout, converting little-endian `s16le` bytes into `outPcm.samples`, stopping cleanly at `maxDurationSec * 11025U` samples.

### 3.5 `libs/MediaCore/ProcessPipe.{h,cpp}`, `BuiltinWavDecoder.{h,cpp}`, `ExternalFfmpegDecoder.{h,cpp}`, `ExternalGStreamerDecoder.{h,cpp}`, `MediaFingerprinter.{h,cpp}`
- **`ProcessPipe`:** Safe POSIX (`fork`/`execvp`/`pipe`/`poll`) + Win32 (`CreateProcessW`/anonymous pipe) runner with zero shell invocation, timeout, `CancelToken`, and `stopOnCap` support.
- **`BuiltinWavDecoder`:** Pure C++17 RIFF/WAVE PCM reader via `IFileSystem::readRange()` (8/16-bit PCM, multi-channel mono downmix, linear resample to `11,025 Hz`, strict chunk bounds).
- **`ExternalFfmpegDecoder` & `ExternalGStreamerDecoder`:** Runtime CLI pipe fallbacks via `ProcessPipe`.
- **`MediaFingerprinter`:** `sampleTimestamps()`, `createDecoder()`, `fingerprintVideo()`, `fingerprintAudio()`.

---

## 4. CMake & Test Matrix

### Test Cases (`tests/MediaCoreTests/TestMediaFingerprinter.cpp`)

| Test Case | Coverage Focus |
| :--- | :--- |
| `BuiltinWavDecoderResamplesStereo44kAndMatchesMono11k` | Pure offline WAV 44.1 kHz stereo vs 11.025 kHz mono (0.6x gain + silence) -> end-to-end `MediaFingerprinter::fingerprintAudio` matches (`bestBer <= 0.20f`). |
| `BuiltinWavDecoderRejectsMalformedTruncatedAndOverflowChunks` | Truncated headers, non-PCM format tags, 0 channels/rate, 24-bit unsupported depth, `0xFFFFFFFF` chunk overflow, missing `data` chunk. |
| `MediaFingerprinterVideoAndAudioMockFaultInjection` | Mock `IMediaDecoder` injecting `Unavailable`, `Timeout`, `Canceled`, `IoError`, and synthetic frames; `sampleTimestamps()` boundaries; `decoderBackendName`/`parseDecoderBackend` MC/DC vectors. |
| `ProcessPipeRejectsNulArgsAndEnforcesCaps` | NUL-byte argument rejection, empty `argv`, missing executable `Unavailable`. |
| `LiveCliDecodersAudioAndVideoSmokeTest` | Generates real temp `.wav` (and tiny synthetic video via `ffmpeg` if present) and verifies `ExternalFfmpegDecoder` & `ExternalGStreamerDecoder` produce matching perceptual fingerprints. |
| `LiveNativeFfmpegAndGStreamerDecodersSmokeTest` | When built with `-DTFM_ENABLE_FFMPEG=ON` and/or `-DTFM_ENABLE_GSTREAMER=ON`, verifies `NativeFfmpegDecoder` and `NativeGStreamerDecoder` decode real audio & video in-process and produce fingerprints matching the CLI/WAV reference! |

---

## 5. Verifiable Execution Steps (`Step -> verify: [check]`)

| Substep | Action | Verification Check |
| :--- | :--- | :--- |
| **4.1** | Add `TFM_ENABLE_FFMPEG` & `TFM_ENABLE_GSTREAMER` CMake options in `CMakeLists.txt` and `cmake/Dependencies.cmake`; create `IMediaDecoder.h`, `ProcessPipe.{h,cpp}`, `BuiltinWavDecoder.{h,cpp}`. | Default build (both flags `OFF`) compiles with zero warnings and zero new build deps. |
| **4.2** | Create `NativeFfmpegDecoder.{h,cpp}`, `NativeGStreamerDecoder.{h,cpp}`, `ExternalFfmpegDecoder.{h,cpp}`, `ExternalGStreamerDecoder.{h,cpp}`, `MediaFingerprinter.{h,cpp}` and register in `libs/MediaCore/CMakeLists.txt`. | Compiles cleanly with flags `OFF` AND with `-DTFM_ENABLE_FFMPEG=ON -DTFM_ENABLE_GSTREAMER=ON` under `-Werror`. |
| **4.3** | Create `tests/MediaCoreTests/TestMediaFingerprinter.cpp` and register in `tests/MediaCoreTests/CMakeLists.txt`. | All tests pass in default build AND in native FFmpeg + GStreamer build (`build-media-native`). |
| **4.4** | Run full Core CTest (`build`), native FFmpeg+GStreamer CTest (`build-media-native`), Qt6 CTest (`build-qt`), Clang ASan `TestMediaCore`, and static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`). | 100% green across all builds, sanitizers, and static compliance checks. |
