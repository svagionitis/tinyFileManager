# Local Speech-to-Text & Live Subtitles (`ISubtitleGenerator` + `whisper.cpp`) — Implementation Plan

> Parent roadmap: [implementation_plan.md](implementation_plan.md) | Companion: [subtitle_downloader_plan.md](subtitle_downloader_plan.md) | Dependencies: [media_dependencies_plan.md](media_dependencies_plan.md) | Enhancements: [future_features.md](future_features.md)

## 1. Objective

Provide an offline, privacy-preserving fallback whenever `ISubtitleScraper` (OpenSubtitles) finds no subtitle for a video: generate accurate timestamped `.srt` subtitles locally — and stream live caption cues incrementally — using **`whisper.cpp`** behind an abstract zero-Qt **`ISubtitleGenerator`** seam in `libs/MediaCore`.

### Design Goals
1. **Zero Mandatory Build Dependencies:** Works out of the box with zero new build-time libraries via `ExternalWhisperGenerator` (`whisper-cli` over existing `ProcessPipe`, zero shell invocation), while supporting an opt-in in-process C-API backend (`-DTFM_ENABLE_WHISPER=ON`, `TFM_HAS_WHISPER=1`) for real-time streaming callbacks without subprocess overhead.
2. **Reuse Existing `IMediaDecoder` Infrastructure:** Decodes any compressed video/audio container (MP4, MKV, AVI, MOV, WAV) into `16,000 Hz` mono `s16le` PCM using the Step 4 decoder stack (`NativeFfmpegDecoder`, `NativeGStreamerDecoder`, `ExternalFfmpegDecoder`, `ExternalGStreamerDecoder`, `BuiltinWavDecoder`).
3. **Dual Workflow (Auto Sidecar + Live Streaming Cues):**
   - **Auto Sidecar:** Generates and saves `<stem>.<lang>.auto.srt` (or `<stem>.<lang>.srt`) atomically next to the video so VLC, mpv, Kodi, and Jellyfin load it automatically.
   - **Live Caption Streaming:** Emits `SubtitleCue` callbacks as each spoken segment is decoded (per-segment callback in `NativeWhisperGenerator`, or rolling 10–15 s audio windows in `ExternalWhisperGenerator`) to power a live caption preview in Qt6 and progressive `.srt` flushing.
4. **Transcribe or Translate:** Supports all 99 Whisper languages (`en`, `el`, `es`, `fr`, `de`, `ja`, `auto`-detect) plus `--translate` (foreign speech -> English subtitles).

---

## 2. System Architecture

### ASCII Diagram: Speech-to-Text & Live Subtitle Pipeline

```text
+-------------------------------------------------------------------------------+
|       LOCAL SPEECH-TO-TEXT & LIVE SUBTITLES (libs/MediaCore, Zero Qt)         |
|                                                                               |
|  [Video / Audio File]                                                         |
|        |                                                                      |
|        v                                                                      |
|  [IMediaDecoder::decodeAudioPcmAtRate(16000 Hz, mono s16le)]                  |
|   • Native/External FFmpeg, Native/External GStreamer, or BuiltinWavDecoder   |
|        |                                                                      |
|        v                                                                      |
|  [ISubtitleGenerator Seam]                                                    |
|        |                                                                      |
|        +---------------------------------------+                              |
|        | (Opt-in C-API: -DTFM_ENABLE_WHISPER)  | (Always Built, 0 Build Deps) |
|        v                                       v                              |
|  [NativeWhisperGenerator]               [ExternalWhisperGenerator]            |
|   • whisper_init_from_file_with_params   • ProcessPipe("whisper-cli")         |
|   • whisper_full_parallel()              • Rolling chunks or full WAV16k      |
|   • new_segment_callback -> onCue()      • Strict argv[] (ZERO shell!)        |
|   • RAII WhisperContextGuard             • Timeout + CancelToken + byte cap   |
|        |                                       |                              |
|        +-------------------+-------------------+                              |
|                            v                                                  |
|  [SrtCodec (Pure C++17, Zero Regex)]                                          |
|   • formatTimestamp() (noexcept, 0-heap) -> "HH:MM:SS,mmm"                    |
|   • formatSrt() / parseSrt() (bounded <= 50,000 cues, 0 NUL bytes)            |
|                            |                                                  |
|        +-------------------+-------------------+                              |
|        v                                       v                              |
|  [Live Cue Stream Callback]             [Atomic Sidecar Save]                 |
|   • Qt6 SubtitleSearchDialog live        • IFileSystem::writeAtomic()         |
|     caption pane / overlay               • <dir>/<stem>.<lang>[.auto].srt     |
|   • TaskTracker progress + cancel        • Compatible with VLC/mpv/Kodi       |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Fallback & Streaming Execution Flow

```mermaid
flowchart TD
    REQ["Subtitle Request for Video"] --> TRY{"Try OpenSubtitles First?"}
    TRY -->|Yes| OSUB["ISubtitleScraper::searchByQuery()"]
    OSUB --> FOUND{"Found?"}
    FOUND -->|Yes| DONE1["Download & Save <stem>.<lang>.srt"]
    FOUND -->|No| ASR["Fallback to ISubtitleGenerator"]
    TRY -->|Generate Directly| ASR

    ASR --> BACK{"AsrBackend"}
    BACK -->|Auto & TFM_HAS_WHISPER| NAT["NativeWhisperGenerator (in-process C-API)"]
    BACK -->|Auto / WhisperCli| CLI["ExternalWhisperGenerator (ProcessPipe whisper-cli)"]
    BACK -->|None / Missing Model| ERR["Return AsrError::Unavailable / ModelNotFound"]

    NAT --> STREAM["Emit Live SubtitleCue via onCue() + Check CancelToken"]
    CLI --> STREAM
    STREAM --> FMT["SrtCodec::formatSrt() -> Validate Bounds & UTF-8"]
    FMT --> SAVE["IFileSystem::writeAtomic(<stem>.<lang>.auto.srt)"]
