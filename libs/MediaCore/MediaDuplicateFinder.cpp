/// @file MediaDuplicateFinder.cpp
/// @brief Implementation of QualityRanker and hybrid MediaDuplicateFinder with cache integration.
#include "MediaDuplicateFinder.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "CancelToken.h"
#include "FileTypes.h"
#include "ICatalogStore.h"
#include "IFileSystem.h"
#include "IMediaDecoder.h"
#include "MediaEntities.h"
#include "MediaFingerprinter.h"
#include "MediaScanSettings.h"
#include "MediaValueObjects.h"
#include "PerceptualHash.h"

namespace tfm::media {

namespace {

constexpr float kMinConfidenceClamp{0.10F};
constexpr float kMaxConfidenceClamp{1.00F};
constexpr float kExternalIdConfidence{0.98F};
constexpr float kEpisodeNumberConfidence{0.92F};
constexpr float kTitleDurationConfidence{0.85F};
constexpr float kMultiSignalBoost{0.05F};
constexpr float kVideoPerceptualDisagreeMax{0.20F};
constexpr float kAudioPerceptualDisagreeMinBer{0.45F};

bool containsAsciiIgnoreCase(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty() || needle.size() > haystack.size()) {
        return false;
    }
    const std::size_t limit{haystack.size() - needle.size()};
    for (std::size_t idx{0U}; idx <= limit; ++idx) {
        if (tfm::file::equalsIgnoreCase(haystack.substr(idx, needle.size()), needle)) {
            return true;
        }
    }
    return false;
}

bool isAsciiAlnum(char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9');
}

float clampConfidence(float value) noexcept {
    if (!std::isfinite(value)) {
        return 0.75F;
    }
    if (value < kMinConfidenceClamp) {
        return kMinConfidenceClamp;
    }
    if (value > kMaxConfidenceClamp) {
        return kMaxConfidenceClamp;
    }
    return value;
}

std::string joinRootPath(std::string_view rootDir, std::string_view relPath) {
    if (rootDir.empty()) {
        return std::string{relPath};
    }
    if (relPath.empty()) {
        return std::string{rootDir};
    }
    std::string out{rootDir};
    const char last{out.back()};
    if (last != '/' && last != '\\') {
        out.push_back('/');
    }
    if (!relPath.empty() && (relPath.front() == '/' || relPath.front() == '\\')) {
        relPath.remove_prefix(1U);
    }
    out.append(relPath);
    return out;
}

bool passesFilter(MediaDupKind kind, MediaDupFilter filter) noexcept {
    if (filter == MediaDupFilter::All) {
        return true;
    }
    if (filter == MediaDupFilter::VideoOnly) {
        return kind == MediaDupKind::Video;
    }
    return kind == MediaDupKind::Audio;
}

bool durationsCompatible(std::uint64_t durA,
                         std::uint64_t durB,
                         float minRatio,
                         std::uint64_t maxDiffMs) noexcept {
    if (durA == 0U || durB == 0U) {
        return true;
    }
    const std::uint64_t hi{std::max(durA, durB)};
    const std::uint64_t lo{std::min(durA, durB)};
    const std::uint64_t diff{hi - lo};
    if (diff <= maxDiffMs) {
        return true;
    }
    const float ratio{static_cast<float>(lo) / static_cast<float>(hi)};
    return ratio >= minRatio;
}

bool hasSharedExternalId(const std::vector<ExternalId>& idsA,
                         const std::vector<ExternalId>& idsB) noexcept {
    for (const ExternalId& a : idsA) {
        if (a.id.empty()) {
            continue;
        }
        for (const ExternalId& b : idsB) {
            if (b.id.empty()) {
                continue;
            }
            if (a.provider == b.provider && tfm::file::equalsIgnoreCase(a.id, b.id)) {
                return true;
            }
        }
    }
    return false;
}

bool tryLoadCachedFp(const ICatalogStore& store,
                     const MediaDupCandidate& cand,
                     MediaFingerprint& outFp) {
    if (cand.relativePath.empty()) {
        return false;
    }
    outFp = MediaFingerprint{};
    if (cand.kind == MediaDupKind::Video) {
        CachedFingerprint pRec{};
        if (store.findFingerprint(cand.sourceId,
                                  cand.relativePath,
                                  static_cast<std::uint8_t>(MediaFpKind::VideoPhash),
                                  kPerceptualAlgoVersion,
                                  pRec) != CatalogError::Ok) {
            return false;
        }
        if (pRec.fileSize != cand.fileSize.value() || pRec.mtimeMs != cand.mtime.value()) {
            return false;
        }
        if (!deserializeVideoFp(pRec.payload.data(), pRec.payload.size(), outFp.videoPhashes) ||
            outFp.videoPhashes.empty()) {
            return false;
        }
        outFp.kind = MediaFpKind::VideoPhash;
        outFp.algoVersion = pRec.algoVersion;
        outFp.durationMs = pRec.durationMs;

        // Optional secondary dHash cache row.
        CachedFingerprint dRec{};
        if (store.findFingerprint(cand.sourceId,
                                  cand.relativePath,
                                  static_cast<std::uint8_t>(MediaFpKind::VideoDhash),
                                  kPerceptualAlgoVersion,
                                  dRec) == CatalogError::Ok &&
            dRec.fileSize == cand.fileSize.value() && dRec.mtimeMs == cand.mtime.value()) {
            (void)deserializeVideoFp(dRec.payload.data(), dRec.payload.size(), outFp.videoDhashes);
        }
        return true;
    }

    CachedFingerprint aRec{};
    if (store.findFingerprint(cand.sourceId,
                              cand.relativePath,
                              static_cast<std::uint8_t>(MediaFpKind::AudioSubband),
                              kPerceptualAlgoVersion,
                              aRec) != CatalogError::Ok) {
        return false;
    }
    if (aRec.fileSize != cand.fileSize.value() || aRec.mtimeMs != cand.mtime.value()) {
        return false;
    }
    if (!deserializeAudioFp(aRec.payload.data(), aRec.payload.size(), outFp.audioSubHashes) ||
        outFp.audioSubHashes.empty()) {
        return false;
    }
    outFp.kind = MediaFpKind::AudioSubband;
    outFp.algoVersion = aRec.algoVersion;
    outFp.durationMs = aRec.durationMs;
    return true;
}

void storeCachedFp(ICatalogStore& store,
                   const MediaDupCandidate& cand,
                   const MediaFingerprint& fp) {
    if (cand.relativePath.empty()) {
        return;
    }
    if (cand.kind == MediaDupKind::Video && !fp.videoPhashes.empty()) {
        CachedFingerprint pRec{};
        pRec.sourceId = cand.sourceId;
        pRec.relativePath = cand.relativePath;
        pRec.fileSize = cand.fileSize.value();
        pRec.mtimeMs = cand.mtime.value();
        pRec.fpKind = static_cast<std::uint8_t>(MediaFpKind::VideoPhash);
        pRec.algoVersion = fp.algoVersion;
        pRec.durationMs = fp.durationMs;
        serializeVideoFp(fp.videoPhashes, pRec.payload);
        (void)store.upsertFingerprint(pRec);

        if (!fp.videoDhashes.empty()) {
            CachedFingerprint dRec{pRec};
            dRec.fpKind = static_cast<std::uint8_t>(MediaFpKind::VideoDhash);
            serializeVideoFp(fp.videoDhashes, dRec.payload);
            (void)store.upsertFingerprint(dRec);
        }
        return;
    }

    if (cand.kind == MediaDupKind::Audio && !fp.audioSubHashes.empty()) {
        CachedFingerprint aRec{};
        aRec.sourceId = cand.sourceId;
        aRec.relativePath = cand.relativePath;
        aRec.fileSize = cand.fileSize.value();
        aRec.mtimeMs = cand.mtime.value();
        aRec.fpKind = static_cast<std::uint8_t>(MediaFpKind::AudioSubband);
        aRec.algoVersion = fp.algoVersion;
        aRec.durationMs = fp.durationMs;
        serializeAudioFp(fp.audioSubHashes, aRec.payload);
        (void)store.upsertFingerprint(aRec);
    }
}

/// @brief Iterative Disjoint Set Union (zero recursion, path halving + union by rank).
class DisjointSet final {
public:
    explicit DisjointSet(std::size_t count) : parent_(count, 0U), rank_(count, 0U) {
        for (std::size_t i{0U}; i < count; ++i) {
            parent_[i] = i;
        }
    }

