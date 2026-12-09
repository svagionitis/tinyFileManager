# Exact File & Perceptual Media Deduplication — Implementation Plan

> Parent roadmap: [implementation_plan.md](implementation_plan.md) | Enhancements: [future_features.md](future_features.md)
> Step Plans: [Step 0 Baseline](deduplication_step0_baseline.md) | [Step 1](deduplication_step1_plan.md) | [Step 2](deduplication_step2_plan.md) | [Step 3](deduplication_step3_plan.md) | [Step 4](deduplication_step4_plan.md) | [Step 5](deduplication_step5_plan.md) | [Step 6](deduplication_step6_plan.md) | [Step 7](deduplication_step7_plan.md)

## 1. Objective & Design Overview

Implement two complementary, zero-Qt Tier 1 deduplication engines integrated across `libs/FileCore`, `libs/MediaCore`, `libs/FileManagerQt`, `apps/cli`, `apps/tui`, and `apps/gui-qt`:

1. **Mechanism 1 — Exact Byte-by-Byte File Deduplication (`libs/FileCore`):**
   - Guarantees **100% byte-for-byte identity** across arbitrary files without loading multi-GB files into RAM.
   - Uses a 4-stage funnel to eliminate non-duplicates with minimal disk I/O, culminating in a streaming chunk-by-chunk `std::memcmp` byte verification pass.
2. **Mechanism 2 — Perceptual Media Deduplication (`libs/MediaCore`):**
   - Detects **same-content media in different encodings, resolutions, containers, or bitrates** (e.g., *Movie 720p x264.mp4* vs *Movie 1080p HEVC.mkv*, or *Song 128kbps.mp3* vs *Song Lossless.flac*) even when bytes or filenames differ completely.
   - Combines **true perceptual content fingerprinting** (Video temporal DCT pHash/dHash + Audio sub-band spectral fingerprinting) with a **deterministic metadata/structural signal** (External IDs + normalized title/artist/year + duration tolerance) and **quality-ranked "Keep" recommendations**.

### Architectural Reality & Decoder Strategy
- `tinyFileManager` intentionally maintains minimal build dependencies (`Threads`, vendored `sqlite3`, optional `GTest`, optional `Qt6` in Tier 2/3 only).
- `BuiltinMediaProbe` parses container headers (MP4/MKV), not compressed video/audio bitstreams (H.264/HEVC/AV1/MP3/AAC/FLAC).
- **True perceptual fingerprinting** requires decoded grayscale video frames and decoded mono PCM audio samples.
- **Solution:** Keep all perceptual hashing, Hamming/BER matching, clustering, and quality ranking **100% pure C++17 zero-dependency** inside `libs/MediaCore`, and isolate media decoding behind an abstract **`IMediaDecoder` seam** supporting interchangeable backends:
  1. **`ExternalFfmpegDecoder`** (runtime adapter): invokes `ffmpeg` via a safe argument-array pipe (`fork`/`execvp` on POSIX, `CreateProcessW` on Win32 — zero shell invocation, zero build-time C-library dependency) to stream raw `32x32` grayscale frames or `11025 Hz` mono `s16le` PCM.
  2. **`ExternalGStreamerDecoder`** (alternative runtime adapter): invokes `gst-launch-1.0` via the same safe argument-array pipe (zero shell invocation, zero build-time dependency) using `decodebin` -> `videoconvert` + `videoscale` (`GRAY8`, `32x32`) or `audioconvert` + `audioresample` (`S16LE`, `11025 Hz`, mono) -> `fdsink fd=1`.
  3. **Optional Native C-API Backends** (compile-time opt-in behind the same `IMediaDecoder` interface): `-DTFM_ENABLE_FFMPEG=ON` (`libavformat`/`libavcodec`/`libswscale`/`libswresample`) or `-DTFM_ENABLE_GSTREAMER=ON` (`gstreamer-1.0` / `gstreamer-app-1.0` `appsink`) for in-process decoding without subprocess overhead.
  4. **`BuiltinWavDecoder`** (always available): zero-dependency RIFF/WAVE PCM reader for uncompressed `.wav` files (enables 100% offline/CI perceptual audio testing without `ffmpeg` or `gstreamer`).
  5. **Graceful Metadata Fallback:** When neither `ffmpeg` nor `gst-launch-1.0` is available, `MediaDuplicateFinder` falls back cleanly to metadata/ExternalId/duration matching.

