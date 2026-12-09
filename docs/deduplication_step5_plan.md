# Step 5: Media Duplicate Finder, Ranker & Cache (`libs/MediaCore`) — Implementation Plan

> Parent plan: [deduplication_plan.md](deduplication_plan.md) (Step 5) | Prerequisites: [deduplication_step0_baseline.md](deduplication_step0_baseline.md), [deduplication_step1_plan.md](deduplication_step1_plan.md), [deduplication_step2_plan.md](deduplication_step2_plan.md), [deduplication_step3_plan.md](deduplication_step3_plan.md), [deduplication_step4_plan.md](deduplication_step4_plan.md)

## 1. Objective

Deliver the complete Tier 1 zero-Qt **Perceptual & Metadata Media Deduplication Engine**, deterministic **Quality Ranker**, and persistent **SQLite Schema v3 Fingerprint Cache** in `libs/MediaCore`:

1. **Fingerprint Cache Seam (`ICatalogStore`, `SqliteCatalogStore`, `MemoryCatalogStore`):**
   - Bump `kCurrentSchemaVersion` from `2U` to `3U` in both `SqliteCatalogStore` and `MemoryCatalogStore`.
   - Add an idempotent `v2 -> v3` migration creating the `file_fingerprints` table keyed by `(source_id, rel_path, fp_kind, algo_version)` with automatic invalidation on `(file_size, mtime_ms)` changes.
   - Add `CachedFingerprint` and virtual cache methods (`upsertFingerprint`, `findFingerprint`, `removeFingerprint`) on `ICatalogStore` with backward-compatible defaults or implementations in both `SqliteCatalogStore` and `MemoryCatalogStore`.
   - Document the schema in `docs/protocols/catalog_schema_v3.md` in the same change (per repository wire/schema sync rules).
2. **Deterministic Quality Ranker (`QualityRanker` in `libs/MediaCore/MediaDuplicateFinder.{h,cpp}`):**
   - Pure C++17, `noexcept`, **zero-heap** scoring for video and audio copies so every duplicate cluster deterministically flags the highest-quality copy as `recommendedKeep = true` and computes `reclaimableBytes()`.
3. **Hybrid Media Duplicate Finder (`MediaDuplicateFinder` in `libs/MediaCore/MediaDuplicateFinder.{h,cpp}`):**
   - Combines **perceptual fingerprints** (`VideoPhash`/`VideoDhash` via `compareVideoFp`, `AudioSubband` via `compareAudioFp`) with **metadata/structural signals** (`ExternalId`, normalized title + year + duration, show + season + episode, artist + title + duration) so deduplication works both with decoders (FFmpeg/GStreamer/BuiltinWav) and in metadata-only fallback mode.
   - Clusters pairwise matches deterministically using an **iterative** Disjoint Set Union (Union-Find, zero recursion) and emits a sorted `MediaDupReport` with transparent `MatchReason` bitmasks, confidence scores (`[0.0f, 1.0f]`), progress callbacks, and cooperative `CancelToken` support.

---

## 2. Blast-Radius & Compatibility Invariants

| Component / Seam | Existing Consumers | Compatibility Invariant |
| :--- | :--- | :--- |
| `libs/MediaCore/ICatalogStore.h` | `SqliteCatalogStore`, `MemoryCatalogStore`, `TestCatalogStore.cpp` | New fingerprint cache methods are implemented in both `SqliteCatalogStore` and `MemoryCatalogStore`; all existing CRUD/FTS5 methods and signatures remain unchanged. |
| `libs/MediaCore/SqliteCatalogStore.{h,cpp}` | `TestCatalogStore.cpp` | `kCurrentSchemaVersion` bumps `2U -> 3U`. `applyMigrations()` remains idempotent (`CREATE TABLE IF NOT EXISTS file_fingerprints ...` + `INSERT OR IGNORE INTO schema_migrations(version) VALUES (3)`), preserving all v1/v2 tables, FTS5 tables, and foreign keys. |
| `libs/MediaCore/MemoryCatalogStore.{h,cpp}` | `TestCatalogStore.cpp` | `kCurrentSchemaVersion` bumps `2U -> 3U` and mirrors exact `UNIQUE(source_id, rel_path, fp_kind, algo_version)` upsert/lookup/delete semantics in memory. |
| `libs/MediaCore/IMediaDecoder.h` | `MediaFingerprinter`, `TestMediaFingerprinter.cpp` | Additive enum value `MediaFpKind::VideoDhash = 4U` (optional secondary cache key) preserves existing values `VideoPhash = 2U` and `AudioSubband = 3U`. |

