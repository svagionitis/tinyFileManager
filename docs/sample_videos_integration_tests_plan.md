# Sample Videos Integration Test Plan

Plan to wire the 5 real `ffmpeg`-generated 10-second fixtures under [tests/samples/videos/](../tests/samples/videos/README.md) into `TestMediaCore` using `LocalFileSystem` and `BuiltinMediaProbe`.

---

## 1. Architecture & Data Flow

### ASCII Diagram

```text
+-----------------------------------------------------------------------+
|              REAL-FIXTURE INTEGRATION TEST PIPELINE                   |
|                                                                       |
|  tests/samples/videos/                                                |
|    ├── sample_10s.mp4              (MP4 faststart, H.264 + AAC eng)   |
|    ├── sample_10s_nofaststart.mp4  (MP4 tail moov, H.264 + AAC eng)   |
|    ├── sample_10s.mkv              (MKV, HEVC + AC-3 eng)             |
|    ├── sample_10s.avi              (AVI, XVID + MP3)                  |
|    └── sample_10s.ts               (MPEG-TS, H.264 + AAC, 188B)       |
|                     │                                                 |
|                     ▼  TFM_SAMPLE_VIDEOS_DIR (CMake compile def)      |
|  tests/MediaCoreTests/TestBuiltinMediaProbeSamples.cpp                |
|    └── LocalFileSystem -> BuiltinMediaProbe::probe() -> TechInfo      |
|                     │                                                 |
|                     ▼                                                 |
|  CTest (TestMediaCore)                                                |
+-----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart LR
    V["tests/samples/videos/*"] --> C["CMake: TFM_SAMPLE_VIDEOS_DIR"]
    C --> T["TestBuiltinMediaProbeSamples.cpp"]
    T --> FS["LocalFileSystem"]
    FS --> P["BuiltinMediaProbe::probe()"]
    P --> A["Assert Container, Codecs, Size, Duration"]
```

---

## 2. File Changes

1. **`tests/MediaCoreTests/CMakeLists.txt`**
   - Add `TestBuiltinMediaProbeSamples.cpp` to `TestMediaCore`.
   - Pass fixture directory via `target_compile_definitions`:
     ```cmake
     target_compile_definitions(TestMediaCore PRIVATE
         TFM_SAMPLE_VIDEOS_DIR="${CMAKE_SOURCE_DIR}/tests/samples/videos"
     )
     ```
2. **`tests/MediaCoreTests/TestBuiltinMediaProbeSamples.cpp`** (new)
   - Uses `tfm::file::LocalFileSystem` (zero mocks) + `tfm::media::BuiltinMediaProbe`.
   - Verifies each file exists and probes with `ProbeError::Ok`.
   - Checks strict metadata invariants per container (below).
   - Verifies `sample_10s.mp4` and `sample_10s_nofaststart.mp4` produce consistent `TechInfo`.
   - Verifies zero-heap/safety invariants are unaffected and no temporary files are written.

---

## 3. Per-Fixture Assertions Matrix