    [[nodiscard]] std::size_t findRoot(std::size_t x) noexcept {
        while (parent_[x] != x) {
            parent_[x] = parent_[parent_[x]];
            x = parent_[x];
        }
        return x;
    }

    void unite(std::size_t a, std::size_t b) noexcept {
        const std::size_t ra{findRoot(a)};
        const std::size_t rb{findRoot(b)};
        if (ra == rb) {
            return;
        }
        if (rank_[ra] < rank_[rb]) {
            parent_[ra] = rb;
        } else if (rank_[ra] > rank_[rb]) {
            parent_[rb] = ra;
        } else {
            parent_[rb] = ra;
            ++rank_[ra];
        }
    }

private:
    std::vector<std::size_t> parent_{};
    std::vector<std::uint8_t> rank_{};
};

} // namespace

std::uint64_t MediaDupGroup::reclaimableBytes() const noexcept {
    std::uint64_t total{0U};
    for (const MediaDupItem& item : items) {
        if (!item.recommendedKeep) {
            total += item.candidate.fileSize.value();
        }
    }
    return total;
}

std::uint8_t QualityRanker::codecTierVideo(std::string_view codec) noexcept {
    if (codec.empty()) {
        return 0U;
    }
    if (containsAsciiIgnoreCase(codec, "av1") || containsAsciiIgnoreCase(codec, "av01")) {
        return 4U;
    }
    if (containsAsciiIgnoreCase(codec, "hevc") || containsAsciiIgnoreCase(codec, "h265") ||
        containsAsciiIgnoreCase(codec, "h.265") || containsAsciiIgnoreCase(codec, "hvc1") ||
        containsAsciiIgnoreCase(codec, "hev1") || containsAsciiIgnoreCase(codec, "vp9") ||
        containsAsciiIgnoreCase(codec, "vp09")) {
        return 3U;
    }
    if (containsAsciiIgnoreCase(codec, "h264") || containsAsciiIgnoreCase(codec, "h.264") ||
        containsAsciiIgnoreCase(codec, "avc") || containsAsciiIgnoreCase(codec, "x264")) {
        return 2U;
    }
    return 1U;
}

