/// @file MediaDuplicateFinder.h
/// @brief Hybrid perceptual + metadata media deduplicator, quality ranker, and cache orchestrator.
#pragma once

#include <cstddef>
#include <cstdint>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "CancelToken.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "IMediaDecoder.h"
#include "MediaEntities.h"
#include "MediaFingerprinter.h"
#include "MediaScanSettings.h"
#include "MediaValueObjects.h"
#include "PerceptualHash.h"

namespace tfm::file {
class IFileSystem;
} // namespace tfm::file

namespace tfm::media {

class ICatalogStore;

/// @enum MediaDupKind
/// @brief Broad media content class compared within MediaDuplicateFinder.
enum class MediaDupKind : std::uint8_t {
    Video = 0U, ///< Movies and TV episodes.
    Audio       ///< Music tracks and standalone audio files.
};

/// @enum MediaDupFilter
/// @brief Filter restricting which media kinds are evaluated in a deduplication pass.
enum class MediaDupFilter : std::uint8_t {
    All = 0U,  ///< Evaluate both Video and Audio candidates.
    VideoOnly, ///< Evaluate Video candidates only.
    AudioOnly  ///< Evaluate Audio candidates only.
};

/// @enum PerceptualMode
/// @brief Controls whether perceptual decoding/fingerprinting is active or metadata-only.
enum class PerceptualMode : std::uint8_t {
    Enabled = 0U, ///< Use cache + IMediaDecoder / BuiltinWavDecoder + metadata signals.
    MetadataOnly  ///< Skip decoding; match purely on ExternalId, title/year/duration, or S/E.
};

/// @enum MatchReason
/// @brief Bitmask flags explaining why two media items were matched as duplicates.
enum class MatchReason : std::uint8_t {
    None = 0U,
    VideoPerceptual = 1U << 0U,  ///< Temporal 2D DCT pHash / dHash similarity.
    AudioPerceptual = 1U << 1U,  ///< Sliding-window Haitsma-Kalker spectral BER.
    ExternalId = 1U << 2U,       ///< Shared non-empty ExternalId (IMDb/TMDb/TVDb/MB/etc.).
    TitleAndDuration = 1U << 3U, ///< Normalized title (+ year/artist) and duration tolerance.
    EpisodeNumber = 1U << 4U     ///< Normalized show title + matching season and episode number.
};

/// @brief Test whether a MatchReason bit is set in a reason bitmask.
/// @param[in] mask Combined MatchReason bitmask.
/// @param[in] flag Single MatchReason bit to test.
/// @return True if flag is present in mask.
[[nodiscard]] constexpr bool hasReason(std::uint8_t mask, MatchReason flag) noexcept {
    return (mask & static_cast<std::uint8_t>(flag)) != 0U;
}

/// @brief Set a MatchReason bit in a reason bitmask.
/// @param[in] mask Existing bitmask.
/// @param[in] flag Flag to OR into mask.
/// @return Updated bitmask.
[[nodiscard]] constexpr std::uint8_t addReason(std::uint8_t mask, MatchReason flag) noexcept {
    return static_cast<std::uint8_t>(mask | static_cast<std::uint8_t>(flag));
}

/// @enum MediaDupStage
/// @brief Pipeline phase reported through MediaDupProgress callbacks.
enum class MediaDupStage : std::uint8_t {
    Fingerprinting = 0U, ///< Loading cached or computing fresh perceptual fingerprints.
    Matching,            ///< Evaluating pairwise perceptual and metadata similarity.
    Clustering,          ///< Merging connected components and ranking copy quality.
    Done                 ///< Deduplication pass completed.
};

/// @struct MediaDupOptions
/// @brief Configuration thresholds and policies for MediaDuplicateFinder::find().
struct MediaDupOptions final {
    MediaDupFilter filter{MediaDupFilter::All};                         ///< Kind filter.
    PerceptualMode perceptualMode{PerceptualMode::Enabled};             ///< Perceptual vs metadata-only.
    float minConfidence{0.75F};                                         ///< Threshold in [0.10, 1.0].
    std::size_t videoSamples{MediaFingerprinter::kDefaultVideoSamples}; ///< Keyframe sample count.
    std::uint32_t audioMaxSec{MediaFingerprinter::kDefaultAudioMaxSec}; ///< Max audio decode seconds.
    VideoFpCompareOpts videoCompare{};                                  ///< Video comparison tolerances.
    AudioFpCompareOpts audioCompare{};                                  ///< Audio comparison tolerances.
    MediaScanSettings scanSettings{};                                   ///< Title cleaning token list.
};

/// @struct MediaDupCandidate
/// @brief Single media file candidate submitted to MediaDuplicateFinder::find().
struct MediaDupCandidate final {
    MediaDupKind kind{MediaDupKind::Video};         ///< Video or Audio candidate class.
    MediaId sourceId{};                             ///< Owning DataSource ID (used in cache key).
    MediaId entityId{};                             ///< Optional catalog entity ID.
    std::string relativePath{};                     ///< Root-relative normalized path (cache key).
    std::string fullPath{};                         ///< Full filesystem path used for decoding.
    std::string title{};                            ///< Movie title, episode title, or song title.
    std::string secondaryTitle{};                   ///< TV show title (episodes) or artist (songs).
    std::uint16_t year{0U};                         ///< Release year (0 if unknown).
    std::uint16_t seasonNumber{0U};                 ///< Season number (TV episodes).
    std::uint16_t episodeNumber{0U};                ///< Episode number (TV episodes).
    std::vector<ExternalId> externalIds{};          ///< External provider identifiers.
    tfm::file::FileSize fileSize{};                 ///< Physical file size in bytes.
    tfm::file::FileTimestamp mtime{};               ///< Last modification UTC epoch ms.
    TechInfo tech{};                                ///< Probed resolution/codec/bitrate/duration.
    std::optional<MediaFingerprint> precomputedFp{}; ///< Optional pre-supplied fingerprint.
};

/// @struct MediaPairMatch
/// @brief Detailed similarity outcome between two MediaDupCandidate entries.
struct MediaPairMatch final {
    float confidence{0.0F};          ///< Fused match confidence in [0.0, 1.0].
    float perceptualScore{0.0F};     ///< Perceptual-only similarity in [0.0, 1.0].
    float metadataScore{0.0F};       ///< Metadata-only similarity in [0.0, 1.0].
    std::uint8_t reasonMask{0U};     ///< Bitmask of MatchReason flags.
    bool isDuplicate{false};         ///< True iff confidence >= options.minConfidence.
};

/// @struct MediaDupItem
/// @brief Ranked copy belonging to a confirmed MediaDupGroup.
struct MediaDupItem final {
    MediaDupCandidate candidate{};   ///< Original candidate metadata and path.
    std::uint64_t qualityScore{0U};  ///< Deterministic QualityRanker score.
    bool recommendedKeep{false};     ///< True for the highest-quality copy in the group.
};

/// @struct MediaDupGroup
/// @brief Cluster of two or more duplicate media files ranked by technical quality.
struct MediaDupGroup final {
    MediaDupKind kind{MediaDupKind::Video}; ///< Media kind shared by group members.
    float confidence{0.0F};                 ///< Peak match confidence within the cluster.
    std::uint8_t reasonMask{0U};            ///< Union of MatchReason flags across cluster edges.
    std::vector<MediaDupItem> items{};      ///< Sorted by (qualityScore desc, fullPath asc).

