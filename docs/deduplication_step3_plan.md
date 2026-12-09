# Step 3: Pure C++17 Perceptual Hashing (`libs/MediaCore`) — Implementation Plan

> Parent plan: [deduplication_plan.md](deduplication_plan.md) (Step 3) | Prerequisites: [deduplication_step0_baseline.md](deduplication_step0_baseline.md), [deduplication_step1_plan.md](deduplication_step1_plan.md), [deduplication_step2_plan.md](deduplication_step2_plan.md)

## 1. Objective

Implement the pure C++17, zero-dependency, **zero-heap `noexcept`** perceptual fingerprinting math engine (`libs/MediaCore/PerceptualHash.{h,cpp}`) powering **Mechanism 2 — Perceptual Media Deduplication**:

1. **Video Perceptual Fingerprinting:** 32x32 2D DCT 64-bit **pHash**, 9x8 gradient 64-bit **dHash**, bilinear grayscale downsampler, and temporal shift-tolerant Hamming matcher (matches 720p vs 1080p, H.264 vs HEVC, brightness/re-encode variations).
2. **Audio Acoustic Fingerprinting:** 2048-point Hann-windowed radix-2 Cooley-Tukey FFT + 33 log-spaced sub-bands (`300 Hz .. 2000 Hz`) producing 32-bit Haitsma-Kalker / Philips-style energy-difference sub-fingerprints + sliding-window Bit Error Rate (BER) matcher (matches MP3 vs FLAC, volume/EQ changes, and leading-silence shifts).
3. **Deterministic BLOB Serialization:** Bounds-checked big-endian encode/decode helpers preparing for Step 5 SQLite `file_fingerprints` persistence.
4. **Strict CERT ERR55-CPP Compliance:** Every core compute & compare function is `noexcept` with **zero dynamic heap allocations**, proven under `ZeroHeapGuard`.

---

## 2. Architecture & Signal Processing Pipelines

### ASCII Diagram: Zero-Heap Video & Audio Perceptual Pipelines

```text
+-------------------------------------------------------------------------------+
|               PURE C++17 PERCEPTUAL HASH ENGINE (libs/MediaCore)              |
|                  (Zero Qt, Zero External Deps, noexcept 0-Heap)               |
|                                                                               |
|  [VIDEO PIPELINE: 720p vs 1080p]         [AUDIO PIPELINE: MP3 vs FLAC]        |
|                                                                               |
|   Raw Grayscale Frame (W x H)             11,025 Hz Mono s16le PCM            |
|        |                                       |                              |
|        v resizeGray32x32()                     v Skip leading silence         |
|   32x32 Grayscale (1024 B stack)          2048-sample frame (1024 hop)        |
|        |                                       |                              |
|        +----------------+                      v Hann window + 2048-pt FFT    |
|        |                |                 33 log bands (300..2000 Hz)         |
|        v                v                      |                              |
|   computeVideoPhash  computeVideoDhash         v 2D energy diff sign bits     |
|   • 32x32 -> 8x8 DCT • 32x32 -> 9x8       32-bit sub-hash per frame           |
|   • 63 AC median     • row gradient       (~10.8 frames/sec = ~5 KiB/120s)    |
|   • 64-bit uint64_t  • 64-bit uint64_t         |                              |
|        |                |                      |                              |
|        v                v                      v                              |
|   compareVideoFp()                        compareAudioFp()                    |
|   • Duration ratio/diff pre-filter        • Duration ratio/diff pre-filter    |
|   • Temporal shift window [-S, +S]        • Sliding shift [-54, +54] (~5s)    |
|   • Frame match: hamming64 <= 10          • Minimum BER = xorBits / totalBits |
|   • Similarity = matched / compared       • Similarity = clamp(1 - BER/0.5)   |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Comparison & Threshold Decision Flow

```mermaid
flowchart TD
    V_IN["VideoFp A & B (N x uint64_t + durationMs)"] --> V_DUR{"Duration Compatible?"}
    V_DUR -->|No| V_NO["similarity = 0.0, durationCompatible = false"]
    V_DUR -->|Yes| V_SH["Sweep shift s in [-maxTemporalShift, +maxTemporalShift]"]
    V_SH --> V_HAM["Count aligned pairs with hamming64(A[i], B[i+s]) <= maxFrameHamming"]
    V_HAM --> V_OUT["Return max(matched / compared) & bestShift"]

    A_IN["AudioFp A & B (M x uint32_t + durationMs)"] --> A_DUR{"Duration Compatible?"}
    A_DUR -->|No| A_NO["similarity = 0.0, bestBer = 1.0"]
    A_DUR -->|Yes| A_SH["Sweep shift s in [-maxShiftFrames, +maxShiftFrames]"]
    A_SH --> A_OV{"overlapFrames >= minOverlapFrames?"}
    A_OV -->|No| A_NO
    A_OV -->|Yes| A_BER["Compute BER = sum(popcount32(A[i] ^ B[i+s])) / (overlap * 32)"]
    A_BER --> A_OUT["Return min BER, bestShift, similarity = clamp(1 - BER/0.5, 0, 1)"]
