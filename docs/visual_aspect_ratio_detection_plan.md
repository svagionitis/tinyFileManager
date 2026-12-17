# Visual Aspect Ratio Detection (FFmpeg & GStreamer — Programmatic & CLI) — Implementation Plan

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [full_container_disc_probing_plan.md](full_container_disc_probing_plan.md)

---

## 1. Motivation & Goals

Container headers (`width x height` + SAR) frequently report **16:9 (1920x1080 or 3840x2160)** even when a Blu-ray or WEB-DL file contains hard-encoded black letterbox bars (e.g., 2.39:1 Scope inside 1920x1080) or pillarbox bars (4:3 inside 16:9).

Matching **tinyMediaManager**'s visual aspect-ratio detector and `tinyFileManager`'s dual-engine media architecture, this plan implements `AspectRatioDetector` in Tier 1 (`libs/MediaCore`, zero-Qt, zero `std::regex`, cross-platform Windows/Linux) with **four interchangeable backends** across both **FFmpeg** and **GStreamer** (both **programmatic in-process** and **non-programmatic CLI subprocess**):

| Backend (`AspectDetectBackend`) | Engine | Mode | Mechanism |
| :--- | :--- | :--- | :--- |
| **`NativeFfmpeg`** | FFmpeg | **Programmatic** (in-process) | `libavformat` + `libavcodec` + `libswscale` (`TFM_HAS_FFMPEG`) seeks to interior timestamps, extracts 8-bit luma plane (`GRAY8` / Y-plane), and runs `scanLumaFrame()`. |
| **`NativeGStreamer`** | GStreamer | **Programmatic** (in-process) | `gstreamer-1.0` + `appsink` (`TFM_HAS_GSTREAMER`) seeks to interior timestamps, pulls `video/x-raw,format=GRAY8` samples, and runs `scanLumaFrame()`. |
| **`ExternalFfmpeg`** | FFmpeg | **Non-programmatic** (CLI) | `ProcessPipe` (`mergeStderr=true`) invokes `ffmpeg -ss T -i <path> -frames:v N -vf cropdetect=... -f null -` and parses `crop=W:H:X:Y` via `parseCropDetectLog()`. |
| **`ExternalGStreamer`** | GStreamer | **Non-programmatic** (CLI) | `ProcessPipe` (`stopOnCap=true`) invokes `gst-launch-1.0 -q filesrc ... ! decodebin ! videoconvert ! videoscale ! video/x-raw,format=GRAY8,width=320,height=180 ! fdsink fd=1` and runs `scanLumaFrame()` on each captured frame, scaling back to source dimensions. |

---

## 2. Architecture & Pipeline

### ASCII Architecture Diagram

```text
+-------------------------------------------------------------------------------+
|               VISUAL ASPECT RATIO DETECTION (4-BACKEND CASCADE)               |
|                                                                               |
|  Input: videoPath + TechInfo (durationMs, width, height, SAR) + Options       |
|        |                                                                      |
|        v                                                                      |
|  [1. Multi-Point Timestamp Planner]                                           |
|        • Fast (3 pts) / Balanced (5 pts: 15%..85%) / Thorough (9 pts)         |
|        |                                                                      |
|        v                                                                      |
|  [2. Backend Cascade (AspectDetectBackend::Auto or Explicit)]                 |
|        +-- 1. NativeFfmpeg     (in-process libav* -> GRAY8 -> scanLumaFrame)  |
|        +-- 2. NativeGStreamer  (in-process appsink -> GRAY8 -> scanLumaFrame) |
|        +-- 3. ExternalFfmpeg   (CLI ffmpeg -vf cropdetect -> parseLog)        |
|        +-- 4. ExternalGStreamer(CLI gst-launch-1.0 GRAY8 -> scanLumaFrame)    |
|        |                                                                      |
|        v                                                                      |
|  [3. Consensus Aggregator & Cinema Ratio Snapper]                             |
|        • Rejects all-black / degenerate samples (< 10% frame area)            |
|        • Computes consensus active crop (W, H, X, Y) + SAR-adjusted DAR       |
|        • Detects hasLetterbox, hasPillarbox, and IMAX isVariableAspect        |
|        • Snaps within +/-3% to canonical cinema ratio (e.g. 2.39:1)           |
|        |                                                                      |
|        v                                                                      |
|  Output: AspectRatioResult (crop, rawDAR, snappedDAR, label, flags, backend)  |
+-------------------------------------------------------------------------------+
```

### Mermaid Architecture Diagram