    /// @brief Compute total bytes reclaimable by deleting all non-recommended copies.
    /// @return Sum of fileSize for items where recommendedKeep is false.
    [[nodiscard]] std::uint64_t reclaimableBytes() const noexcept;
};

/// @struct MediaDupSkip
/// @brief Non-fatal fingerprinting error isolated during deduplication.
struct MediaDupSkip final {
    std::string fullPath{};                    ///< Path whose perceptual decode failed.
    DecodeError error{DecodeError::IoError};   ///< Failure status code.
};

/// @struct MediaDupProgress
/// @brief Progress snapshot emitted during MediaDuplicateFinder::find().
struct MediaDupProgress final {
    MediaDupStage stage{MediaDupStage::Fingerprinting}; ///< Current pipeline stage.
    std::uint64_t completed{0U};                        ///< Completed units in stage.
    std::uint64_t total{0U};                            ///< Total units in stage.
};

/// @brief Callback invoked with deduplication progress updates.
using MediaDupProgressFn = std::function<void(const MediaDupProgress&)>;

/// @struct MediaDupReport
/// @brief Deterministic summary returned by MediaDuplicateFinder::find().
struct MediaDupReport final {
    std::vector<MediaDupGroup> groups{};     ///< Duplicate clusters (reclaimableBytes desc).
    std::vector<MediaDupSkip> skipped{};     ///< Non-fatal perceptual decode failures.
    std::uint64_t candidatesEvaluated{0U};   ///< Candidates matching options.filter.
    std::uint64_t cacheHits{0U};             ///< Fingerprints loaded from ICatalogStore cache.
    std::uint64_t cacheMisses{0U};           ///< Fingerprints freshly computed via decoder.
    std::uint64_t totalReclaimableBytes{0U}; ///< Sum of reclaimableBytes() across groups.
};

/// @class QualityRanker
/// @brief Pure, zero-heap deterministic quality scorer for video and audio copies.
class QualityRanker final {
public:
    /// @brief Classify a video codec string into a monotonic quality tier [0..4].
    /// @param[in] codec Video codec slug (e.g. "av1", "hevc", "h264", "mpeg4").
    /// @return Tier value: 4=AV1, 3=HEVC/VP9, 2=H.264/AVC, 1=other non-empty, 0=empty.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static std::uint8_t codecTierVideo(std::string_view codec) noexcept;

    /// @brief Determine whether an audio codec or container represents lossless audio.
    /// @param[in] codec Audio codec slug (e.g. "flac", "pcm_s16le", "alac", "mp3").
    /// @param[in] container Container slug (e.g. "flac", "wav", "mp3").
    /// @return True if lossless; false otherwise.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool isLosslessAudio(std::string_view codec,
                                              std::string_view container) noexcept;