---

## 2. System Architecture

### ASCII Diagram: Dual Deduplication Pipeline

```text
+-------------------------------------------------------------------------------+
|                     DUAL DEDUPLICATION ARCHITECTURE                           |
|                                                                               |
|  [Mechanism 1: Exact File Deduplication — libs/FileCore (Zero Qt)]            |
|                                                                               |
|   ScannedEntry[] (from FileScanner::scanMulti)                                |
|        |                                                                      |
|        v                                                                      |
|   Stage 1: Size Bucketing (0 I/O)                                             |
|        • Drop unique file sizes; optional skip 0-byte files                   |
|        • Deduplicate same-inode hardlinks (POSIX dev+ino / Win32 file index)  |
|        |                                                                      |
|        v                                                                      |
|   Stage 2: Partial Slice Hash (IFileSystem::readRange)                        |
|        • Read bounded Head (4 KiB) + Tail (4 KiB) -> SHA-256                  |
|        • Prunes ~99% of same-size non-duplicates in O(1) seeks                |
|        |                                                                      |
|        v                                                                      |
|   Stage 3: Streaming Full SHA-256 (64 KiB chunks, per-device concurrency)     |
|        • Uses ContentHasher::update() in bounded stack/fixed buffer           |
|        • Respects CancelToken & ScanSettings::parallelOps                     |
|        |                                                                      |
|        v                                                                      |
|   Stage 4: Byte-by-Byte Verification (streaming 64 KiB std::memcmp)           |
|        • Pairwise chunk compare against group canonical representative        |
|        • Guarantees 100% mathematical byte equality (0 collision risk)        |
|        |                                                                      |
|        v                                                                      |
|   ExactDuplicateReport (groups, wastedBytes, skippedErrors)                   |
|                                                                               |
+-------------------------------------------------------------------------------+
|                                                                               |
|  [Mechanism 2: Perceptual Media Deduplication — libs/MediaCore (Zero Qt)]     |
|                                                                               |
|   Catalog Entities / MediaFiles (Movies, Episodes, Songs)                     |
|        |                                                                      |
|        +-----------------------------+---------------------------------+      |
|        | (Video: Movies / Episodes)  | (Audio: Songs)                  |      |
|        v                             v                                 v      |
|   [IMediaDecoder]               [IMediaDecoder]                 [Metadata]    |
|   • Backends:                   • Backends:                     • ExternalId  |
|     - ExternalFfmpegDecoder       - BuiltinWavDecoder             (IMDb/TMDb/ |
|     - ExternalGStreamerDecoder    - ExternalFfmpegDecoder          MusicBrainz|
|     - Optional libav/GSt C-API    - ExternalGStreamerDecoder       /ISRC)     |
|   • Sample N keyframes at         - Optional libav/GSt C-API    • Norm Title  |
|     10%..85% -> 32x32 GRAY8     • Mono 11025 Hz s16le PCM         + Year/     |
|        |                          (up to 120s)                    Artist +    |
|        v                             |                            Duration    |
|   [VideoFingerprinter]               v                            delta       |
|   • 2D 32x32 DCT -> 8x8 low-    [AudioFingerprinter]                   |      |
|     freq 64-bit pHash + dHash   • Hann-windowed 2048-pt FFT            |      |
|   • Temporal sequence of N        33 log-spaced sub-band energies      |      |
|     hashes (noexcept 0-heap)    • 32-bit energy-diff sign bits         |      |
|        |                          per time frame (Philips-style)       |      |
|        +-----------------------------+---------------------------------+      |
|                                      |                                        |
|                                      v                                        |
|                   [SqliteCatalogStore Cache (Schema v3)]                      |
|                   • Keyed by (source_id, rel_path, size, mtime, algo_ver)     |
|                                      |                                        |
|                                      v                                        |
|                   [MediaDuplicateFinder & QualityRanker]                      |
|                   • Duration pre-filter (within +/- tolerance)                |
|                   • Video: temporal Hamming distance (with shift window)      |
|                   • Audio: sliding-window Bit Error Rate (BER)                |
|                   • Multi-signal confidence score (0..100%)                   |
|                   • Ranks copies (4K > 1080p > 720p; FLAC > 320k > 128k)      |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Matching & Verification Decision Flow

```mermaid
flowchart TD
    START["Deduplication Request"] --> MODE{"Mechanism?"}

    MODE -->|Exact Files| E1["Stage 1: Group by FileSize & Filter Hardlinks"]
    E1 --> E2["Stage 2: Partial Head+Tail SHA-256 via readRange()"]
    E2 --> E3["Stage 3: Streaming Full SHA-256 (64 KiB chunks)"]
    E3 --> E4{"VerifyMode == ByteByByte?"}
    E4 -->|Yes| E5["Stage 4: Streaming 64 KiB memcmp vs Representative"]
    E4 -->|No| E6["Emit ExactDuplicateGroup"]
    E5 --> E6

    MODE -->|Media Content| M1{"Fingerprint Cached & mtime/size Unchanged?"}
    M1 -->|Yes| M3["Load Cached Fingerprint from SqliteCatalogStore"]
    M1 -->|No| M2["Decode via IMediaDecoder (FFmpeg / GStreamer / BuiltinWav) -> Compute FP"]
    M2 --> M3
    M3 --> M4["Duration Pre-Filter (within tolerance)"]
    M4 --> M5["Compute Perceptual Similarity (Hamming / Sliding BER) + Metadata Signals"]
    M5 --> M6{"Confidence >= Threshold?"}
    M6 -->|Yes| M7["Cluster via Union-Find -> QualityRanker (Mark Recommended Keep)"]
    M6 -->|No| M8["Not a Duplicate"]