```mermaid
flowchart TD
    IN["Video Path + TechInfo + AspectDetectOpts"] --> TS["Plan Interior Sample Timestamps<br/>(Fast 3 / Balanced 5 / Thorough 9)"]
    TS --> MODE{"AspectDetectBackend"}

    MODE -->|Auto / NativeFfmpeg| NFF["NativeFfmpeg<br/>(libav* -> GRAY8 -> scanLumaFrame)"]
    MODE -->|Auto / NativeGStreamer| NGS["NativeGStreamer<br/>(appsink -> GRAY8 -> scanLumaFrame)"]
    MODE -->|Auto / ExternalFfmpeg| EFF["ExternalFfmpeg<br/>(ffmpeg -vf cropdetect, mergeStderr=true)"]
    MODE -->|Auto / ExternalGStreamer| EGS["ExternalGStreamer<br/>(gst-launch-1.0 GRAY8 -> scanLumaFrame)"]

    NFF & NGS & EGS --> AGG["aggregateSamples()"]
    EFF --> PARSE["parseCropDetectLog() (0 regex)"] --> AGG
    AGG --> SNAP["snapAspectRatio() (+/-3% Cinema Table)"]
    SNAP --> OUT["AspectRatioResult<br/>(crop, rawDAR, snappedDAR, letterbox/pillarbox/IMAX)"]
```

---

## 3. Core Types & APIs

### 3.1 `ProcessPipeOpts::mergeStderr` (`libs/MediaCore/ProcessPipe.{h,cpp}`)
- Add additive flag `bool mergeStderr{false};` to `ProcessPipeOpts`.
- When `mergeStderr == true`:
  - **Windows (`Win32`):** set `si.hStdError = writePipe.get()` in `CreateProcessW()`.
  - **Linux (`POSIX`):** `dup2(pipefd[1], STDERR_FILENO)` in the forked child.
- Default remains `false` so all existing callers remain 100% unchanged.

### 3.2 `AspectRatioDetector` (`libs/MediaCore/AspectRatioDetector.{h,cpp}`)

```cpp
enum class AspectDetectBackend : std::uint8_t {
    Auto = 0U,         ///< NativeFfmpeg -> NativeGStreamer -> ExternalFfmpeg -> ExternalGStreamer.
    NativeFfmpeg,      ///< Programmatic in-process libavformat/libavcodec/libswscale.
    NativeGStreamer,   ///< Programmatic in-process GStreamer appsink GRAY8.
    ExternalFfmpeg,    ///< Non-programmatic CLI `ffmpeg -vf cropdetect`.
    ExternalGStreamer  ///< Non-programmatic CLI `gst-launch-1.0` GRAY8 fdsink.
};

enum class AspectDetectMode : std::uint8_t {
    Fast = 0U,   ///< 3 sample points (20%, 50%, 80%).
    Balanced,    ///< 5 sample points (15%, 35%, 55%, 75%, 85%).
    Thorough     ///< 9 sample points (10%..90%) for IMAX aspect-switch detection.
};

enum class AspectDetectError : std::uint8_t {
    Ok = 0U,
    Unavailable,
    IoError,
    NoValidSamples,
    Timeout,
    Canceled
};

struct CropRect final {
    std::uint32_t x{0U};
    std::uint32_t y{0U};
    std::uint32_t width{0U};
    std::uint32_t height{0U};
};

struct AspectDetectOpts final {
    AspectDetectBackend backend{AspectDetectBackend::Auto};
    AspectDetectMode mode{AspectDetectMode::Balanced};
    std::uint8_t lumaLimit{24U};           ///< Black-bar luma threshold [0..255].
    std::uint8_t roundMultiple{2U};        ///< Crop dimension rounding multiple (default 2).
    std::uint32_t timeoutPerSampleMs{8000U};
    double snapTolerance{0.03};            ///< +/-3% tolerance for canonical cinema snapping.
    std::string ffmpegBinary{};            ///< Optional explicit ffmpeg(.exe) path.
    std::string gstLaunchBinary{};         ///< Optional explicit gst-launch-1.0(.exe) path.
};

struct AspectRatioResult final {
    CropRect activeCrop{};
    std::uint32_t sourceWidth{0U};
    std::uint32_t sourceHeight{0U};
    double rawAspectRatio{0.0};
    double snappedAspectRatio{0.0};
    std::string aspectLabel{};             ///< Canonical label (e.g. "2.39:1", "1.85:1", "1.78:1").
    std::string backendUsed{};             ///< Backend slug that produced the result.
    std::size_t samplesCollected{0U};
    std::size_t validSamples{0U};
    bool hasLetterbox{false};
    bool hasPillarbox{false};
    bool isVariableAspect{false};          ///< True when multi-ratio (IMAX) frames detected.
};
```