bool QualityRanker::isLosslessAudio(std::string_view codec, std::string_view container) noexcept {
    const auto matchesLossless = [](std::string_view token) noexcept -> bool {
        if (token.empty()) {
            return false;
        }
        return containsAsciiIgnoreCase(token, "flac") ||
               containsAsciiIgnoreCase(token, "alac") ||
               containsAsciiIgnoreCase(token, "pcm") ||
               containsAsciiIgnoreCase(token, "wav") ||
               containsAsciiIgnoreCase(token, "ape") ||
               containsAsciiIgnoreCase(token, "aiff") ||
               containsAsciiIgnoreCase(token, "dsd") ||
               tfm::file::equalsIgnoreCase(token, "wv");
    };
    return matchesLossless(codec) || matchesLossless(container);
}

std::uint64_t QualityRanker::scoreVideo(const TechInfo& tech,
                                        std::uint64_t fileSizeBytes) noexcept {
    const std::uint64_t area{
        static_cast<std::uint64_t>(tech.width) * static_cast<std::uint64_t>(tech.height)};
    const std::uint64_t resScore{std::min<std::uint64_t>(area / 256ULL, 0xFFFFFFULL)};
    const std::uint64_t codecScore{static_cast<std::uint64_t>(codecTierVideo(tech.videoCodec))};
    const std::uint64_t chScore{std::min<std::uint64_t>(tech.audioChannels, 15ULL)};
    const std::uint64_t brScore{std::min<std::uint64_t>(tech.bitrateKbps, 0xFFFFULL)};

    // Preserve monotonic tiebreaking for both small test fixtures (<1 MiB) and multi-GB videos.
    constexpr std::uint64_t kOneMiB{1024ULL * 1024ULL};
    const std::uint64_t sizeScore{
        (fileSizeBytes >= kOneMiB)
            ? (256ULL + std::min<std::uint64_t>(fileSizeBytes / kOneMiB, 0xFEFFULL))
            : std::min<std::uint64_t>(fileSizeBytes / 4096ULL, 255ULL)};

    return (resScore << 40U) | (codecScore << 36U) | (chScore << 32U) | (brScore << 16U) |
           sizeScore;
}