| Fixture | `container` | `width x height` | `durationMs` | `videoCodec` | `audioCodec` | `audioChannels` / `sampleRateHz` | Notes |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `sample_10s.mp4` | `"mp4"` | `320 x 240` | `~10000` (±500 ms) | `"avc1"` | `"mp4a"` | `2` / `48000` | `language == "eng"`, `aspectRatio ≈ 4/3` |
| `sample_10s_nofaststart.mp4` | `"mp4"` | `320 x 240` | `~10000` (±500 ms) | `"avc1"` | `"mp4a"` | `2` / `48000` | Matches `sample_10s.mp4` (`200,924 B < kMaxProbeBytes`) |
| `sample_10s.mkv` | `"mkv"` | `320 x 240` | `~10000` (±500 ms) | `"V_MPEGH/ISO/HEVC"` | `"A_AC3"` | `2` / `48000` | `language == "eng"`, `aspectRatio ≈ 4/3` |
| `sample_10s.avi` | `"avi"` | `320 x 240` | `~10000` (±500 ms) | `"XVID"` | `"mp3"` | `2` / `44100` | `frameRateFps ≈ 10.0` |
| `sample_10s.ts` | `"ts"` | `0` (PMT-only) | `0` (PMT-only) | `"avc1"` | `"aac"` | PMT-only | 188-byte sync; verifies real `ffmpeg` PAT/PMT |
| `sample_10s_h264_aac_srt.mkv` | `"mkv"` | `320 x 240` | `~10000` (±500 ms) | `"V_MPEG4/ISO/AVC"` | `"A_AAC"` | `2` / `48000` | Embedded `S_TEXT/UTF8` (`eng`, `"English"`) |
| `sample_10s_hevc10_aac51_multisub.mkv` | `"mkv"` | `320 x 240` | `~10000` (±500 ms) | `"V_MPEGH/ISO/HEVC"` | `"A_AAC"` | `6` (`eng`) + `2` (`ell`) | Embedded `S_TEXT/UTF8` (`eng`) + `S_TEXT/ASS` (`ell`) |
| `sample_10s_aac51.mp4` | `"mp4"` | `320 x 240` | `~10000` (±500 ms) | `"avc1"` | `"mp4a"` | `6` / `48000` | 5.1 surround MP4 (`bt709`) |
| `sample_10s_ac3_51.avi` | `"avi"` | `320 x 240` | `~10000` (±500 ms) | `"XVID"` | `"ac3"` | `6` / `48000` | 5.1 AC-3 in AVI |
| `sample_10s.eng.srt` | sidecar | — | — | — | — | — | Non-empty external `.srt` matching `sample_10s.mp4` |
| `sample_10s_tail_moov.mp4` | `"mp4"` | `320 x 240` | `~10000` (±500 ms) | `"avc1"` | `"mp4a"` | `2` / `48000` | `270,593 B > kMaxProbeBytes` (real tail-`moov` path) |
| `sample_10s.flv` | `"flv"` | `320 x 240` | `~10000` (±500 ms) | `"avc1"` | `"aac"` | — | AMF0 `onMetaData` |
| `sample_10s.wmv` | `"wmv"` | `320 x 240` | `~10000` (±500 ms) | `"WMV2"` | — | — | ASF File & Stream Properties GUIDs |
| `sample_10s.flac` | `"flac"` | — | `~10000` (±500 ms) | — | `"flac"` | `2` / `48000` | `STREAMINFO` + metadata |
| `sample_10s.mp3` | `"mp3"` | — | — | — | `"mp3"` | `2` / `44100` | ID3v2.3 + 128 kbps MPEG1 L3 frame |
| `sample_10s.m2ts` | `"m2ts"` | `0` (PMT-only) | `0` (PMT-only) | `"avc1"` | AC-3 | PMT-only | 192-byte BDAV stride |
| `sample_10s_eac3.mkv` | `"mkv"` | `320 x 240` | `~10000` (±500 ms) | `"V_MPEGH/ISO/HEVC"` | `"A_EAC3"` | `6` / `48000` | `A_EAC3` 5.1 surround, > 256 KiB |
| `sample_10s_av1_opus.mkv` | `"mkv"` | `320 x 240` | `~10000` (±500 ms) | `"V_AV1"` | `"A_OPUS"` | `2` / `48000` | Modern AV1 + Opus MKV |
| `sample_10s_mono.mp4` | `"mp4"` | `320 x 240` | `~10000` (±500 ms) | `"avc1"` | `"mp4a"` | `1` / `48000` | Mono AAC MP4 |
| `sample_10s_mov.mov` | `"mp4"` | `320 x 240` | `~10000` (±500 ms) | `"avc1"` | `"mp4a"` | `2` / `48000` | QuickTime `qt  ` brand |
| `sample_10s_hdr10.mkv` | `"mkv"` | `320 x 240` | `~10000` (±500 ms) | `"V_MPEGH/ISO/HEVC"` | `"A_AAC"` | `2` / `48000` | HDR10 (`bt2020`, `smpte2084`) |
| `sample_10s_hlg_3d.mkv` | `"mkv"` | `320 x 240` | `~10000` (±500 ms) | `"V_MPEGH/ISO/HEVC"` | `"A_AAC"` | `2` / `48000` | HLG (`arib-std-b67`) + SBS 3D |
| `sample_2s_truehd_dts.mkv` | `"mkv"` | `320 x 240` | `~2000` (±500 ms) | `"V_MPEG4/ISO/AVC"` | `A_TRUEHD` + `A_DTS` | `2` / `48000` | TrueHD + DTS audio tracks (2 s) |
| `sample_10s_minimal.iso` | `"iso"` | — | — | — | — | — | Minimal ISO 9660 (`CD001`) |
| `sample_10s.opus` | sidecar | — | — | — | — | — | Opus with Vorbis comments (`AudioTagReader`) |
| `sample_10s_cover.mp3` | `"mp3"` | — | — | — | `"mp3"` | `2` / `44100` | ID3v2.4 + PNG `APIC` cover art |
| `sample_10s_letterbox.mp4` | `"mp4"` | `320 x 240` | `~10000` (±500 ms) | `"avc1"` | `"mp4a"` | `2` / `48000` | 2.35:1 letterbox for aspect tests |

> **Note:** On the first run, if `ffmpeg 9.0.2` emits a slightly different duration/codec tag (e.g. `overallBitrateKbps` or `mp4a` vs `aac`), update assertions only after confirming the exact `ffmpeg` container header rather than weakening checks.

---

## 4. Verification Steps

1. Edit `tests/MediaCoreTests/CMakeLists.txt` and add `tests/MediaCoreTests/TestBuiltinMediaProbeSamples.cpp` -> verify: `cmake --build build --config RelWithDebInfo --target TestMediaCore`.
2. Run new tests -> verify: `.\build\tests\MediaCoreTests\RelWithDebInfo\TestMediaCore.exe --gtest_filter="BuiltinProbeSamples.*" --gtest_brief=1` (5/5 passed).
3. Run static checks -> verify:
   - `python .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files tests/MediaCoreTests/TestBuiltinMediaProbeSamples.cpp --strict`
   - `python scripts/verify_function_lengths.py tests/MediaCoreTests`
   - `python .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict`
4. Run full CTest suite -> verify: `ctest --test-dir build -C RelWithDebInfo --output-on-failure` (100% pass, 0 warnings).

---

## 5. Optional Follow-Up

- Wire the same `tests/samples/videos/` fixtures into `ExternalFfmpegProbe` / `CompositeMediaProbe` integration tests (gated on `ffmpeg` availability on `PATH`) and `StillFrameGrabber` frame-extraction tests.