Key static methods (all function names `< 30` chars, zero `std::regex`, `[[nodiscard]]`):
- `detect(fs, path, probeInfo, opts, cancel, outResult)` -> `AspectDetectError` (unified 4-backend cascade or explicit backend).
- `planTimestamps(durationMs, mode)` -> `std::vector<std::uint64_t>`
- `parseCropDetectLog(logText, outSamples)` -> `std::size_t` (bounded zero-`std::regex` FFmpeg `cropdetect` stderr parser).
- `scanLumaFrame(gray, w, h, limit, round, outCrop)` -> `bool` (`noexcept`, zero-heap in-process black-bar bounding-box scanner used by `NativeFfmpeg`, `NativeGStreamer`, and `ExternalGStreamer`).
- `scanRawGrayFrames(rawBytes, len, frameW, frameH, srcW, srcH, limit, round, outSamples)` -> `std::size_t` (slices multi-frame raw `GRAY8` buffer from `gst-launch-1.0` and scales each detected crop to `srcW x srcH`).
- `snapAspectRatio(rawDar, tolerance, outLabel)` -> `double` (`noexcept`, zero-heap canonical cinema table: `1.33`, `1.37`, `1.66`, `1.78`, `1.85`, `2.00`, `2.20`, `2.35`, `2.39`, `2.40`, `2.76`).
- `aggregateSamples(samples, srcW, srcH, sar, snapTol, outResult)` -> `AspectDetectError` (filters dark/degenerate frames `< 10%` area, computes consensus crop, detects letterbox/pillarbox/IMAX variable aspect, snaps DAR).
- `aspectBackendName(backend)` & `parseAspectBackend(text, outBackend)` (`noexcept`, zero-heap).

---

## 4. Step-by-Step Implementation Plan

### Step 1: Add `mergeStderr` to `ProcessPipe` (`libs/MediaCore/ProcessPipe.{h,cpp}`)
- Add `bool mergeStderr{false};` to `ProcessPipeOpts` in [ProcessPipe.h](../libs/MediaCore/ProcessPipe.h).
- Wire `mergeStderr` on both Win32 (`CreateProcessW` `hStdError`) and POSIX (`dup2(pipefd[1], STDERR_FILENO)`) in [ProcessPipe.cpp](../libs/MediaCore/ProcessPipe.cpp).
- **Verify:** Existing `TestMediaFingerprinter` and `TestFullMediaProbing` pass unchanged.

### Step 2: Implement `AspectRatioDetector` (`libs/MediaCore/AspectRatioDetector.{h,cpp}`)
- Create co-located `libs/MediaCore/AspectRatioDetector.h` and `libs/MediaCore/AspectRatioDetector.cpp`.
- Implement:
  - Core shared algorithms: `planTimestamps()`, `parseCropDetectLog()`, `scanLumaFrame()` (`noexcept`, zero-heap), `scanRawGrayFrames()`, `snapAspectRatio()` (`noexcept`, zero-heap), `aggregateSamples()`, `aspectBackendName()`, `parseAspectBackend()`.
  - **Programmatic FFmpeg (`detectNativeFfmpeg`):** guarded by `#if defined(TFM_HAS_FFMPEG)`, RAII deleters for `AVFormatContext` / `AVCodecContext` / `AVFrame` / `AVPacket` / `SwsContext`, seeks to planned timestamps, extracts `GRAY8` luma, calls `scanLumaFrame()`.
  - **Programmatic GStreamer (`detectNativeGStreamer`):** guarded by `#if defined(TFM_HAS_GSTREAMER)`, RAII unref guards, builds `filesrc ! decodebin ! videoconvert ! video/x-raw,format=GRAY8 ! appsink`, seeks to planned timestamps, maps `GstBuffer`, calls `scanLumaFrame()`.
  - **CLI FFmpeg (`detectExternalFfmpeg`):** runs `ffmpeg -hide_banner -ss <sec> -i <path> -frames:v <N> -vf cropdetect=limit=<L>:round=<R>:reset=0 -an -sn -dn -f null -` via `runProcessPipe()` with `mergeStderr = true`, parses stderr with `parseCropDetectLog()`.
  - **CLI GStreamer (`detectExternalGStreamer`):** runs `gst-launch-1.0 -q filesrc location=<path> ! decodebin ! videoconvert ! videoscale ! video/x-raw,format=GRAY8,width=320,height=180 ! fdsink fd=1` via `runProcessPipe()` with `stopOnCap = true`, runs `scanRawGrayFrames()`.
  - **Unified `detect()`:** runs explicit backend or `Auto` cascade (`NativeFfmpeg -> NativeGStreamer -> ExternalFfmpeg -> ExternalGStreamer`).
