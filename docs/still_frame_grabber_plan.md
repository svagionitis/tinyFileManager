# Still / Thumb Frame-Grabber (FFmpeg & GStreamer — Programmatic & CLI) — Implementation Plan

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [full_container_disc_probing_plan.md](full_container_disc_probing_plan.md) | [visual_aspect_ratio_detection_plan.md](visual_aspect_ratio_detection_plan.md)

---

## 1. Motivation & Goals

When scrapers lack episode thumbnails or local extrafanart (home videos, niche TV episodes, offline libraries), **tinyMediaManager** (`FFmpeg.createStill()`) extracts local JPEG/PNG stills directly from the video file at interior timestamps.

Matching `tinyFileManager`'s Tier 1 pure-C++17 architecture (zero-Qt, zero `std::regex`, cross-platform Windows/Linux, atomic `IFileSystem::writeAtomic()` persistence), this plan implements `StillFrameGrabber` in `libs/MediaCore` across **all four backends** (**FFmpeg** and **GStreamer**, both **programmatic in-process** and **CLI subprocess**):

| Backend (`StillGrabBackend`) | Engine | Mode | Mechanism |
| :--- | :--- | :--- | :--- |
| **`NativeFfmpeg`** | FFmpeg | **Programmatic** (in-process) | `libavformat` + `libavcodec` + `libswscale` (`TFM_HAS_FFMPEG`) seeks to `timestampMs`, decodes frame, scales to fit `maxWidth x maxHeight`, encodes in-memory to JPEG (`AV_CODEC_ID_MJPEG`) or PNG (`AV_CODEC_ID_PNG`), validates magic bytes, and writes atomically via `IFileSystem`. |
| **`NativeGStreamer`** | GStreamer | **Programmatic** (in-process) | `gstreamer-1.0` + `appsink` (`TFM_HAS_GSTREAMER`) builds `filesrc ! decodebin ! videoconvert ! videoscale ! <jpegenc|pngenc> ! appsink`, seeks to `timestampMs`, pulls encoded buffer, validates magic bytes, and writes atomically via `IFileSystem`. |
| **`ExternalFfmpeg`** | FFmpeg | **Non-programmatic** (CLI) | `ProcessPipe` runs `ffmpeg -hide_banner -ss <sec> -i <path> -frames:v 1 -vf scale=... -f image2pipe -vcodec <mjpeg|png> -`, validates JPEG/PNG magic bytes, and writes atomically via `IFileSystem`. |
| **`ExternalGStreamer`** | GStreamer | **Non-programmatic** (CLI) | `ProcessPipe` runs `gst-launch-1.0 -q filesrc location=<path> ! decodebin ! videoconvert ! videoscale ! <jpegenc|pngenc> ! fdsink fd=1` (`stopOnCap = true`), extracts the first complete JPEG/PNG frame, and writes atomically via `IFileSystem`. |

---

## 2. Architecture & Pipeline

### ASCII Architecture Diagram

```text
+-------------------------------------------------------------------------------+
|                 STILL / THUMB FRAME-GRABBER (4-BACKEND CASCADE)               |
|                                                                               |
|  Input: videoPath + timestampMs (or batch count) + StillGrabOpts + outputPath |
|        |                                                                      |
|        v                                                                      |
|  [1. Path & Policy Guards]                                                    |
|        • Reject empty path, NUL bytes, ".." traversal                         |
|        • Honor StillCollisionPolicy (SkipExisting vs Overwrite)               |
|        • Compute even aspect-preserving scaled dims (computeScaledDims)       |
|        |                                                                      |
|        v                                                                      |
|  [2. Backend Cascade (StillGrabBackend::Auto or Explicit)]                    |
|        +-- 1. NativeFfmpeg     (libav* decode + swscale + mjpeg/png encode)   |
|        +-- 2. NativeGStreamer  (appsink + jpegenc/pngenc preroll pull)        |
|        +-- 3. ExternalFfmpeg   (CLI ffmpeg -f image2pipe -> stdout bytes)     |
|        +-- 4. ExternalGStreamer(CLI gst-launch-1.0 jpegenc/pngenc -> fdsink)  |
|        |                                                                      |
|        v                                                                      |
|  [3. Magic Validation & Atomic Persistence]                                   |
|        • Verify JPEG (FF D8 FF) or PNG (89 50 4E 47 0D 0A 1A 0A) header       |
|        • Enforce maxImageBytes cap (<= 16 MiB)                                |
|        • Write atomically via IFileSystem::writeAtomic(outputPath, bytes)     |
+-------------------------------------------------------------------------------+
```