std::uint64_t QualityRanker::scoreAudio(const TechInfo& tech,
                                        std::uint64_t fileSizeBytes) noexcept {
    const std::uint64_t losslessBit{
        isLosslessAudio(tech.audioCodec, tech.container) ? 1ULL : 0ULL};
    const std::uint64_t brScore{std::min<std::uint64_t>(tech.bitrateKbps, 0xFFFFULL)};
    const std::uint64_t srScore{std::min<std::uint64_t>(tech.sampleRateHz, 0xFFFFFULL)};
    const std::uint64_t chScore{std::min<std::uint64_t>(tech.audioChannels, 15ULL)};
    const std::uint64_t sizeKib{std::min<std::uint64_t>(fileSizeBytes / 1024ULL, 0xFFFFFULL)};

    return (losslessBit << 60U) | (brScore << 44U) | (srScore << 24U) | (chScore << 20U) |
           sizeKib;
}

std::uint64_t QualityRanker::scoreItem(MediaDupKind kind,
                                       const TechInfo& tech,
                                       std::uint64_t fileSizeBytes) noexcept {
    if (kind == MediaDupKind::Video) {
        return scoreVideo(tech, fileSizeBytes);
    }
    return scoreAudio(tech, fileSizeBytes);
}

std::vector<MediaDupCandidate> MediaDuplicateFinder::fromMovies(
    std::string_view rootDir,
    const std::vector<Movie>& movies) {
    std::vector<MediaDupCandidate> out{};
    out.reserve(movies.size());
    for (const Movie& movie : movies) {
        for (const MediaFile& file : movie.files) {
            if (file.kind != tfm::file::MediaFileKind::Video) {
                continue;
            }
            MediaDupCandidate cand{};
            cand.kind = MediaDupKind::Video;
            cand.sourceId = movie.sourceId;
            cand.entityId = movie.id;
            cand.relativePath = file.relativePath;
            cand.fullPath = joinRootPath(rootDir, file.relativePath);
            cand.title = movie.title;
            cand.year = movie.year.has_value() ? movie.year->value() : static_cast<std::uint16_t>(0U);
            cand.externalIds = movie.externalIds;
            cand.fileSize = file.size;
            cand.mtime = file.mtime;
            cand.tech = file.tech;
            if (cand.tech.durationMs == 0U && movie.runtime.has_value()) {
                cand.tech.durationMs =
                    static_cast<std::uint64_t>(movie.runtime->value()) * 60000ULL;
            }
            out.push_back(std::move(cand));
            break;
        }
    }
    return out;
}

std::vector<MediaDupCandidate> MediaDuplicateFinder::fromTvShows(
    std::string_view rootDir,
    const std::vector<TvShow>& shows) {
    std::vector<MediaDupCandidate> out{};
    for (const TvShow& show : shows) {
        for (const Season& season : show.seasons) {
            for (const Episode& ep : season.episodes) {
                for (const MediaFile& file : ep.files) {
                    if (file.kind != tfm::file::MediaFileKind::Video) {
                        continue;
                    }
                    MediaDupCandidate cand{};
                    cand.kind = MediaDupKind::Video;
                    cand.sourceId = show.sourceId;
                    cand.entityId = ep.id;
                    cand.relativePath = file.relativePath;
                    cand.fullPath = joinRootPath(rootDir, file.relativePath);
                    cand.title = ep.title;
                    cand.secondaryTitle = show.title;
                    cand.seasonNumber = ep.seasonNumber;
                    cand.episodeNumber = ep.episodeNumber;
                    cand.externalIds = ep.externalIds;
                    cand.fileSize = file.size;
                    cand.mtime = file.mtime;
                    cand.tech = file.tech;
                    out.push_back(std::move(cand));
                    break;
                }
            }
        }
    }
    return out;
}