- Register `AspectRatioDetector.h` and `AspectRatioDetector.cpp` in [libs/MediaCore/CMakeLists.txt](../libs/MediaCore/CMakeLists.txt).
- **Verify:** Compiles cleanly both with and without `TFM_HAS_FFMPEG` / `TFM_HAS_GSTREAMER`, zero Qt dependencies, zero `std::regex`, strict `<cstdint>`/`<cstddef>` IWYU, all function names `< 30` chars.

### Step 3: Add Edge-Case, Zero-Heap, MC/DC & Regression Unit Tests (`tests/MediaCoreTests/TestAspectRatioDetector.cpp`)
- Create `tests/MediaCoreTests/TestAspectRatioDetector.cpp` and register in [tests/MediaCoreTests/CMakeLists.txt](../tests/MediaCoreTests/CMakeLists.txt):
  1. **FFmpeg `cropdetect` log parser:** multi-line stderr fixture with 2.39:1 letterbox (`crop=1920:800:0:140`), dark opening frame (`crop=16:16:0:0`), and malformed/negative/truncated lines.
  2. **Programmatic / GStreamer `GRAY8` luma scanner (`scanLumaFrame` & `scanRawGrayFrames`):**
     - Synthetic 16:9 frame with 2.39:1 letterbox bars, 4:3 pillarbox bars, all-black frame (returns `false`), full-frame content, multi-frame `320x180` `GRAY8` stream scaled back to `1920x1080`, `nullptr`/zero-dim guard, and `ZeroHeapGuard` (`allocCount() == 0U`).
  3. **Canonical cinema snapping & backend slugs under `ZeroHeapGuard`:**
     - `1.33`, `1.78`, `1.85`, `2.39`, `2.76` exact + near-matches, non-matching odd ratio (`1.50`), `NaN`/`Inf`/`<= 0.0`, and `parseAspectBackend()` / `aspectBackendName()` round-trips (`0` heap allocations).
  4. **Consensus aggregation, SAR, letterbox/pillarbox & IMAX variable-aspect detection:**
     - Letterbox (`1920x800` in `1920x1080` -> `2.39:1`, `hasLetterbox == true`), pillarbox (`1440x1080` in `1920x1080` -> `1.33:1`, `hasPillarbox == true`), anamorphic DVD (`720x480`, SAR `32/27` -> `1.78:1`), IMAX mixed (`1920x800` + `1920x1080` -> `isVariableAspect == true`).
  5. **Cancellation, missing file & unavailable backend guards:**
     - Pre-canceled `CancelToken` -> `AspectDetectError::Canceled`.
     - Missing file -> `AspectDetectError::IoError`.
     - Explicit unavailable backend (`NativeFfmpeg` / `NativeGStreamer` when stubs, or nonexistent CLI binary) -> `AspectDetectError::Unavailable`.

### Step 4: Update Documentation & Run Full Verification Gate
- Update [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) Section 2.6 (`Visual Aspect Ratio Detection`) to mark as implemented with a relative link to [visual_aspect_ratio_detection_plan.md](visual_aspect_ratio_detection_plan.md).
- Build full `RelWithDebInfo` across all targets (0 warnings, 0 errors).
- Run full CTest suite (`220+` tests, 100% pass).
- Run all 4 static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`).

---

## 5. Affected Files Summary

| File | Action | Purpose |
| :--- | :--- | :--- |
| `libs/MediaCore/ProcessPipe.{h,cpp}` | Modify | Add additive `mergeStderr` option (Win32 + POSIX) |
| `libs/MediaCore/AspectRatioDetector.{h,cpp}` | Create | 4-backend (FFmpeg & GStreamer, programmatic & CLI) visual aspect ratio detector |
| `libs/MediaCore/CMakeLists.txt` | Modify | Register `AspectRatioDetector.{h,cpp}` |
| `tests/MediaCoreTests/TestAspectRatioDetector.cpp` | Create | Unit, edge-case, zero-heap, MC/DC & IMAX variable-aspect tests |
| `tests/MediaCoreTests/CMakeLists.txt` | Modify | Register `TestAspectRatioDetector.cpp` |
| `docs/tinymediamanager_gap_analysis.md` | Modify | Mark Visual Aspect Ratio Detection as implemented |
| `docs/visual_aspect_ratio_detection_plan.md` | Create | Detailed implementation plan |