---

## 3. Architecture & Data Flow

### ASCII Diagram: Hybrid Media Deduplication, Caching & Ranking Pipeline

```text
+-------------------------------------------------------------------------------+
|         MEDIA DUPLICATE FINDER, RANKER & CACHE (libs/MediaCore, 0 Qt)         |
|                                                                               |
|  Inputs: Movie[] / TvShow[] / Song[]  -->  MediaDupCandidate[]                |
|        |                                                                      |
|        v                                                                      |
|  [Stage 1: Fingerprint Acquisition & Cache Lookup]                            |
|   For each candidate (check CancelToken, emit progress):                      |
|   • Lookup (sourceId, relPath, fpKind, kPerceptualAlgoVersion) in             |
|     ICatalogStore* (optional; nullptr = uncached)                             |
|   • Cache HIT iff fileSize == cached.fileSize && mtimeMs == cached.mtimeMs    |
|     -> deserializeVideoFp() / deserializeAudioFp()                            |
|   • Cache MISS or stale -> MediaFingerprinter::fingerprintVideo/Audio()       |
|     -> serialize + upsertFingerprint() into ICatalogStore*                    |
|   • Decoder unavailable/fails -> record MediaDupSkip (non-fatal) and          |
|     continue with Metadata-Only matching                                      |
|        |                                                                      |
|        v                                                                      |
|  [Stage 2: Pairwise Hybrid Matching (Same MediaDupKind)]                      |
|   • Perceptual Video: compareVideoFp(pHash) + secondary dHash agreement       |
|   • Perceptual Audio: compareAudioFp(sliding-window BER <= maxBer)            |
|   • Metadata Signals (always active; zero decoder required):                  |
|     - Exact ExternalId (imdb/tmdb/tvdb/musicbrainz/isrc) -> 0.98 confidence   |
|     - Movie: cleanTitle(title) + year + duration tolerance -> 0.85            |
|     - Episode: cleanTitle(show) + season + episode -> 0.92                    |
|     - Song: cleanTitle(artist) + cleanTitle(title) + duration -> 0.85         |
|   • Fuse signals -> confidence in [0.0, 1.0] + MatchReason bitmask            |
|   • Edge created iff confidence >= options.minConfidence                      |
|        |                                                                      |
|        v                                                                      |
|  [Stage 3: Iterative Union-Find Clustering & QualityRanker]                   |
|   • Connected components with size >= 2 -> MediaDupGroup                      |
|   • QualityRanker::scoreItem() (noexcept, 0-heap):                            |
|     - Video: pixelArea -> codecTier (AV1/HEVC > H.264 > MPEG4) ->             |
|              audioChannels -> bitrateKbps -> fileSize                         |
|     - Audio: lossless (FLAC/WAV/ALAC/APE) -> bitrateKbps ->                   |
|              sampleRateHz -> fileSize                                         |
|   • Sort group items by (qualityScore desc, fullPath asc);                    |
|     mark items[0].recommendedKeep = true; compute reclaimableBytes()          |
|   • Sort groups by (reclaimableBytes desc, items[0].fullPath asc)             |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Cache Validation, Matching & Ranking Flow

```mermaid
flowchart TD
    IN["MediaDupCandidate[]"] --> KIND{"Filter by MediaDupFilter"}
    KIND --> CACHE{"ICatalogStore != nullptr<br/>and Cache Entry Found?"}

    CACHE -->|Yes| FRESH{"fileSize & mtimeMs Match<br/>& Valid BLOB?"}
    FRESH -->|Yes| LOAD["Use Cached Fingerprint (cacheHits++)"]
    FRESH -->|No| COMPUTE["Compute via MediaFingerprinter (cacheMisses++)"]
    CACHE -->|No| COMPUTE

    COMPUTE --> OK{"DecodeError::Ok?"}
    OK -->|Yes| STORE["Serialize & upsertFingerprint()"]
    OK -->|No| SKIP["Record MediaDupSkip; Keep Metadata Signals"]
    STORE --> LOAD
    SKIP --> PAIR

    LOAD --> PAIR["Stage 2: Pairwise Perceptual + Metadata Evaluation"]
    PAIR --> CONF{"confidence >= minConfidence?"}
    CONF -->|Yes| DSU["Union-Find Merge (Iterative, 0 Recursion)"]
    CONF -->|No| NEXT["Skip Pair"]

    DSU --> RANK["Stage 3: QualityRanker::scoreItem() (noexcept, 0-heap)"]
    RANK --> OUT["Emit Sorted MediaDupReport with recommendedKeep & reclaimableBytes"]