std::vector<MediaDupCandidate> MediaDuplicateFinder::fromSongs(
    std::string_view rootDir,
    const std::vector<Song>& songs) {
    std::vector<MediaDupCandidate> out{};
    out.reserve(songs.size());
    for (const Song& song : songs) {
        if (song.file.relativePath.empty()) {
            continue;
        }
        MediaDupCandidate cand{};
        cand.kind = MediaDupKind::Audio;
        cand.sourceId = song.sourceId;
        cand.entityId = song.id;
        cand.relativePath = song.file.relativePath;
        cand.fullPath = joinRootPath(rootDir, song.file.relativePath);
        cand.title = song.title;
        cand.secondaryTitle = song.artistName;
        cand.year = song.year.has_value() ? song.year->value() : static_cast<std::uint16_t>(0U);
        cand.externalIds = song.externalIds;
        cand.fileSize = song.file.size;
        cand.mtime = song.file.mtime;
        cand.tech = song.file.tech;
        if (cand.tech.durationMs == 0U && song.durationSec > 0U) {
            cand.tech.durationMs = static_cast<std::uint64_t>(song.durationSec) * 1000ULL;
        }
        out.push_back(std::move(cand));
    }
    return out;
}

std::string MediaDuplicateFinder::normalizeTitle(std::string_view raw,
                                                 const MediaScanSettings& settings) {
    const std::string cleaned{settings.cleanTitle(raw)};
    std::string out{};
    out.reserve(cleaned.size());
    bool lastSpace{true};
    for (char ch : cleaned) {
        if (isAsciiAlnum(ch)) {
            out.push_back(tfm::file::toLowerAscii(ch));
            lastSpace = false;
        } else if (!lastSpace) {
            out.push_back(' ');
            lastSpace = true;
        }
    }
    if (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

MediaPairMatch MediaDuplicateFinder::matchPair(const MediaDupCandidate& a,
                                               const MediaFingerprint* fpA,
                                               const MediaDupCandidate& b,
                                               const MediaFingerprint* fpB,
                                               const MediaDupOptions& options) {
    MediaPairMatch result{};
    if (a.kind != b.kind) {
        return result;
    }

    const float threshold{clampConfidence(options.minConfidence)};
    bool perceptualEvaluated{false};
    bool perceptualStronglyDisagrees{false};

    // 1. Perceptual comparison when both candidates have usable fingerprints.
    if (fpA != nullptr && fpB != nullptr) {
        if (a.kind == MediaDupKind::Video && !fpA->videoPhashes.empty() &&
            !fpB->videoPhashes.empty()) {
            const std::uint64_t durA{(fpA->durationMs > 0U) ? fpA->durationMs : a.tech.durationMs};
            const std::uint64_t durB{(fpB->durationMs > 0U) ? fpB->durationMs : b.tech.durationMs};
            const VideoFpMatchResult pRes{compareVideoFp(fpA->videoPhashes.data(),
                                                         fpA->videoPhashes.size(),
                                                         durA,
                                                         fpB->videoPhashes.data(),
                                                         fpB->videoPhashes.size(),
                                                         durB,
                                                         options.videoCompare)};
            perceptualEvaluated = true;
            float videoSim{pRes.similarity};
            if (!fpA->videoDhashes.empty() && !fpB->videoDhashes.empty()) {
                const VideoFpMatchResult dRes{compareVideoFp(fpA->videoDhashes.data(),
                                                             fpA->videoDhashes.size(),
                                                             durA,
                                                             fpB->videoDhashes.data(),
                                                             fpB->videoDhashes.size(),
                                                             durB,
                                                             options.videoCompare)};
                videoSim = (0.80F * pRes.similarity) + (0.20F * dRes.similarity);
            }
            result.perceptualScore = videoSim;
            if (!pRes.durationCompatible ||
                (pRes.comparedFrames >= 4U && videoSim < kVideoPerceptualDisagreeMax)) {
                perceptualStronglyDisagrees = true;
            }
            if (pRes.durationCompatible && videoSim >= threshold) {
                result.reasonMask = addReason(result.reasonMask, MatchReason::VideoPerceptual);
            }
        } else if (a.kind == MediaDupKind::Audio && !fpA->audioSubHashes.empty() &&
                   !fpB->audioSubHashes.empty()) {
            const std::uint64_t durA{(fpA->durationMs > 0U) ? fpA->durationMs : a.tech.durationMs};
            const std::uint64_t durB{(fpB->durationMs > 0U) ? fpB->durationMs : b.tech.durationMs};
            const AudioFpMatchResult aRes{compareAudioFp(fpA->audioSubHashes.data(),
                                                         fpA->audioSubHashes.size(),
                                                         durA,
                                                         fpB->audioSubHashes.data(),
                                                         fpB->audioSubHashes.size(),
                                                         durB,
                                                         options.audioCompare)};
            perceptualEvaluated = true;
            result.perceptualScore = aRes.similarity;
            if (!aRes.durationCompatible ||
                (aRes.overlapFrames >= options.audioCompare.minOverlapFrames &&
                 aRes.bestBer > kAudioPerceptualDisagreeMinBer)) {
                perceptualStronglyDisagrees = true;
            }
            if (aRes.durationCompatible &&
                aRes.overlapFrames >= options.audioCompare.minOverlapFrames &&
                aRes.bestBer <= options.audioCompare.maxBer) {
                result.reasonMask = addReason(result.reasonMask, MatchReason::AudioPerceptual);
            }
        }
    }

    // 2. Deterministic metadata & structural signals (active even with no decoder).
    const bool extMatch{hasSharedExternalId(a.externalIds, b.externalIds)};
    if (extMatch) {
        result.metadataScore = std::max(result.metadataScore, kExternalIdConfidence);
        result.reasonMask = addReason(result.reasonMask, MatchReason::ExternalId);
    }

    if (a.kind == MediaDupKind::Video) {
        const bool isEpisode{(a.seasonNumber > 0U || a.episodeNumber > 0U) &&
                             (b.seasonNumber > 0U || b.episodeNumber > 0U)};
        if (isEpisode && a.seasonNumber == b.seasonNumber && a.episodeNumber == b.episodeNumber) {
            const std::string showA{normalizeTitle(a.secondaryTitle, options.scanSettings)};
            const std::string showB{normalizeTitle(b.secondaryTitle, options.scanSettings)};
            if (!showA.empty() && showA == showB) {
                result.metadataScore = std::max(result.metadataScore, kEpisodeNumberConfidence);
                result.reasonMask = addReason(result.reasonMask, MatchReason::EpisodeNumber);
            }
        } else if (!isEpisode) {
            const std::string titleA{normalizeTitle(a.title, options.scanSettings)};
            const std::string titleB{normalizeTitle(b.title, options.scanSettings)};
            const bool yearsOk{(a.year == 0U || b.year == 0U || a.year == b.year)};
            const bool durOk{durationsCompatible(a.tech.durationMs,
                                                 b.tech.durationMs,
                                                 options.videoCompare.minDurationRatio,
                                                 options.videoCompare.maxDurationDiffMs)};
            if (!titleA.empty() && titleA == titleB && yearsOk && durOk &&
                !(perceptualEvaluated && perceptualStronglyDisagrees)) {
                result.metadataScore = std::max(result.metadataScore, kTitleDurationConfidence);
                result.reasonMask = addReason(result.reasonMask, MatchReason::TitleAndDuration);
            }
        }
    } else {
        const std::string artistA{normalizeTitle(a.secondaryTitle, options.scanSettings)};
        const std::string artistB{normalizeTitle(b.secondaryTitle, options.scanSettings)};
        const std::string titleA{normalizeTitle(a.title, options.scanSettings)};
        const std::string titleB{normalizeTitle(b.title, options.scanSettings)};
        const bool durOk{durationsCompatible(a.tech.durationMs,
                                             b.tech.durationMs,
                                             options.audioCompare.minDurationRatio,
                                             options.audioCompare.maxDurationDiffMs)};
        if (!artistA.empty() && artistA == artistB && !titleA.empty() && titleA == titleB &&
            durOk && !(perceptualEvaluated && perceptualStronglyDisagrees)) {
            result.metadataScore = std::max(result.metadataScore, kTitleDurationConfidence);
            result.reasonMask = addReason(result.reasonMask, MatchReason::TitleAndDuration);
        }
    }

    // 3. Fuse perceptual and metadata confidence scores.
    const bool hasPerceptual{hasReason(result.reasonMask, MatchReason::VideoPerceptual) ||
                             hasReason(result.reasonMask, MatchReason::AudioPerceptual)};
    const bool hasMetadata{hasReason(result.reasonMask, MatchReason::ExternalId) ||
                           hasReason(result.reasonMask, MatchReason::TitleAndDuration) ||
                           hasReason(result.reasonMask, MatchReason::EpisodeNumber)};

    float fused{0.0F};
    if (hasPerceptual) {
        fused = std::max(fused, result.perceptualScore);
    }
    if (hasMetadata) {
        fused = std::max(fused, result.metadataScore);
    }
    if (hasPerceptual && hasMetadata) {
        fused = std::min(1.0F, fused + kMultiSignalBoost);
    }

    result.confidence = fused;
    result.isDuplicate = (result.reasonMask != 0U) && (fused >= threshold);
    return result;
}

tfm::file::FileError MediaDuplicateFinder::find(const tfm::file::IFileSystem& fs,
                                                const IMediaDecoder* decoder,
                                                ICatalogStore* cacheStore,
                                                const std::vector<MediaDupCandidate>& candidates,
                                                const MediaDupOptions& options,
                                                const tfm::file::CancelToken& cancel,
                                                MediaDupReport& outReport,
                                                MediaDupProgressFn progressFn) {
    outReport = MediaDupReport{};

    const auto emitProgress = [&progressFn](MediaDupStage stage,
                                            std::uint64_t done,
                                            std::uint64_t total) {
        if (progressFn) {
            progressFn(MediaDupProgress{stage, done, total});
        }
    };

    std::vector<const MediaDupCandidate*> active{};
    active.reserve(candidates.size());
    for (const MediaDupCandidate& cand : candidates) {
        if (passesFilter(cand.kind, options.filter)) {
            active.push_back(&cand);
        }
    }

    const std::size_t n{active.size()};
    outReport.candidatesEvaluated = static_cast<std::uint64_t>(n);
    if (n < 2U) {
        emitProgress(MediaDupStage::Done, static_cast<std::uint64_t>(n), static_cast<std::uint64_t>(n));
        return tfm::file::FileError::Ok;
    }

    // Stage 1: Acquire perceptual fingerprints (precomputed -> cache -> decode).
    std::vector<std::optional<MediaFingerprint>> fps(n);
    emitProgress(MediaDupStage::Fingerprinting, 0U, static_cast<std::uint64_t>(n));

    for (std::size_t i{0U}; i < n; ++i) {
        if (cancel.isCanceled()) {
            return tfm::file::FileError::IoError;
        }
        const MediaDupCandidate& cand{*active[i]};
        if (cand.precomputedFp.has_value()) {
            fps[i] = cand.precomputedFp;
        } else if (options.perceptualMode == PerceptualMode::Enabled) {
            MediaFingerprint fp{};
            if (cacheStore != nullptr && tryLoadCachedFp(*cacheStore, cand, fp)) {
                fps[i] = std::move(fp);
                ++outReport.cacheHits;
            } else {
                DecodeError err{DecodeError::Unavailable};
                if (cand.kind == MediaDupKind::Video) {
                    if (decoder != nullptr && !cand.fullPath.empty()) {
                        err = MediaFingerprinter::fingerprintVideo(*decoder,
                                                                   cand.fullPath,
                                                                   cand.tech.durationMs,
                                                                   cancel,
                                                                   fp,
                                                                   options.videoSamples);
                    }
                } else if (!cand.fullPath.empty()) {
                    err = MediaFingerprinter::fingerprintAudio(fs,
                                                               decoder,
                                                               cand.fullPath,
                                                               cand.tech.durationMs,
                                                               cancel,
                                                               fp,
                                                               options.audioMaxSec);
                }

                if (err == DecodeError::Canceled || cancel.isCanceled()) {
                    return tfm::file::FileError::IoError;
                }
                if (err == DecodeError::Ok) {
                    ++outReport.cacheMisses;
                    if (cacheStore != nullptr) {
                        storeCachedFp(*cacheStore, cand, fp);
                    }
                    fps[i] = std::move(fp);
                } else if (err != DecodeError::Unavailable) {
                    outReport.skipped.push_back(MediaDupSkip{cand.fullPath, err});
                }
            }
        }
        emitProgress(MediaDupStage::Fingerprinting,
                     static_cast<std::uint64_t>(i + 1U),
                     static_cast<std::uint64_t>(n));
    }

    // Stage 2: Pairwise hybrid matching + Union-Find clustering.
    const std::uint64_t totalPairs{
        (static_cast<std::uint64_t>(n) * static_cast<std::uint64_t>(n - 1U)) / 2ULL};
    emitProgress(MediaDupStage::Matching, 0U, totalPairs);

    DisjointSet dsu{n};
    std::vector<float> edgeMaxConf(n, 0.0F);
    std::vector<std::uint8_t> edgeReasons(n, 0U);
    std::uint64_t pairsDone{0U};

    for (std::size_t i{0U}; i < n; ++i) {
        if (cancel.isCanceled()) {
            return tfm::file::FileError::IoError;
        }
        const MediaFingerprint* const fpA{fps[i].has_value() ? &(*fps[i]) : nullptr};
        for (std::size_t j{i + 1U}; j < n; ++j) {
            const MediaFingerprint* const fpB{fps[j].has_value() ? &(*fps[j]) : nullptr};
            const MediaPairMatch m{matchPair(*active[i], fpA, *active[j], fpB, options)};
            if (m.isDuplicate) {
                dsu.unite(i, j);
                edgeMaxConf[i] = std::max(edgeMaxConf[i], m.confidence);
                edgeMaxConf[j] = std::max(edgeMaxConf[j], m.confidence);
                edgeReasons[i] = static_cast<std::uint8_t>(edgeReasons[i] | m.reasonMask);
                edgeReasons[j] = static_cast<std::uint8_t>(edgeReasons[j] | m.reasonMask);
            }
            ++pairsDone;
        }
        emitProgress(MediaDupStage::Matching, pairsDone, totalPairs);
    }

    // Stage 3: Materialize clusters, rank quality, and sort deterministically.
    emitProgress(MediaDupStage::Clustering, 0U, static_cast<std::uint64_t>(n));

    std::vector<std::vector<std::size_t>> buckets(n);
    for (std::size_t i{0U}; i < n; ++i) {
        buckets[dsu.findRoot(i)].push_back(i);
    }

    for (const std::vector<std::size_t>& members : buckets) {
        if (members.size() < 2U) {
            continue;
        }
        MediaDupGroup group{};
        group.kind = active[members[0]]->kind;
        group.items.reserve(members.size());

        for (std::size_t idx : members) {
            group.confidence = std::max(group.confidence, edgeMaxConf[idx]);
            group.reasonMask = static_cast<std::uint8_t>(group.reasonMask | edgeReasons[idx]);

            MediaDupItem item{};
            item.candidate = *active[idx];
            item.qualityScore = QualityRanker::scoreItem(
                item.candidate.kind, item.candidate.tech, item.candidate.fileSize.value());
            group.items.push_back(std::move(item));
        }

        std::sort(group.items.begin(),
                  group.items.end(),
                  [](const MediaDupItem& lhs, const MediaDupItem& rhs) {
                      if (lhs.qualityScore != rhs.qualityScore) {
                          return lhs.qualityScore > rhs.qualityScore;
                      }
                      return lhs.candidate.fullPath < rhs.candidate.fullPath;
                  });
        group.items[0].recommendedKeep = true;
        outReport.totalReclaimableBytes += group.reclaimableBytes();
        outReport.groups.push_back(std::move(group));
    }

    std::sort(outReport.groups.begin(),
              outReport.groups.end(),
              [](const MediaDupGroup& lhs, const MediaDupGroup& rhs) {
                  const std::uint64_t lw{lhs.reclaimableBytes()};
                  const std::uint64_t rw{rhs.reclaimableBytes()};
                  if (lw != rw) {
                      return lw > rw;
                  }
                  return lhs.items[0].candidate.fullPath < rhs.items[0].candidate.fullPath;
              });

    emitProgress(MediaDupStage::Done, static_cast<std::uint64_t>(n), static_cast<std::uint64_t>(n));
    return tfm::file::FileError::Ok;
}

} // namespace tfm::media