```

---

## 3. Detailed Component Design

### 3.1 Prerequisite: Streaming / Range Read Seam (`libs/FileCore`)

Currently `IFileSystem` only provides `readBytes(path, outBytes)`, which loads an entire file into a `std::vector<std::uint8_t>` and would OOM on multi-GB video files.

- **Additive extension to `libs/FileCore/IFileSystem.h`** (backward-compatible default method so `MockFileSystem` and existing callers continue compiling unchanged):
  ```cpp
  /// @brief Read up to maxBytes starting at byte offset into outBytes.
  /// @param[in] path Normalized path to read.
  /// @param[in] offset Zero-based byte offset.
  /// @param[in] maxBytes Maximum bytes to read.
  /// @param[out] outBytes Cleared and populated with bytes read (empty on EOF).
  /// @return FileError::Ok on success (including short read at EOF).
  [[nodiscard]] virtual FileError readRange(std::string_view path,
                                            std::uint64_t offset,
                                            std::size_t maxBytes,
                                            std::vector<std::uint8_t>& outBytes) const;
  ```
- **Additive extension to `FileStat` (`libs/FileCore/FileTypes.h`):**
  - Add `std::uint64_t deviceId{0U};` and `std::uint64_t fileId{0U};` (POSIX `st_dev`/`st_ino`, Win32 `dwVolumeSerialNumber`/`nFileIndexHigh|Low`) so hardlinks pointing to the same underlying disk blocks are detected and not falsely reported as wasted space.
- **`LocalFileSystem::readRange()`:** Uses seek + bounded read (`pread` on POSIX, `SetFilePointerEx` + `ReadFile` on Win32) with constant bounded RAM.
- **`ContentHasher::hashFile()`:** Upgrade to stream via `fs.readRange()` in 64 KiB chunks so hashing a 50 GB file uses constant 64 KiB RAM.

---

### 3.2 Mechanism 1: Exact Byte-by-Byte File Deduplication (`libs/FileCore`)

**New co-located files in `libs/FileCore/`:**
- `ExactDuplicateFinder.h` / `ExactDuplicateFinder.cpp`

**Key Types (strong value objects, enums instead of booleans):**
- `enum class ByteVerifyMode : std::uint8_t { ByteByByte = 0U, HashOnly };`
- `enum class EmptyFilePolicy : std::uint8_t { SkipEmpty = 0U, GroupEmpty };`
- `enum class HardlinkPolicy : std::uint8_t { SkipSameInode = 0U, IncludeSameInode };`
- `struct ExactDupOptions`:
  - `ByteVerifyMode verifyMode{ByteVerifyMode::ByteByByte};`
  - `EmptyFilePolicy emptyPolicy{EmptyFilePolicy::SkipEmpty};`
  - `HardlinkPolicy hardlinkPolicy{HardlinkPolicy::SkipSameInode};`
  - `std::uint64_t minFileBytes{1U};`
  - `std::size_t partialSliceBytes{4096U};` (4 KiB head + 4 KiB tail)
  - `std::size_t streamChunkBytes{65536U};` (64 KiB bounded chunk)
  - `std::uint32_t parallelOps{0U};` (`0` = auto per-device cap from `ScanSettings`)
- `struct ExactDupGroup`:
  - `FileSize fileSize{};`
  - `ContentHash sha256{};`
  - `bool byteVerified{false};`
  - `std::vector<ExactDupItem> items{};` (sorted deterministically by root + relative path)
  - `[[nodiscard]] std::uint64_t wastedBytes() const noexcept;` (`size * (count - 1)`)
- `struct ExactDupProgress`:
  - `DupStage stage{DupStage::SizeBucketing};` (`SizeBucketing`, `PartialHash`, `FullHash`, `ByteVerify`, `Done`)
  - `std::uint64_t filesProcessed{0U};`
  - `std::uint64_t filesTotal{0U};`
  - `std::uint64_t bytesRead{0U};`
- `class ExactDuplicateFinder final`:
  - `[[nodiscard]] static FileError find(const IFileSystem& fs, const std::vector<ExactDupInput>& inputs, const ExactDupOptions& options, const CancelToken& cancel, ExactDupReport& outReport, ExactDupProgressFn progressFn = {});`
  - `[[nodiscard]] static FileError compareBytes(const IFileSystem& fs, std::string_view pathA, std::string_view pathB, std::size_t chunkBytes, const CancelToken& cancel, bool& outEqual);`

**Algorithm Guarantees:**
1. **Stage 1 (Size & Hardlink Filter):** Bucket by `stat.size`. Drop buckets with `< 2` entries. When `HardlinkPolicy::SkipSameInode`, collapse entries sharing non-zero `(deviceId, fileId)`.
2. **Stage 2 (Partial Hash):** If `size <= 2 * partialSliceBytes`, skip directly to Stage 3 (avoids reading the file twice). Otherwise hash `[0, partialSliceBytes)` + `[size - partialSliceBytes, size)`. Prune singletons.
3. **Stage 3 (Streaming SHA-256):** Hash remaining candidates in bounded `streamChunkBytes` chunks. Prune singletons.
4. **Stage 4 (Byte-by-Byte Verification):** When `ByteVerifyMode::ByteByByte`, stream-compare every member against the bucket's representative (`std::memcmp` on matching 64 KiB chunks). If a theoretical hash collision occurs, split the mismatching file into its own sub-bucket and re-verify.
5. **Cancellation & Concurrency:** Check `cancel.isCanceled()` on every chunk; parallelize hashing/comparison across bounded `TaskScheduler` workers respecting per-device concurrency.

---

### 3.3 Mechanism 2: Perceptual Media Deduplication (`libs/MediaCore`)

**New co-located files in `libs/MediaCore/`:**
- `PerceptualHash.h` / `PerceptualHash.cpp` — Pure C++17, zero-dependency, `noexcept` zero-heap core math.
- `IMediaDecoder.h` — Abstract decoder seam for extracting raw video frames and raw mono PCM audio, plus `MediaDecoderBackend` enum (`Auto`, `Ffmpeg`, `GStreamer`, `BuiltinOnly`).
- `BuiltinWavDecoder.h` / `BuiltinWavDecoder.cpp` — Zero-dependency RIFF/WAVE PCM decoder (supports 8/16-bit mono/stereo PCM, resampled to 11,025 Hz mono).
- `ExternalFfmpegDecoder.h` / `ExternalFfmpegDecoder.cpp` — Cross-platform POSIX (`fork`/`execvp`/`pipe`) & Win32 (`CreateProcessW`/anonymous pipe) adapter invoking `ffmpeg` with strict argument arrays, timeouts, and output byte caps.
- `ExternalGStreamerDecoder.h` / `ExternalGStreamerDecoder.cpp` — Alternative cross-platform adapter invoking `gst-launch-1.0` via the same safe subprocess pipe mechanism (plus optional native `gstreamer-1.0` `appsink` path when `TFM_ENABLE_GSTREAMER=ON`).
- `MediaFingerprinter.h` / `MediaFingerprinter.cpp` — Orchestrates `IMediaDecoder` + `PerceptualHash` to produce compact `MediaFingerprint` value objects.
- `MediaDuplicateFinder.h` / `MediaDuplicateFinder.cpp` — Multi-signal matcher (perceptual + metadata), Union-Find clustering, and quality ranking.

#### 3.3.1 Decoder Backend Details (`FFmpeg` vs `GStreamer`)
Both external decoders implement `IMediaDecoder` identically and are selected via `MediaDecoderBackend` (`Auto` probes `ffmpeg`, then `gst-launch-1.0`, then `BuiltinOnly`):

| Aspect | `ExternalFfmpegDecoder` (`ffmpeg`) | `ExternalGStreamerDecoder` (`gst-launch-1.0`) |
| :--- | :--- | :--- |
| **Video Keyframe Extraction** | `-ss <sec> -i <path> -frames:v 1 -vf scale=32:32,format=gray -f rawvideo pipe:1` | `filesrc location=<path> ! decodebin ! videoconvert ! videoscale ! video/x-raw,format=GRAY8,width=32,height=32 ! fdsink fd=1` (with segment/seek sampling or `videorate` interval) |
| **Audio PCM Extraction** | `-i <path> -t 120 -vn -ac 1 -ar 11025 -f s16le pipe:1` | `filesrc location=<path> ! decodebin ! audioconvert ! audioresample ! audio/x-raw,format=S16LE,channels=1,rate=11025 ! fdsink fd=1` (capped at `120 * 11025 * 2` bytes) |
| **Optional Native C-API** | `-DTFM_ENABLE_FFMPEG=ON` (`libavformat`, `libavcodec`, `libswscale`, `libswresample`) | `-DTFM_ENABLE_GSTREAMER=ON` (`gstreamer-1.0`, `gstreamer-app-1.0` `appsink`) |
| **Security Hardening** | Strict `argv[]` / `CreateProcessW` (zero shell), NUL-byte rejection, wall-clock timeout, hard stdout byte cap | Strict `argv[]` / `CreateProcessW` (zero shell), NUL-byte rejection, wall-clock timeout, hard stdout byte cap |

#### 3.3.2 Video Perceptual Fingerprinting (`VideoPhash` / `VideoDhash`)
How a 720p H.264 `.mp4` and a 1080p HEVC `.mkv` of the same movie match:
1. **Sampling:** Pick `N = 16` normalized timestamps across the main body of the video (10%, 15%, 20%, ..., 85% of duration — avoiding studio logos at 0-8% and end credits at 90-100%, which often differ between theatrical/web/BD releases).
2. **Preprocessing:** Decode each sampled frame to `32x32` 8-bit grayscale luma (`std::array<std::uint8_t, 1024U>`). Optional black-bar row trim before resizing so letterboxed 16:9 vs cropped 2.39:1 still match.
3. **2D DCT pHash (pure C++17, zero heap, `noexcept`):**
   - Precomputed `constexpr` cosine table `cos((2x+1)*u*pi / 64)` for 32x32 -> top-left `8x8` low-frequency DCT coefficients (excluding DC term `[0][0]`).
   - Compute median of the 63 AC coefficients -> emit 64-bit hash (`std::uint64_t`) where bit `k = 1` iff `coeff[k] > median`.
   - Also compute 64-bit gradient **dHash** (`9x8` adjacent pixel difference) as a fast secondary check.
4. **Comparison (`compareVideoFp`, `noexcept`, zero heap):**
   - Pre-filter: `|durA - durB| <= max(toleranceMs, durRatio * max(durA, durB))` (default: 5% or 120s to tolerate PAL 25fps speedup or slight intro/outro differences).
   - Compare frame hash sequences with a small temporal shift window `s in {-1, 0, +1}` samples:
     - For each aligned frame pair, compute `hamming64(hA[i], hB[i + s])`.
     - A frame pair matches if `hamming <= 10` (out of 64 bits, ~84% bit agreement).
     - Similarity score = fraction of matched frames (default threshold `>= 75%`).

#### 3.3.3 Audio Acoustic Fingerprinting (`AudioFingerprint`)
How a 128 kbps `.mp3` and a lossless `.flac` (or `.wav`/`.m4a`/`.opus`) of the same song match:
1. **Preprocessing:** Decode up to first 120 seconds (or full track) to **11,025 Hz, 16-bit signed mono PCM**. Skip leading digital silence (`|sample| < threshold`).
2. **Sub-Band Spectral Energy Fingerprinting (Haitsma-Kalker / Philips-inspired, pure C++17):**
   - Frame size: `2048` samples (~186 ms) with `1024`-sample hop (50% overlap -> ~10.7 frames/sec; 120s = ~1,280 frames = ~5 KiB compact fingerprint).
   - Apply Hann window -> in-place radix-2 Cooley-Tukey FFT (`2048`-point, pure C++17, zero external deps).
   - Partition `300 Hz .. 2000 Hz` (psychoacoustically robust core band surviving MP3/AAC/Opus compression) into `33` logarithmically spaced frequency bands.
   - Compute band energies `E(n, m)` for frame `n`, band `m`.
   - Emit a 32-bit sub-fingerprint word per frame:
     $$F(n, m) = \begin{cases} 1 & \text{if } (E(n, m) - E(n, m+1)) - (E(n-1, m) - E(n-1, m+1)) > 0 \\ 0 & \text{otherwise} \end{cases}$$
   - Invariant to global volume, gentle EQ, and lossy psychoacoustic codec quantization.
3. **Comparison (`compareAudioFp`, `noexcept`, zero heap):**
   - Pre-filter: duration within configurable tolerance (default `+/- 10s` or `5%`).
   - Sliding-window offset alignment (`shift in [-maxShiftFrames, +maxShiftFrames]`, e.g., +/- 5s) to absorb leading silence or intro offsets.
   - Compute minimum **Bit Error Rate (BER)** = `totalPopcountXor / totalComparedBits`.
   - Threshold: `BER <= 0.30` (random unrelated songs have `BER ~ 0.50`; same song across MP3/FLAC typically has `BER 0.08 - 0.22`).
   - Similarity score = `clamp(1.0 - (ber / 0.50), 0.0, 1.0)`.

#### 3.3.4 Metadata & Structural Matching Signal (Works Without Decoder)
Even if neither `ffmpeg` nor `gst-launch-1.0` is installed, `MediaDuplicateFinder` detects logical duplicates via:
- **Exact External ID match** (confidence 98%): shared `imdb`, `tmdb`, `tvdb`, `musicbrainz`, or `isrc` `ExternalId`.
- **Normalized Title + Year + Duration** for Movies (after stripping `MediaScanSettings::cleanTitleTokens`).
- **Show + Season + Episode** for TV Episodes.
- **Normalized Artist + Title + Duration** for Songs.
- Combines perceptual and metadata signals with transparent **match reasons** (`MatchReason` bitmask: `VideoPerceptual`, `AudioPerceptual`, `ExternalId`, `TitleAndDuration`).

#### 3.3.5 Quality Ranking & Recommended "Keep" Selection
For each media duplicate cluster, `QualityRanker` scores every member deterministically so the UI/CLI highlights the best copy to keep:
- **Video score hierarchy:** Resolution pixel area (`2160p > 1080p > 720p > 480p`) -> codec tier (`AV1/HEVC > H.264/AVC > MPEG4/VP8`) -> audio channels (`7.1/5.1 > 2.0 > 1.0`) -> bitrate / file size tiebreaker.
- **Audio score hierarchy:** Lossless (`FLAC/WAV/ALAC/APE > lossy`) -> bitrate (`320k > 256k > 192k > 128k`) -> sample rate (`96/48 kHz > 44.1 kHz`) -> file size tiebreaker.

#### 3.3.6 SQLite Schema v3 Fingerprint Cache (`libs/MediaCore/SqliteCatalogStore`)
Per repository wire/schema sync rules, add `docs/protocols/catalog_schema_v3.md` in the same change as the migration (detailed in [deduplication_step5_plan.md](deduplication_step5_plan.md)):
- Bump `kCurrentSchemaVersion` from `2U` to `3U` in both `SqliteCatalogStore` and `MemoryCatalogStore`, and expose cache CRUD (`upsertFingerprint`, `findFingerprint`, `removeFingerprint`) on `ICatalogStore`.
- Add `file_fingerprints` table:
  ```sql
  CREATE TABLE IF NOT EXISTS file_fingerprints (
      id INTEGER PRIMARY KEY AUTOINCREMENT,
      source_id INTEGER NOT NULL,
      rel_path TEXT NOT NULL,
      file_size INTEGER NOT NULL,
      mtime_ms INTEGER NOT NULL,
      fp_kind INTEGER NOT NULL,       -- 1=Sha256, 2=VideoPhash, 3=AudioSubband, 4=VideoDhash
      algo_version INTEGER NOT NULL,
      duration_ms INTEGER NOT NULL DEFAULT 0,
      payload BLOB NOT NULL,
      UNIQUE(source_id, rel_path, fp_kind, algo_version)
  );
  ```
- Cache lookup invalidates automatically whenever `file_size` or `mtime_ms` changes, making repeat scans near-instant.

---

### 3.4 Tier 2 & Tier 3 Integration (`FileManagerQt`, `tfm-cli`, `tfm-tui`, `tfm-gui`)

1. **CLI (`apps/cli`):**
   - `tfm-cli dup files <dirs...> [--verify byte|hash] [--min-size <bytes>] [--include-empty] [--include-hardlinks] [--json]`
   - `tfm-cli dup media <dirs...> [--kind all|video|audio] [--threshold <0.0-1.0>] [--decoder auto|ffmpeg|gstreamer|ffmpeg-cli|gstreamer-cli|none] [--ffmpeg <path>] [--gst-launch <path>] [--json]`
   - Deterministic text table (using `DisplayFormat::formatSize()`) and `--json` output showing group ID, match reason, confidence %, recommended Keep copy, and reclaimable bytes.
2. **Qt6 Tier 2 Adapter (`libs/FileManagerQt`):**
   - `DuplicateTreeModel` exposing duplicate groups, confidence, match reason, resolution/bitrate/codec, file size, check-state, and recommended Keep badge.
   - `FileManagerController` methods: `startExactDupScan()`, `startMediaDupScan()`, `removeSelectedDuplicates()` (always explicit user-triggered, never silent auto-delete; tracks progress in `TaskTracker` / `TaskProgressBarWidget`).
3. **Qt6 GUI (`apps/gui-qt`) & TUI (`apps/tui`):**
   - Add a **Duplicates** page in `MainWindow` with mode selector (`Exact Byte-by-Byte Files` vs `Perceptual Media`), decoder selector (`Auto / FFmpeg / GStreamer / Metadata Only`), side-by-side comparison columns, and safe cleanup actions (`Select Non-Keep` / `Delete Checked...` with `QMessageBox` confirmation).
   - Add a `Duplicates` tab (`TuiTab::Duplicates`, key `'7'`) in `tfm-tui` showing grouped results and reclaimable space.
   - Detailed design: [deduplication_step6_plan.md](deduplication_step6_plan.md).

---

## 4. Safety, Compliance & Verification Standards

All new code must comply with:
- **Zero Qt in Tier 1** (`libs/FileCore`, `libs/MediaCore`).
- **MISRA C++:2023 Rule 7.0.6 & SEI CERT INT31-C:** explicit `static_cast`, strict `<cstdint>`/`<cstddef>` with `std::` qualification (`verify_iwyu_cstdint.py`, `verify_type_conversions.py`).
- **SEI CERT ERR55-CPP:** `PerceptualHash` core functions (`computeVideoPhash`, `computeVideoDhash`, `hamming64`, `compareVideoFp`, `compareAudioFp`) and `ContentHasher` are `noexcept` with **zero heap allocations**, verified under `ZeroHeapGuard`.
- **Untrusted Input Safety:**
  - `BuiltinWavDecoder` enforces strict RIFF chunk size bounds, integer overflow checks, and max sample/chunk caps (zero `std::regex`).
  - `ExternalFfmpegDecoder` and `ExternalGStreamerDecoder` pass arguments strictly via `argv[]` / `CreateProcessW` (never invoke a shell), enforce wall-clock timeouts and hard stdout byte caps, and reject NUL bytes in paths.
- **Style & Naming:** All function names `< 30` chars (`verify_function_lengths.py`), `{}` on every `if`, ASCII-only comments, Doxygen on all public APIs.

---

## 5. Step-by-Step Verifiable Implementation Plan

| Step | Goal & Deliverables | Verification Gate (`Step -> verify: [check]`) |
| :--- | :--- | :--- |
| **0. Baseline** | Run existing full test suite and audit blast radius on `IFileSystem`, `ContentHasher`, `SqliteCatalogStore`. | `ctest --test-dir build --output-on-failure` -> 100% green before any edit. |
| **1. `IFileSystem::readRange` & Hardlink `FileStat`** | Add backward-compatible `IFileSystem::readRange()` + `deviceId`/`fileId` in `FileStat`; implement in `LocalFileSystem` (POSIX + Win32) & `MockFileSystem`; upgrade `ContentHasher::hashFile()` to stream in 64 KiB chunks. | New tests in `tests/FileCoreTests/TestLocalFileSystem.cpp` & `TestContentHasher.cpp` (offset, EOF, short reads, cancel, fault injection, zero regression). |
| **2. Exact Byte-by-Byte Deduplicator (`FileCore`)** | Implement `libs/FileCore/ExactDuplicateFinder.{h,cpp}` (4-stage pipeline: size -> partial hash -> full streaming SHA-256 -> streaming `memcmp` byte verify, hardlink dedup, cancellation, progress). | `tests/FileCoreTests/TestExactDuplicateFinder.cpp` with MC/DC vectors (size/partial/hash/byte-mismatch collision simulation, empty files, hardlinks, I/O fault injection, cancellation, multi-root concurrency under TSan/ASan). |
| **3. Pure C++17 Perceptual Hashing (`MediaCore`)** | Implement `libs/MediaCore/PerceptualHash.{h,cpp}` (32x32 2D DCT 64-bit pHash, 9x8 dHash, 2048-pt Hann FFT + 33-band audio sub-fingerprint, temporal Hamming & sliding-window BER matchers). | `tests/MediaCoreTests/TestPerceptualHashZeroHeap.cpp` (`ZeroHeapGuard` 0-heap check; synthetic 720p vs 1080p resized/re-quantized frames; synthetic PCM with noise/gain/time-shift; MC/DC boundary vectors). |
| **4. Media Decoder Seam & Decoders (`MediaCore`)** | Implement `IMediaDecoder.h`, `BuiltinWavDecoder.{h,cpp}`, `ExternalFfmpegDecoder.{h,cpp}`, `ExternalGStreamerDecoder.{h,cpp}`, and `MediaFingerprinter.{h,cpp}` (plus optional `-DTFM_ENABLE_FFMPEG` / `-DTFM_ENABLE_GSTREAMER` CMake hooks). | `tests/MediaCoreTests/TestMediaFingerprinter.cpp` (malformed/truncated WAV fuzzing, mock `IMediaDecoder` fault injection, real WAV end-to-end audio fingerprint match; optional live `ffmpeg` / `gst-launch-1.0` smoke tests skipped cleanly when binary absent). |
| **5. Media Duplicate Finder, Ranker & Cache (`MediaCore`)** | Implement `libs/MediaCore/MediaDuplicateFinder.{h,cpp}` (video/audio perceptual + metadata hybrid matching, iterative Union-Find clustering, `QualityRanker`), `ICatalogStore` / `SqliteCatalogStore` / `MemoryCatalogStore` migration v2->v3 (`file_fingerprints` table), and `docs/protocols/catalog_schema_v3.md`. See [deduplication_step5_plan.md](deduplication_step5_plan.md). | `tests/MediaCoreTests/TestMediaDuplicateFinder.cpp` & `TestCatalogStore.cpp` (720p vs 1080p movie, MP3 vs FLAC song, different media negative tests, cache hit/invalidation on mtime/size change, `QualityRanker` zero-heap & order, schema v2->v3 upgrade). |
| **6. CLI, TUI & Qt6 GUI Integration** | Add `tfm-cli dup files` & `tfm-cli dup media`; add `DuplicateTreeModel` + `FileManagerController` hooks (`libs/FileManagerQt`); add `Duplicates` page in `apps/gui-qt/MainWindow` & `TuiTab::Duplicates` view in `apps/tui`. See [deduplication_step6_plan.md](deduplication_step6_plan.md). | `tests/CliTuiTests/TestCliParser.cpp`, `TestCliApp.cpp`, `TestTuiApp.cpp`, `tests/FileManagerQtTests/TestFileManagerQt.cpp` (CLI parsing/JSON output, decoder flag handling, TUI rendering, Qt model population & safe deletion confirmation). |
| **7. Full Verification & Sanitizer Gate** | Run full CTest, ASan/UBSan/TSan (`scripts/ci_sanitize_runner.sh` on Linux; MSVC ASan on Windows), `verify_iwyu_cstdint.py --strict`, `verify_type_conversions.py`, `verify_function_lengths.py`, `verify_relative_paths.py --strict`, anti-erosion audit, and update `docs/future_features.md`. See [deduplication_step7_plan.md](deduplication_step7_plan.md). | All gates 100% green, zero compiler warnings (`-Wall -Wextra -pedantic -Werror` / `/W4`), zero weakened/disabled tests. |