```

---

## 3. Detailed Component Design

### 3.1 `libs/MediaCore/SrtCodec.{h,cpp}` (Pure C++17, Zero Regex)

- **`struct SubtitleCue final`:**
  - `std::uint64_t startMs{0U};`
  - `std::uint64_t endMs{0U};`
  - `std::string text{};`
- **`class SrtCodec final`:**
  - `static constexpr std::size_t kMaxCues{50000U};`
  - `static constexpr std::size_t kTimestampLen{12U};` *(`HH:MM:SS,mmm`)*
  - `static void formatTimestamp(std::uint64_t ms, char (&outBuf)[kTimestampLen]) noexcept;` *(zero-heap, clamps hours at `99`)*
  - `[[nodiscard]] static bool parseTimestamp(std::string_view text, std::uint64_t& outMs) noexcept;` *(zero-heap, strict ASCII digits, accepts `,` or `.`)*
  - `[[nodiscard]] static std::string formatSrt(const std::vector<SubtitleCue>& cues);` *(strips control chars/NUL, ensures `endMs >= startMs`, skips empty text)*
  - `[[nodiscard]] static bool parseSrt(std::string_view srtText, std::vector<SubtitleCue>& outCues);` *(handles UTF-8 BOM, CRLF/LF, caps at `kMaxCues`, zero `std::regex`)*

---

### 3.2 Additive 16 kHz PCM Extraction on `IMediaDecoder` (`libs/MediaCore/IMediaDecoder.h`)

Whisper expects **16,000 Hz mono signed 16-bit PCM**. To stay 100% backward-compatible with all existing `IMediaDecoder` implementations and mocks:
- Add a default virtual method on `IMediaDecoder`:
  ```cpp
  /// @brief Decode audio as mono s16le PCM at targetSampleRateHz (e.g. 16000 Hz for ASR).
  /// @details Defaults to decoding at 11,025 Hz via decodeAudioPcm() and linearly resampling.
  [[nodiscard]] virtual DecodeError decodeAudioAtRate(
      std::string_view path,
      std::uint32_t targetSampleRateHz,
      std::uint32_t maxDurationSec,
      const tfm::file::CancelToken& cancel,
      AudioPcmBuffer& outPcm) const;
  ```
- Override in `NativeFfmpegDecoder`, `NativeGStreamerDecoder`, `ExternalFfmpegDecoder`, and `ExternalGStreamerDecoder` to request `16000 Hz` directly from the decoder (avoiding double resampling).
- Add a compact zero-dependency `writeWav16k()` helper to serialize `AudioPcmBuffer` into a bounded RIFF/WAVE file when invoking `ExternalWhisperGenerator` (`whisper-cli -f <tmp.wav>`).

---

### 3.3 `ISubtitleGenerator` & `whisper.cpp` Backends (`libs/MediaCore/`)

- **`libs/MediaCore/ISubtitleGenerator.h`:**
  - `enum class AsrBackend : std::uint8_t { Auto = 0U, WhisperNative, WhisperCli, None };`
  - `enum class AsrTaskMode : std::uint8_t { Transcribe = 0U, TranslateToEnglish };`
  - `enum class AsrError : std::uint8_t { Ok = 0U, Unavailable, ModelNotFound, DecodeFailed, ProcessFailed, Timeout, Canceled, OutputLimitExceeded, ParseError };`
  - `struct AsrOptions final`:
    - `std::string modelPath{};` *(GGML model file path, e.g. `ggml-base.bin`)*
    - `std::string language{"auto"};` *(2-letter ISO code or `"auto"`)*
    - `AsrTaskMode taskMode{AsrTaskMode::Transcribe};`
    - `std::uint32_t threads{0U};` *(`0` = auto clamped to `[1, 16]`)*
    - `std::uint32_t chunkSeconds{0U};` *(`0` = full pass; `> 0` e.g. `15` = rolling live chunks)*
    - `std::uint32_t maxDurationSec{0U};` *(`0` = full media)*
    - `std::uint32_t timeoutMs{300000U};`
  - `using CueStreamFn = std::function<void(const SubtitleCue&)>;`
  - `class ISubtitleGenerator`:
    - `[[nodiscard]] virtual bool isAvailable() const noexcept = 0;`
    - `[[nodiscard]] virtual std::string_view backendName() const noexcept = 0;`
    - `[[nodiscard]] virtual AsrError generate(const tfm::file::IFileSystem& fs, const IMediaDecoder* decoder, std::string_view mediaPath, const AsrOptions& opts, const tfm::file::CancelToken& cancel, std::vector<SubtitleCue>& outCues, CueStreamFn onCue = {}) const = 0;`
  - `noexcept` zero-heap helpers: `asrBackendName()`, `parseAsrBackend()`.

- **`libs/MediaCore/NativeWhisperGenerator.{h,cpp}`** (CMake opt-in `-DTFM_ENABLE_WHISPER=ON`, `TFM_HAS_WHISPER=1`):
  - Always compiles cleanly when `TFM_ENABLE_WHISPER=OFF` (`isAvailable() == false`, returns `AsrError::Unavailable`).
  - When `TFM_HAS_WHISPER=1`:
    - RAII `WhisperCtxGuard` calling `whisper_free()` (zero raw `new`/`delete`).
    - Converts `s16le` 16 kHz PCM samples to `std::vector<float>` normalized in `[-1.0f, 1.0f]`.
    - Configures `whisper_full_params`: `n_threads`, `language`, `translate`, `abort_callback` wired to `cancel.isCanceled()`, and `new_segment_callback` firing `onCue(cue)` in real time!

- **`libs/MediaCore/ExternalWhisperGenerator.{h,cpp}`** (always built, zero build deps):
  - Probes `whisper-cli` (or explicit configured binary path) via `ProcessPipe`.
  - Validates `modelPath` exists and contains no NUL bytes (`AsrError::ModelNotFound`).
  - Invokes `whisper-cli` with strict `argv[]` (zero shell):
    `whisper-cli -m <modelPath> -f <wavPath> -l <lang> [-tr] -t <threads> --output-srt` (or parses timestamped stdout lines `[HH:MM:SS.mmm --> HH:MM:SS.mmm] text` via zero-regex `SrtCodec::parseTimestamp()`).
  - Supports rolling chunks (`opts.chunkSeconds > 0U`): slices PCM into bounded windows, runs `whisper-cli` per window checking `cancel.isCanceled()`, shifts cue timestamps by window offset, and invokes `onCue()` live!
  - Cleans up any temporary WAV file via RAII guard on all exit paths.

- **CMake Opt-In (`CMakeLists.txt`, `cmake/Dependencies.cmake`, `libs/MediaCore/CMakeLists.txt`):**
  - `option(TFM_ENABLE_WHISPER "Enable programmatic in-process whisper.cpp ASR backend" OFF)`
  - When `ON`: `find_package(whisper CONFIG REQUIRED)` (or `pkg_check_modules(TFM_WHISPER REQUIRED IMPORTED_TARGET whisper)`), linking `PRIVATE` and defining `PUBLIC TFM_HAS_WHISPER=1`.

---

### 3.4 Tier 2 & Tier 3 Integration (`apps/cli`, `libs/FileManagerQt`, `apps/gui-qt`)

1. **CLI (`apps/cli`, zero Qt):**
   - `tfm-cli subs generate <video> --model <ggml.bin> [--lang auto|en|el] [--translate] [--backend auto|whisper|whisper-cli] [--whisper-bin <path>] [--chunk-sec <0..60>] [--overwrite] [--json]`
   - Streams progress/cues and saves `<stem>.<lang>.auto.srt` atomically alongside `<video>`.
2. **Qt6 Tier 2 (`libs/FileManagerQt`):**
   - `FileManagerController::startLiveSubGen(videoPath, modelPath, language, translate, backend)`:
     - Runs on `TaskScheduler` tracked in `TaskTracker` (with cancel support).
     - Emits `liveCueReady(qint64 startMs, qint64 endMs, const QString& text)` on the GUI thread as each cue arrives.
     - Saves `<stem>.<lang>.auto.srt` atomically on completion and emits `statusChanged()`.
3. **Qt6 Tier 3 (`apps/gui-qt`):**
   - Extend `SubtitleSearchDialog` with a **"Generate / Live Subtitles (Local Whisper)"** panel:
     - Model file selector (`ggml-*.bin`), Translate-to-English toggle, **"Generate & Stream Live"** button, and a live scrolling caption preview (`QPlainTextEdit`) updating in real time as `liveCueReady` fires.

---

## 4. Safety, Compliance & Edge-Case Test Matrix

- **Zero Qt** in `libs/MediaCore` and `apps/cli`.
- **Zero `std::regex`** in `SrtCodec` and `ExternalWhisperGenerator` output parsing.
- **Zero heap in `noexcept` fast paths:** `SrtCodec::formatTimestamp`, `SrtCodec::parseTimestamp`, `asrBackendName`, `parseAsrBackend` verified under `ZeroHeapGuard`.
- **Security bounds:** Rejects NUL bytes in paths/args, enforces `kMaxCues = 50000U`, caps subprocess stdout (`4 MiB`), enforces wall-clock timeout and cooperative `CancelToken` kill/reap, RAII cleanup of temp WAV files.

| Test Suite | Test Cases | Coverage Focus |
| :--- | :--- | :--- |
| `tests/MediaCoreTests/TestLiveSubtitles.cpp` | `SrtCodecFormatParseAndTimestampZeroHeap` | `HH:MM:SS,mmm` round-trip, `99h` clamp, UTF-8 BOM, CRLF/LF, NUL/control stripping, empty cue skip, `kMaxCues` cap, `ZeroHeapGuard` (`0` allocs). |
| `tests/MediaCoreTests/TestLiveSubtitles.cpp` | `AudioDecodeAtRateResamples16kAndWritesValidWav` | `BuiltinWavDecoder` 44.1 kHz -> 16 kHz mono resampling + RIFF/WAVE header verification. |
| `tests/MediaCoreTests/TestLiveSubtitles.cpp` | `MockGeneratorStreamsLiveCuesCancelsAndSavesAtomicSrt` | Mock `ISubtitleGenerator` streaming cues incrementally, mid-stream `CancelToken` abort, missing model -> `ModelNotFound`, unavailable backend -> `Unavailable`, atomic `.auto.srt` save. |
| `tests/MediaCoreTests/TestLiveSubtitles.cpp` | `ExternalWhisperGeneratorRejectsMissingModelAndNulArgs` | Missing model file, NUL-byte path rejection, missing `whisper-cli` -> `Unavailable`; optional live smoke test skipped cleanly when binary/model absent. |
| `tests/CliTuiTests/TestCliParser.cpp` | `ParsesSubsGenerateFlagsAndRejectsInvalidBackend` | `tfm-cli subs generate <video> --model ... --lang ... --translate --backend ...` and `UsageError` on missing `--model` or invalid `--backend`. |
| `tests/FileManagerQtTests/TestFileManagerQt.cpp` | `SubtitleSearchDialogLiveCueSignalUpdatesPreview` | Verifies `liveCueReady` signal wiring and live caption preview widget update offscreen. |

---

## 5. Verifiable Execution Steps (`Step -> verify: [check]`)

| Step | Goal & Deliverables | Verification Gate (`Step -> verify: [check]`) |
| :--- | :--- | :--- |
| **1. `SrtCodec` & `decodeAudioAtRate` (`MediaCore`)** | Implement `libs/MediaCore/SrtCodec.{h,cpp}` and backward-compatible `IMediaDecoder::decodeAudioAtRate()` + `writeWav16k()`. | `TestLiveSubtitles.cpp` SRT round-trip, BOM/CRLF/NUL, `ZeroHeapGuard`, and 16 kHz WAV tests pass. |
| **2. `ISubtitleGenerator` & Whisper Backends (`MediaCore`)** | Add `-DTFM_ENABLE_WHISPER` CMake option; implement `ISubtitleGenerator.h`, `NativeWhisperGenerator.{h,cpp}`, and `ExternalWhisperGenerator.{h,cpp}`. | Compiles cleanly with `TFM_ENABLE_WHISPER=OFF` (and `ON` when `whisper.cpp` present); all mock/fault-injection/cancellation tests pass. |
| **3. CLI & Qt6 Live Integration (`apps/cli`, `FileManagerQt`, `gui-qt`)** | Add `tfm-cli subs generate`, `FileManagerController::startLiveSubGen()` + `liveCueReady`, and live caption preview in `SubtitleSearchDialog`. | `TestCliTui` and `TestFileManagerQt` pass 100%; zero Qt in Tier 1 / CLI. |
| **4. Full Verification & Compliance Gate** | Run full CTest, ASan, `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`, and update `docs/future_features.md`. | 100% green across full CTest, sanitizers, and static compliance checks. |