### Mermaid Architecture Diagram

```mermaid
flowchart TD
    IN["Video Path + Timestamp + StillGrabOpts + Output Path"] --> GUARD["Path Traversal &amp; Collision Policy Guard"]
    GUARD --> MODE{"StillGrabBackend"}

    MODE -->|Auto / NativeFfmpeg| NFF["NativeFfmpeg<br/>(libav* -> mjpeg/png)"]
    MODE -->|Auto / NativeGStreamer| NGS["NativeGStreamer<br/>(appsink -> jpegenc/pngenc)"]
    MODE -->|Auto / ExternalFfmpeg| EFF["ExternalFfmpeg<br/>(ffmpeg image2pipe)"]
    MODE -->|Auto / ExternalGStreamer| EGS["ExternalGStreamer<br/>(gst-launch-1.0 fdsink)"]

    NFF & NGS & EFF & EGS --> MAGIC["sniffImageFormat()<br/>(JPEG / PNG magic + size cap)"]
    MAGIC --> SAVE["IFileSystem::writeAtomic()"]
    SAVE --> OUT["StillGrabResult<br/>(savedPath, width, height, bytes, backendUsed)"]
```

---

## 3. Core Types & APIs (`libs/MediaCore/StillFrameGrabber.{h,cpp}`)

```cpp
enum class StillGrabBackend : std::uint8_t {
    Auto = 0U,         ///< NativeFfmpeg -> NativeGStreamer -> ExternalFfmpeg -> ExternalGStreamer.
    NativeFfmpeg,      ///< Programmatic in-process libavformat/libavcodec/libswscale.
    NativeGStreamer,   ///< Programmatic in-process GStreamer appsink + jpegenc/pngenc.
    ExternalFfmpeg,    ///< Non-programmatic CLI `ffmpeg -f image2pipe`.
    ExternalGStreamer  ///< Non-programmatic CLI `gst-launch-1.0` jpegenc/pngenc fdsink.
};

enum class StillImageFormat : std::uint8_t {
    Jpeg = 0U, ///< JPEG image (`.jpg`).
    Png        ///< Lossless PNG image (`.png`).
};

enum class StillCollisionPolicy : std::uint8_t {
    SkipExisting = 0U, ///< Return SkippedExisting if outputPath already exists.
    Overwrite          ///< Atomically replace existing file.
};

enum class StillGrabError : std::uint8_t {
    Ok = 0U,
    SkippedExisting,
    Unavailable,
    InvalidPath,
    IoError,
    MalformedImage,
    Timeout,
    Canceled
};

struct StillGrabOpts final {
    StillGrabBackend backend{StillGrabBackend::Auto};
    StillImageFormat format{StillImageFormat::Jpeg};
    StillCollisionPolicy collision{StillCollisionPolicy::Overwrite};
    std::uint32_t maxWidth{1280U};        ///< Maximum output width (0 = source width).
    std::uint32_t maxHeight{720U};        ///< Maximum output height (0 = source height).
    std::uint8_t jpegQuality{90U};        ///< JPEG quality [1..100].
    std::uint32_t timeoutMs{15000U};
    std::string ffmpegBinary{};           ///< Optional explicit ffmpeg(.exe) path.
    std::string gstLaunchBinary{};        ///< Optional explicit gst-launch-1.0(.exe) path.
};

struct StillGrabResult final {
    std::string savedPath{};
    StillImageFormat format{StillImageFormat::Jpeg};
    std::uint32_t width{0U};
    std::uint32_t height{0U};
    std::size_t bytesWritten{0U};
    std::string backendUsed{};
};
```