```

---

## 4. Detailed File-by-File Design

### 4.1 SQLite Schema v3 & `ICatalogStore` Cache API

**Files updated:**
- `libs/MediaCore/IMediaDecoder.h` — add `VideoDhash = 4U` to `MediaFpKind` (preserving `VideoPhash = 2U`, `AudioSubband = 3U`).
- `libs/MediaCore/ICatalogStore.h` — add `CachedFingerprint` struct and virtual methods:
  ```cpp
  struct CachedFingerprint final {
      MediaId sourceId{};
      std::string relativePath{};
      std::uint64_t fileSize{0U};
      std::int64_t mtimeMs{0};
      std::uint8_t fpKind{0U};       ///< 1=Sha256, 2=VideoPhash, 3=AudioSubband, 4=VideoDhash.
      std::uint32_t algoVersion{0U}; ///< Algorithm version (e.g. kPerceptualAlgoVersion).
      std::uint64_t durationMs{0U};  ///< Probed or decoded media duration in ms.
      std::vector<std::uint8_t> payload{}; ///< Deterministic big-endian fingerprint BLOB.
  };
  ```
  Methods on `ICatalogStore` (all function names `< 30` chars):
  - `[[nodiscard]] virtual CatalogError upsertFingerprint(const CachedFingerprint& record) = 0;`
  - `[[nodiscard]] virtual CatalogError findFingerprint(MediaId sourceId, std::string_view relPath, std::uint8_t fpKind, std::uint32_t algoVersion, CachedFingerprint& outRecord) const = 0;`
  - `[[nodiscard]] virtual CatalogError removeFingerprint(MediaId sourceId, std::string_view relPath) = 0;`
- `libs/MediaCore/SqliteCatalogStore.{h,cpp}`:
  - Bump `kCurrentSchemaVersion{3U}`.
  - Extend `applyMigrations()` DDL with:
    ```sql
    CREATE TABLE IF NOT EXISTS file_fingerprints (
        id INTEGER PRIMARY KEY AUTOINCREMENT,
        source_id INTEGER NOT NULL,
        rel_path TEXT NOT NULL,
        file_size INTEGER NOT NULL,
        mtime_ms INTEGER NOT NULL,
        fp_kind INTEGER NOT NULL,
        algo_version INTEGER NOT NULL,
        duration_ms INTEGER NOT NULL DEFAULT 0,
        payload BLOB NOT NULL,
        UNIQUE(source_id, rel_path, fp_kind, algo_version)
    );
    CREATE INDEX IF NOT EXISTS idx_fp_source_path
        ON file_fingerprints(source_id, rel_path);
    INSERT OR IGNORE INTO schema_migrations(version) VALUES (3);
    ```
  - Implement `upsertFingerprint()` (`INSERT INTO ... ON CONFLICT(source_id, rel_path, fp_kind, algo_version) DO UPDATE SET ...`), `findFingerprint()` (parameterized `SELECT`, bounded BLOB size check `<= 65536` bytes), and `removeFingerprint()` (`DELETE FROM file_fingerprints WHERE source_id=?1 AND rel_path=?2`).
  - Maintain identical stub behavior when `TFM_HAS_SQLITE3` is not defined.
- `libs/MediaCore/MemoryCatalogStore.{h,cpp}`:
  - Bump `kCurrentSchemaVersion{3U}`.
  - Store `std::map<FingerprintKey, CachedFingerprint>` keyed by `(sourceId, relativePath, fpKind, algoVersion)` and implement `upsertFingerprint`, `findFingerprint`, `removeFingerprint`.
- **Protocol/Schema Spec Sync (`docs/protocols/catalog_schema_v3.md`):**
  - Created in the same change as the SQLite migration. Documents v1, v2, and v3 tables, `file_fingerprints` column types/constraints, `fp_kind` registry (`1=Sha256`, `2=VideoPhash`, `3=AudioSubband`, `4=VideoDhash`), big-endian BLOB layout, invalidation rules, and v2->v3 idempotent upgrade guarantees.

---

### 4.2 `libs/MediaCore/MediaDuplicateFinder.{h,cpp}`

**Strong Value Objects & Enums (enums instead of booleans):**
- `enum class MediaDupKind : std::uint8_t { Video = 0U, Audio };`
- `enum class MediaDupFilter : std::uint8_t { All = 0U, VideoOnly, AudioOnly };`
- `enum class MatchReason : std::uint8_t` (bitmask values: `None = 0U`, `VideoPerceptual = 1U << 0U`, `AudioPerceptual = 1U << 1U`, `ExternalId = 1U << 2U`, `TitleAndDuration = 1U << 3U`, `EpisodeNumber = 1U << 4U`) with `noexcept` zero-heap helpers `hasReason()` and `addReason()`.
- `enum class MediaDupStage : std::uint8_t { Fingerprinting = 0U, Matching, Clustering, Done };`
- `enum class PerceptualMode : std::uint8_t { Enabled = 0U, MetadataOnly };`

**Configuration & Data Structures:**
- `struct MediaDupOptions final`:
  - `MediaDupFilter filter{MediaDupFilter::All};`
  - `PerceptualMode perceptualMode{PerceptualMode::Enabled};`
  - `float minConfidence{0.75f};` *(clamped to `[0.10f, 1.0f]`)*
  - `std::size_t videoSamples{MediaFingerprinter::kDefaultVideoSamples};`
  - `std::uint32_t audioMaxSec{MediaFingerprinter::kDefaultAudioMaxSec};`
  - `VideoFpCompareOpts videoCompare{};`
  - `AudioFpCompareOpts audioCompare{};`
  - `MediaScanSettings scanSettings{};` *(provides `cleanTitle()` token list for title normalization)*
- `struct MediaDupCandidate final`:
  - `MediaDupKind kind{MediaDupKind::Video};`
  - `MediaId sourceId{};`
  - `MediaId entityId{};`
  - `std::string relativePath{};`
  - `std::string fullPath{};`
  - `std::string title{};` *(movie title, episode title, or song title)*
  - `std::string secondaryTitle{};` *(TV show title for episodes, or artist name for songs)*
  - `std::uint16_t year{0U};`
  - `std::uint16_t seasonNumber{0U};`
  - `std::uint16_t episodeNumber{0U};`
  - `std::vector<ExternalId> externalIds{};`
  - `tfm::file::FileSize fileSize{};`
  - `tfm::file::FileTimestamp mtime{};`
  - `TechInfo tech{};`
  - `std::optional<MediaFingerprint> precomputedFp{};` *(allows callers/tests to inject fingerprints directly)*
- `struct MediaDupItem final`:
  - `MediaDupCandidate candidate{};`
  - `std::uint64_t qualityScore{0U};`
  - `bool recommendedKeep{false};`
- `struct MediaDupGroup final`:
  - `MediaDupKind kind{MediaDupKind::Video};`
  - `float confidence{0.0f};`
  - `std::uint8_t reasonMask{0U};` *(bitmask of `MatchReason`)*
  - `std::vector<MediaDupItem> items{};` *(sorted: `qualityScore` desc, then `fullPath` asc; `items[0].recommendedKeep == true`)*
  - `[[nodiscard]] std::uint64_t reclaimableBytes() const noexcept;` *(sum of `fileSize` for all items with `!recommendedKeep`)*
- `struct MediaDupSkip final`, `struct MediaDupProgress final`, `using MediaDupProgressFn = std::function<void(const MediaDupProgress&)>;`
- `struct MediaDupReport final`:
  - `std::vector<MediaDupGroup> groups{};` *(sorted: `reclaimableBytes()` desc, then `items[0].candidate.fullPath` asc)*
  - `std::vector<MediaDupSkip> skipped{};`
  - `std::uint64_t candidatesEvaluated{0U};`
  - `std::uint64_t cacheHits{0U};`
  - `std::uint64_t cacheMisses{0U};`
  - `std::uint64_t totalReclaimableBytes{0U};`

**`QualityRanker` Class (`noexcept`, zero heap):**
- `[[nodiscard]] static std::uint8_t codecTierVideo(std::string_view codec) noexcept;`
  - Uses locale-independent ASCII case-insensitive substring/token checks (`av1`/`av01` -> `4`, `hevc`/`h265`/`h.265`/`hvc1`/`hev1` -> `3`, `h264`/`h.264`/`avc`/`avc1` -> `2`, `vp9`/`vp09` -> `3`, other known -> `1`, empty -> `0`).
- `[[nodiscard]] static bool isLosslessAudio(std::string_view codec, std::string_view container) noexcept;`
  - Recognizes `flac`, `wav`, `pcm`, `alac`, `ape`, `wv`, `wavpack`, `aiff`, `dsd` case-insensitively without heap allocation.
- `[[nodiscard]] static std::uint64_t scoreVideo(const TechInfo& tech, std::uint64_t fileSizeBytes) noexcept;`
  - Packed lexicographical 64-bit score (guaranteed monotonic hierarchy without float precision loss):
    - Bits `40..63`: resolution tier / clamped pixel area (`width * height`, scaled to fit 24 bits: `min(pixelArea / 256, 0xFFFFFF)` -> `2160p > 1080p > 720p > 480p > unknown`).
    - Bits `36..39`: video codec tier (`0..4`).
    - Bits `32..35`: clamped audio channels (`0..15`, so `8ch/7.1 > 6ch/5.1 > 2ch > 1ch`).
    - Bits `16..31`: clamped bitrate (`bitrateKbps`, capped at `0xFFFF`).
    - Bits `0..15`: log/scaled file size tiebreaker (`min(fileSizeBytes / (1024 * 1024), 0xFFFF)` MiB).
- `[[nodiscard]] static std::uint64_t scoreAudio(const TechInfo& tech, std::uint64_t fileSizeBytes) noexcept;`
  - Packed lexicographical 64-bit score:
    - Bit `60`: lossless flag (`1` for FLAC/WAV/ALAC/APE, `0` for lossy).
    - Bits `44..59`: clamped `bitrateKbps` (`320 > 256 > 192 > 128`).
    - Bits `24..43`: clamped `sampleRateHz` (`96000 > 48000 > 44100`).
    - Bits `20..23`: clamped `audioChannels`.
    - Bits `0..19`: scaled file size tiebreaker (`min(fileSizeBytes / 1024, 0xFFFFF)` KiB).
- `[[nodiscard]] static std::uint64_t scoreItem(MediaDupKind kind, const TechInfo& tech, std::uint64_t fileSizeBytes) noexcept;`

**`MediaDuplicateFinder` Class:**
- Entity conversion helpers:
  - `[[nodiscard]] static std::vector<MediaDupCandidate> fromMovies(std::string_view rootDir, const std::vector<Movie>& movies);`
  - `[[nodiscard]] static std::vector<MediaDupCandidate> fromTvShows(std::string_view rootDir, const std::vector<TvShow>& shows);`
  - `[[nodiscard]] static std::vector<MediaDupCandidate> fromSongs(std::string_view rootDir, const std::vector<Song>& songs);`
- Normalization & Pairwise Matcher:
  - `[[nodiscard]] static std::string normalizeTitle(std::string_view raw, const MediaScanSettings& settings);`
    - Runs `settings.cleanTitle(raw)`, lowercases ASCII, collapses whitespace, strips non-alphanumeric ASCII punctuation (zero `std::regex`, STR37-C compliant).
  - `[[nodiscard]] static MediaPairMatch matchPair(const MediaDupCandidate& a, const MediaFingerprint* fpA, const MediaDupCandidate& b, const MediaFingerprint* fpB, const MediaDupOptions& options);`
    - Evaluates perceptual similarity (when both fingerprints are present and non-empty):
      - Video: `compareVideoFp` on `videoPhashes`; if `videoDhashes` are also present, require dHash agreement or blend `0.80f * pHashSim + 0.20f * dHashSim` to suppress false positives on dark/uniform frames.
      - Audio: `compareAudioFp` on `audioSubHashes`; valid perceptual match when `durationCompatible && overlapFrames >= minOverlapFrames && bestBer <= maxBer`.
    - Evaluates metadata signals:
      - Shared non-empty `ExternalId` (same `provider` and ASCII case-insensitive `id`, excluding empty IDs) -> `ExternalId` (`0.98f`).
      - TV Episode: `seasonNumber > 0 || episodeNumber > 0`, matching `seasonNumber && episodeNumber` and non-empty equal normalized `secondaryTitle` (show name) -> `EpisodeNumber` (`0.92f`).
      - Movie: non-empty equal normalized `title`, compatible year (both absent or equal), and compatible duration (when both durations > 0) -> `TitleAndDuration` (`0.85f`).
      - Song: non-empty equal normalized `secondaryTitle` (artist) and `title`, and compatible duration (when both > 0) -> `TitleAndDuration` (`0.85f`).
    - Confidence fusion: takes `max(perceptualConf, metadataConf)` and applies a small multi-signal boost (`+0.05f`, capped at `1.0f`) when **both** perceptual and metadata signals agree.
    - Guard against false-positive title-only collision when perceptual fingerprints are present and **strongly disagree** (e.g. `durationCompatible == false` or perceptual video similarity `< 0.20f` / audio `bestBer > 0.45f` with sufficient frames): cap `TitleAndDuration` confidence below `minConfidence` (while still honoring explicit `ExternalId`).
- Main Entrypoint:
  - `[[nodiscard]] static tfm::file::FileError find(const tfm::file::IFileSystem& fs, const IMediaDecoder* decoder, ICatalogStore* cacheStore, const std::vector<MediaDupCandidate>& candidates, const MediaDupOptions& options, const tfm::file::CancelToken& cancel, MediaDupReport& outReport, MediaDupProgressFn progressFn = {});`

---

## 5. Safety, Compliance & MC/DC Test Matrix

### 5.1 Static & Runtime Safety Invariants
- **Zero Qt** in `libs/MediaCore` (`enforce_zero_qt`).
- **Zero heap in `QualityRanker`** (`scoreVideo`, `scoreAudio`, `scoreItem`, `codecTierVideo`, `isLosslessAudio` all `noexcept`, verified with `ZeroHeapGuard`).
- **Iterative Union-Find** (zero recursion -> zero stack-overflow risk on large libraries).
- **Zero `std::regex`** in title normalization or codec parsing; locale-independent ASCII helpers only (SEI CERT STR37-C).
- **Bounded BLOB deserialization** in `SqliteCatalogStore::findFingerprint()` (rejects negative/oversized BLOBs before allocating; `deserializeVideoFp` / `deserializeAudioFp` reject invalid lengths).
- **All function names `< 30` chars**, `{}` on every `if`, explicit `static_cast` (MISRA 7.0.6 / CERT INT31-C), full Doxygen on public APIs.

### 5.2 Test Matrix

#### A. `tests/MediaCoreTests/TestCatalogStore.cpp` (Additive Extensions)

| Test Case | Coverage Focus |
| :--- | :--- |
| `SchemaVersionIsV3AndMigrationV2ToV3IsIdempotent` | Creates a real v2 SQLite DB (missing `file_fingerprints`), re-opens with `SqliteCatalogStore::open()`, verifies upgrade to `schemaVersion() == 3U`, existing movies/songs preserved, and `file_fingerprints` works. |
| `FingerprintCacheUpsertFindOverwriteAndRemove` | Runs against both `MemoryCatalogStore` and `SqliteCatalogStore`: upsert, find, `UNIQUE(source_id, rel_path, fp_kind, algo_version)` overwrite, `NotFound` on missing/wrong `fpKind`/`algoVersion`, and `removeFingerprint`. |

#### B. `tests/MediaCoreTests/TestMediaDuplicateFinder.cpp` (New Test File)

| Test Case | Coverage Focus |
| :--- | :--- |
| `VideoPerceptual720pVs1080pMatchesAndRanks1080pKeep` | Mock `IMediaDecoder` emitting slightly perturbed 720p H.264 vs 1080p HEVC frames -> matches via `VideoPerceptual`, clusters into 1 group, marks 1080p HEVC `recommendedKeep = true`, computes exact `reclaimableBytes()`. |
| `AudioPerceptualWavVsCompressedMatchesAndRanksFlacKeep` | Offline `BuiltinWavDecoder` / mock decoder for 128 kbps MP3 vs lossless FLAC of same synthetic song -> matches via `AudioPerceptual`, ranks FLAC as `recommendedKeep = true`. |
| `DifferentVideoAndAudioDoNotFalseMatch` | Distinct video patterns and distinct audio frequencies -> 0 duplicate groups. |
| `MetadataFallbackMatchesExternalIdMovieEpisodeAndSongWithoutDecoder` | `decoder == nullptr`, `PerceptualMode::MetadataOnly`: tests IMDb/TMDb/MusicBrainz `ExternalId`, Movie `cleanTitle + year + duration`, TV `show + S/E`, and Song `artist + title + duration`. |
| `CacheHitAndInvalidationOnMtimeOrSizeChange` | Runs `find()` twice with `SqliteCatalogStore` (and `MemoryCatalogStore`): Run 1 populates cache (`cacheMisses == 2, cacheHits == 0`); Run 2 hits cache without invoking decoder (`cacheHits == 2, decodeCalls == 0`); mutating `mtime` or `fileSize` triggers recompute and cache refresh. |
| `QualityRankerHierarchyAndZeroHeapGuard` | Verifies `QualityRanker` under `ZeroHeapGuard` (0 allocations) across Video (`2160p > 1080p > 720p`, `AV1 > HEVC > H264`, `7.1 > 5.1 > 2.0`, bitrate, size) and Audio (`FLAC/WAV/ALAC > 320k MP3 > 128k MP3`, `96kHz > 44.1kHz`, size). |
| `McdcBoundaryVectorsUnionFindFaultInjectionAndCancel` | MC/DC independence vectors on duration filter, confidence threshold, `MediaDupFilter` (`VideoOnly`/`AudioOnly`), 3-way transitive Union-Find clustering, decoder `IoError`/`Timeout` isolation into `skipped` with metadata fallback, and mid-run `CancelToken` abort. |

---

## 6. Verifiable Execution Steps (`Step -> verify: [check]`)

| Substep | Action | Verification Check |
| :--- | :--- | :--- |
| **5.1** | Add `MediaFpKind::VideoDhash`, `CachedFingerprint`, and `ICatalogStore` cache methods; implement SQLite `v2 -> v3` migration + cache CRUD in `SqliteCatalogStore` and `MemoryCatalogStore`; create `docs/protocols/catalog_schema_v3.md`. | `TestCatalogStore` passes (including real v2 -> v3 SQLite upgrade test) with zero warnings. |
| **5.2** | Implement `libs/MediaCore/MediaDuplicateFinder.{h,cpp}` (`QualityRanker`, hybrid perceptual + metadata matcher, cache lookup/invalidation, iterative Union-Find clustering, entity converters) and register in `libs/MediaCore/CMakeLists.txt`. | `MediaCore` compiles cleanly under `-Wall -Wextra -pedantic -Werror` (and `/W4` on MSVC) with zero Qt dependencies. |
| **5.3** | Create `tests/MediaCoreTests/TestMediaDuplicateFinder.cpp` and register in `tests/MediaCoreTests/CMakeLists.txt`. | All `TestMediaCore` tests pass (including `ZeroHeapGuard`, cache invalidation, ranking, MC/DC, fault injection, and cancellation). |
| **5.4** | Run full CTest suite, Clang/GCC ASan/UBSan (`TestMediaCore`), and static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`). | 100% green across full CTest, sanitizers, and all static compliance checks; zero disabled or weakened tests. |