```

---

## 3. Public API Design (`libs/MediaCore/PerceptualHash.{h,cpp}`)

All function names strictly `< 30` chars, explicit `<cstddef>`/`<cstdint>`, `[[nodiscard]]`, `noexcept` on all zero-heap paths, full Doxygen:

- **Constants (`PerceptualHash.h`):**
  - `kVideoHashWidth = 32U`, `kVideoHashHeight = 32U`, `kVideoHashPixels = 1024U`
  - `kAudioSampleRateHz = 11025U`, `kAudioFftSize = 2048U`, `kAudioHopSize = 1024U`
  - `kAudioBandCount = 33U`, `kMaxAudioFpFrames = 1400U`, `kMaxVideoFpFrames = 256U`
  - `kPerceptualAlgoVersion = 1U`
- **Bitwise Helpers (`noexcept`, 0-heap):**
  - `[[nodiscard]] std::uint32_t popcount32(std::uint32_t bits) noexcept;`
  - `[[nodiscard]] std::uint32_t popcount64(std::uint64_t bits) noexcept;`
  - `[[nodiscard]] std::uint32_t hamming32(std::uint32_t a, std::uint32_t b) noexcept;`
  - `[[nodiscard]] std::uint32_t hamming64(std::uint64_t a, std::uint64_t b) noexcept;`
- **Video Hashing & Matching (`noexcept`, 0-heap):**
  - `[[nodiscard]] bool resizeGray32x32(const std::uint8_t* src, std::uint32_t srcW, std::uint32_t srcH, std::array<std::uint8_t, 1024U>& outGray) noexcept;`
  - `[[nodiscard]] std::uint64_t computeVideoPhash(const std::array<std::uint8_t, 1024U>& gray32x32) noexcept;`
  - `[[nodiscard]] std::uint64_t computeVideoDhash(const std::array<std::uint8_t, 1024U>& gray32x32) noexcept;`
  - `[[nodiscard]] VideoFpMatchResult compareVideoFp(const std::uint64_t* hashesA, std::size_t countA, std::uint64_t durationMsA, const std::uint64_t* hashesB, std::size_t countB, std::uint64_t durationMsB, const VideoFpCompareOpts& opts = {}) noexcept;`
- **Audio Fingerprinting & Matching (`noexcept`, 0-heap):**
  - `[[nodiscard]] std::size_t computeAudioFp(const std::int16_t* pcmMono11k, std::size_t sampleCount, std::uint32_t* outSubHashes, std::size_t maxOutFrames) noexcept;`
  - `[[nodiscard]] AudioFpMatchResult compareAudioFp(const std::uint32_t* fpA, std::size_t countA, std::uint64_t durationMsA, const std::uint32_t* fpB, std::size_t countB, std::uint64_t durationMsB, const AudioFpCompareOpts& opts = {}) noexcept;`
- **Compact Big-Endian BLOB Serialization:**
  - `void serializeVideoFp(const std::vector<std::uint64_t>& hashes, std::vector<std::uint8_t>& outBlob);`
  - `[[nodiscard]] bool deserializeVideoFp(const std::uint8_t* data, std::size_t len, std::vector<std::uint64_t>& outHashes);`
  - `void serializeAudioFp(const std::vector<std::uint32_t>& subHashes, std::vector<std::uint8_t>& outBlob);`
  - `[[nodiscard]] bool deserializeAudioFp(const std::uint8_t* data, std::size_t len, std::vector<std::uint32_t>& outSubHashes);`

---

## 4. CMake & Test Matrix

### CMake Updates
- `libs/MediaCore/CMakeLists.txt`: Add `PerceptualHash.h`, `PerceptualHash.cpp`.
- `tests/MediaCoreTests/CMakeLists.txt`: Add `TestPerceptualHashZeroHeap.cpp`.

### Test Cases (`tests/MediaCoreTests/TestPerceptualHashZeroHeap.cpp`)

| Test Case | Coverage Focus (Zero-Heap, Synthetic Media, MC/DC, Bounds) |
| :--- | :--- |
| `PopcountAndHammingVectorsAreZeroHeap` | Verifies `popcount32/64` and `hamming32/64` on 0, all-ones, alternating bitmasks, single-bit flips under `ZeroHeapGuard` (`allocCount() == 0`). |
| `VideoPhashAndDhashMatchResizedReencodedFrames` | Generates synthetic 640x360 vs 960x540 structured scenes + brightness shift + quantization noise -> resizes to 32x32 -> asserts `hamming64(pHashA, pHashB) <= 6` and unrelated scene `hamming64 >= 20`, verified under `ZeroHeapGuard`. |
| `VideoFpCompareHandlesTemporalShiftAndDurationMcdc` | MC/DC across duration compatibility, temporal shift `s = +1`, null/empty inputs, and `maxFrameHamming` boundary under `ZeroHeapGuard`. |
| `AudioFpMatchesGainNoiseAndTimeShiftedSignals` | Generates deterministic multi-harmonic synth song at 11,025 Hz (~5s) vs gain-scaled (`0.6x`) + mild quantization noise + 0.5s leading silence -> asserts `computeAudioFp` & `compareAudioFp` under `ZeroHeapGuard` yield `bestBer <= 0.15` (`similarity >= 0.70`), while a different melody yields `bestBer >= 0.40`. |
| `AudioFpRejectsShortNullAndIncompatibleDuration` | Boundary & MC/DC checks: `nullptr`, `< 2048` samples, `maxOutFrames == 0`, overlap `< minOverlapFrames`, incompatible duration, all-silence input. |
| `SerializationRoundTripsAndRejectsTruncatedBlobs` | Round-trips video & audio fingerprints through big-endian BLOBs; rejects `nullptr` with `len > 0`, misaligned byte lengths, and oversized blobs exceeding max frame caps. |

---

## 5. Verifiable Execution Steps (`Step -> verify: [check]`)

| Substep | Action | Verification Check |
| :--- | :--- | :--- |
| **3.1** | Create `libs/MediaCore/PerceptualHash.{h,cpp}` and register in `libs/MediaCore/CMakeLists.txt`. | `MediaCore` compiles with zero warnings under `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror` and zero Qt. |
| **3.2** | Create `tests/MediaCoreTests/TestPerceptualHashZeroHeap.cpp` and register in `tests/MediaCoreTests/CMakeLists.txt`. | All 6 `PerceptualHashTests` pass, including `ZeroHeapGuard` (`0` heap allocations). |
| **3.3** | Run full Core CTest (`build`), Qt6 CTest (`build-qt`), Clang ASan on `TestMediaCore`, and all static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`). | 100% green across Core, Qt6, ASan, and static compliance scripts. |