Key static methods (all function names `< 30` chars, zero `std::regex`, `[[nodiscard]]`):
- `grabStill(fs, videoPath, timestampMs, outputPath, opts, cancel, outResult)` -> `StillGrabError`
- `grabBatch(fs, videoPath, durationMs, count, outputDir, stem, opts, cancel, outResults)` -> `StillGrabError`
  - Plans `count` timestamps (`[1, 20]`) across `[15%, 85%]` and saves `<stem>-thumb.jpg` (when `count == 1`) or `<stem>-fanart1.jpg .. <stem>-fanartN.jpg` (when `count > 1`).
- `planStillTimestamps(durationMs, count)` -> `std::vector<std::uint64_t>`
- `computeScaledDims(srcW, srcH, maxW, maxH, outW, outH)` -> `bool` (`noexcept`, zero-heap; preserves aspect ratio, rounds to even dimensions, never upscales).
- `sniffImageFormat(data, len, outFormat)` -> `bool` (`noexcept`, zero-heap; validates JPEG `FF D8 FF` and PNG `89 50 4E 47 0D 0A 1A 0A`).
- `extractFirstImage(rawBytes, len, fmt, outImage)` -> `bool` (extracts a complete JPEG `FF D8 .. FF D9` or PNG `89 50 4E 47 .. IEND` frame from a multi-frame GStreamer `fdsink` stream).
- `scoreFrameLuma(gray, w, h, outMean, outStdDev)` -> `bool` (`noexcept`, zero-heap; evaluates brightness & contrast to skip near-black frames).
- `isSafeOutputPath(path)` -> `bool` (`noexcept`, zero-heap; rejects empty paths, NUL bytes, and `..` path traversal segments).
- `stillBackendName(backend)` & `parseStillBackend(text, outBackend)` (`noexcept`, zero-heap).

---

## 4. Step-by-Step Implementation Plan

### Step 1: Implement `StillFrameGrabber` (`libs/MediaCore/StillFrameGrabber.{h,cpp}`)
- Create co-located `libs/MediaCore/StillFrameGrabber.h` and `libs/MediaCore/StillFrameGrabber.cpp`.
- Implement all pure helpers (`planStillTimestamps`, `computeScaledDims`, `sniffImageFormat`, `extractFirstImage`, `scoreFrameLuma`, `isSafeOutputPath`, `stillBackendName`, `parseStillBackend`).
- Implement all 4 backends:
  - `NativeFfmpeg` (`#if defined(TFM_HAS_FFMPEG)`, RAII deleters, `av_seek_frame` + decode + `sws_scale` + `AV_CODEC_ID_MJPEG` / `AV_CODEC_ID_PNG` encode).
  - `NativeGStreamer` (`#if defined(TFM_HAS_GSTREAMER)`, RAII unref guards, `appsink` + `jpegenc` / `pngenc` preroll pull).
  - `ExternalFfmpeg` (`ProcessPipe` running `ffmpeg -hide_banner -ss <sec> -i <path> -frames:v 1 -vf scale=... -f image2pipe -vcodec <mjpeg|png> -`).
  - `ExternalGStreamer` (`ProcessPipe` running `gst-launch-1.0 -q filesrc ... ! decodebin ! videoconvert ! videoscale ! <jpegenc|pngenc> ! fdsink fd=1` + `extractFirstImage()`).