    /// @brief Compute a lexicographical 64-bit quality score for a video copy.
    /// @param[in] tech Probed technical metadata.
    /// @param[in] fileSizeBytes Physical file size in bytes.
    /// @return Monotonic quality score (higher is better).
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static std::uint64_t scoreVideo(const TechInfo& tech,
                                                  std::uint64_t fileSizeBytes) noexcept;

    /// @brief Compute a lexicographical 64-bit quality score for an audio copy.
    /// @param[in] tech Probed technical metadata.
    /// @param[in] fileSizeBytes Physical file size in bytes.
    /// @return Monotonic quality score (higher is better).
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static std::uint64_t scoreAudio(const TechInfo& tech,
                                                  std::uint64_t fileSizeBytes) noexcept;

    /// @brief Dispatch quality scoring by MediaDupKind.
    /// @param[in] kind Video or Audio.
    /// @param[in] tech Probed technical metadata.
    /// @param[in] fileSizeBytes Physical file size in bytes.
    /// @return Monotonic quality score (higher is better).
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static std::uint64_t scoreItem(MediaDupKind kind,
                                                 const TechInfo& tech,
                                                 std::uint64_t fileSizeBytes) noexcept;
};

/// @class MediaDuplicateFinder
/// @brief Zero-Qt hybrid perceptual and metadata media duplicate detector with cache support.
class MediaDuplicateFinder final {
public:
    /// @brief Convert indexed Movie entities into Video MediaDupCandidate entries.
    /// @param[in] rootDir Library root directory path used to build fullPath.
    /// @param[in] movies Movie entities containing primary video MediaFiles.
    /// @return Candidate list ready for find().
    [[nodiscard]] static std::vector<MediaDupCandidate> fromMovies(
        std::string_view rootDir,
        const std::vector<Movie>& movies);

    /// @brief Convert indexed TvShow hierarchies into Video MediaDupCandidate entries.
    /// @param[in] rootDir Library root directory path used to build fullPath.
    /// @param[in] shows TvShow entities with Seasons and Episodes.
    /// @return Candidate list ready for find().
    [[nodiscard]] static std::vector<MediaDupCandidate> fromTvShows(
        std::string_view rootDir,
        const std::vector<TvShow>& shows);

    /// @brief Convert indexed Song entities into Audio MediaDupCandidate entries.
    /// @param[in] rootDir Library root directory path used to build fullPath.
    /// @param[in] songs Song entities containing primary audio MediaFiles.
    /// @return Candidate list ready for find().
    [[nodiscard]] static std::vector<MediaDupCandidate> fromSongs(
        std::string_view rootDir,
        const std::vector<Song>& songs);

    /// @brief Normalize a media title or artist name using cleanTitleTokens and ASCII folding.
    /// @param[in] raw Raw title or filename stem.
    /// @param[in] settings MediaScanSettings supplying cleanTitleTokens.
    /// @return Lowercase ASCII alphanumeric normalized key with single spaces.
    [[nodiscard]] static std::string normalizeTitle(std::string_view raw,
                                                    const MediaScanSettings& settings);

    /// @brief Evaluate perceptual and metadata similarity between two candidates.
    /// @param[in] a First candidate.
    /// @param[in] fpA Optional perceptual fingerprint for a (may be nullptr).
    /// @param[in] b Second candidate.
    /// @param[in] fpB Optional perceptual fingerprint for b (may be nullptr).
    /// @param[in] options Comparison tolerances and confidence threshold.
    /// @return Detailed pairwise match score, reasons, and duplicate verdict.
    [[nodiscard]] static MediaPairMatch matchPair(const MediaDupCandidate& a,
                                                  const MediaFingerprint* fpA,
                                                  const MediaDupCandidate& b,
                                                  const MediaFingerprint* fpB,
                                                  const MediaDupOptions& options);

    /// @brief Run hybrid perceptual + metadata deduplication, caching, clustering, and ranking.
    /// @param[in] fs Filesystem seam used by BuiltinWavDecoder for WAV files.
    /// @param[in] decoder Optional IMediaDecoder for compressed media (nullptr = WAV + metadata).
    /// @param[in,out] cacheStore Optional ICatalogStore for SQLite/memory fingerprint caching.
    /// @param[in] candidates Input media candidates.
    /// @param[in] options Filter, perceptual mode, thresholds, and title settings.
    /// @param[in] cancel Cooperative cancellation token.
    /// @param[out] outReport Cleared and populated with ranked duplicate groups and stats.
    /// @param[in] progressFn Optional progress callback.
    /// @return FileError::Ok on completion, or FileError::IoError if canceled.
    [[nodiscard]] static tfm::file::FileError find(
        const tfm::file::IFileSystem& fs,
        const IMediaDecoder* decoder,
        ICatalogStore* cacheStore,
        const std::vector<MediaDupCandidate>& candidates,
        const MediaDupOptions& options,
        const tfm::file::CancelToken& cancel,
        MediaDupReport& outReport,
        MediaDupProgressFn progressFn = {});
};

} // namespace tfm::media