- Implement `grabStill()` (with `Auto` 4-backend cascade, collision policy, magic validation, atomic write) and `grabBatch()`.
- Register `StillFrameGrabber.h` and `StillFrameGrabber.cpp` in [libs/MediaCore/CMakeLists.txt](../libs/MediaCore/CMakeLists.txt).
- **Verify:** Compiles cleanly both with and without `TFM_HAS_FFMPEG` / `TFM_HAS_GSTREAMER`, zero Qt dependencies, zero `std::regex`, strict `<cstdint>`/`<cstddef>` IWYU, all function names `< 30` chars.

### Step 2: Add Edge-Case, Zero-Heap, MC/DC & Regression Unit Tests (`tests/MediaCoreTests/TestStillFrameGrabber.cpp`)
- Create `tests/MediaCoreTests/TestStillFrameGrabber.cpp` and register in [tests/MediaCoreTests/CMakeLists.txt](../tests/MediaCoreTests/CMakeLists.txt):
  1. **Zero-heap helpers (`ZeroHeapGuard`):** `computeScaledDims()` (16:9 downscale, no-upscale guard, portrait video, zero-max passthrough), `sniffImageFormat()` (JPEG, PNG, truncated/invalid), `scoreFrameLuma()` (black frame vs high-contrast frame), `isSafeOutputPath()` (`..` traversal & NUL rejection), and `stillBackendName()` / `parseStillBackend()` — all verified `0` heap allocations.
  2. **Multi-frame GStreamer `fdsink` extraction (`extractFirstImage`):**
     - Concatenated 2-frame JPEG stream (`FF D8 FF .. FF D9` + second frame) -> extracts exact first JPEG frame.
     - Concatenated 2-frame PNG stream (`89 50 4E 47 .. IEND + 4B CRC` + trailing bytes) -> extracts exact first PNG frame.
     - Truncated JPEG (missing `FF D9`) and truncated PNG (missing `IEND`) -> returns `false`.
  3. **Timestamp planner:** `count = 1` (50%), `count = 3` (15%, 50%, 85%), `count = 0` (clamped to 1), `count = 100` (clamped to 20), short duration `< 2000ms` (returns `0ms`).
  4. **Security, collision, cancellation & unavailable backend guards:**
     - Path traversal output (`/out/../evil.jpg`) -> `StillGrabError::InvalidPath`.
     - Existing output with `StillCollisionPolicy::SkipExisting` -> `StillGrabError::SkippedExisting` (preserves original file bytes).
     - Pre-canceled `CancelToken` -> `StillGrabError::Canceled`.
     - Missing video file -> `StillGrabError::IoError`.
     - Unavailable explicit CLI binary (`ExternalFfmpeg` / `ExternalGStreamer`) -> `StillGrabError::Unavailable`.

### Step 3: Update Documentation & Run Full Verification Gate
- Update [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) Section 2.6 (`FFmpeg Still / Thumb Frame-Grabber`) to mark as implemented with a relative link to [still_frame_grabber_plan.md](still_frame_grabber_plan.md).
- Build full `RelWithDebInfo` across all targets (0 warnings, 0 errors).
- Run full CTest suite (`223+` tests, 100% pass).
- Run all 4 static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`).

---

## 5. Affected Files Summary

| File | Action | Purpose |
| :--- | :--- | :--- |
| `libs/MediaCore/StillFrameGrabber.{h,cpp}` | Create | 4-backend (FFmpeg & GStreamer, programmatic & CLI) still/thumb frame-grabber |
| `libs/MediaCore/CMakeLists.txt` | Modify | Register `StillFrameGrabber.{h,cpp}` |
| `tests/MediaCoreTests/TestStillFrameGrabber.cpp` | Create | Unit, edge-case, zero-heap, MC/DC & security tests |
| `tests/MediaCoreTests/CMakeLists.txt` | Modify | Register `TestStillFrameGrabber.cpp` |
| `docs/tinymediamanager_gap_analysis.md` | Modify | Mark Still / Thumb Frame-Grabber as implemented |
| `docs/still_frame_grabber_plan.md` | Create | Detailed implementation plan |
