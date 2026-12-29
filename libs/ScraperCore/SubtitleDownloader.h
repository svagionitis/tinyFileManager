/// @file SubtitleDownloader.h
/// @brief VLsub-inspired subtitle query parser, candidate ranker, and atomic sidecar saver.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "FileTypes.h"
#include "IScraper.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"
#include "SubtitleArchive.h"
#include "SubtitleEncoding.h"

namespace tfm::file {
class IFileSystem;
} // namespace tfm::file

namespace tfm::scraper {

/// @struct SubtitleDownloadOutcome
/// @brief Outcome returned by SubtitleDownloader::downloadBest().
struct SubtitleDownloadOutcome final {
    ScraperError scraperError{ScraperError::Ok};
    tfm::file::FileError fileError{tfm::file::FileError::Ok};
    SubtitleResult selected{};
    SubtitleQuotaInfo quota{};
    std::string savedPath{};
};

/// @struct SubtitleMatchContext
/// @brief Video release metadata used to smart-rank subtitle candidates.
struct SubtitleMatchContext final {
    std::string_view videoFileName{}; ///< Original video stem/filename for token matching.
    float videoFps{0.0F};             ///< Video frame rate (0.0F = unknown).
    static constexpr float kFpsTolerance{0.05F};
};

/// @struct SubtitleMatchScore
/// @brief Breakdown returned by SubtitleDownloader::scoreCandidate().
struct SubtitleMatchScore final {
    std::int32_t total{0};
    bool releaseGroupMatch{false};
    bool codecMatch{false};
    bool sourceMatch{false};
    bool fpsAligned{false};
    bool fpsMismatch{false};
};

/// @class SubtitleDownloader
/// @brief Zero-Qt, zero-regex orchestrator for VLsub-style subtitle lookup and sidecar writing.
class SubtitleDownloader final {
public:
    static constexpr std::size_t kMaxPayloadBytes{4U * 1024U * 1024U};

    /// @brief Extract title, optional year, and optional season/episode from a video path (zero regex).
    /// @param[in] videoPath Video file path or filename.
    /// @param[in] languages Preferred subtitle languages.
    /// @return Pre-populated SubtitleQuery ready for searchForVideo().
    [[nodiscard]] static SubtitleQuery parseQueryFromPath(
        std::string_view videoPath,
        const std::vector<LanguageCode>& languages = {LanguageCode::english()});

    /// @brief Score a subtitle candidate against video filename tokens and FPS (zero-heap, noexcept).
    /// @param[in] sub Subtitle candidate.
    /// @param[in] ctx Video filename and optional frame rate.
    /// @return Detailed additive match score breakdown.
    [[nodiscard]] static SubtitleMatchScore scoreCandidate(
        const SubtitleResult& sub,
        const SubtitleMatchContext& ctx) noexcept;

    /// @brief Sort subtitle candidates deterministically (hashMatch > human > trusted > downloads).
    /// @param[in,out] subs Candidate list sorted in place.
    static void rankCandidates(std::vector<SubtitleResult>& subs);

    /// @brief Sort subtitle candidates using smart token/FPS tie-break inside trust tiers.
    /// @param[in,out] subs Candidate list sorted in place.
    /// @param[in] ctx Video filename and optional frame rate.
    static void rankCandidates(std::vector<SubtitleResult>& subs,
                               const SubtitleMatchContext& ctx);

    /// @brief Build a sanitized sidecar path `<dir>/<stem>.<lang>[.hi].<ext>` alongside videoPath.
    /// @param[in] videoPath Target video path.
    /// @param[in] sub Subtitle candidate providing language, HI flag, and format.
    /// @param[in] hiPolicy Whether to append `.hi` for Hearing Impaired tracks.
    /// @return Safe sidecar path in the same parent directory as videoPath (empty if invalid).
    [[nodiscard]] static std::string buildSidecarPath(
        std::string_view videoPath,
        const SubtitleResult& sub,
        HiSuffixPolicy hiPolicy = HiSuffixPolicy::OmitHi);

    /// @brief Validate and atomically save subtitle bytes alongside videoPath.
    /// @param[in,out] fs Filesystem seam.
    /// @param[in] videoPath Owning video path.
    /// @param[in] sub Subtitle metadata.
    /// @param[in] payload Raw UTF-8 subtitle payload (non-empty, <= 4 MiB, 0 NUL bytes).
    /// @param[in] collision Collision handling policy when destination already exists.
    /// @param[in] hiPolicy Optional `.hi` suffix policy.
    /// @param[out] outSavedPath Final written sidecar path on FileError::Ok.
    /// @return FileError::Ok on success, AlreadyExists on SkipExisting, or I/O/InvalidPath error.
    [[nodiscard]] static tfm::file::FileError saveSidecar(
        tfm::file::IFileSystem& fs,
        std::string_view videoPath,
        const SubtitleResult& sub,
        std::string_view payload,
        SubtitleCollisionPolicy collision,
        HiSuffixPolicy hiPolicy,
        std::string& outSavedPath);

    /// @brief Validate, optionally normalize encoding to UTF-8, and atomically save sidecar.
    /// @param[in,out] fs Filesystem seam.
    /// @param[in] videoPath Owning video path.
    /// @param[in] sub Subtitle metadata (language provides legacy fallback hint).
    /// @param[in] payload Raw subtitle bytes (<= 4 MiB).
    /// @param[in] collision Collision handling policy.
    /// @param[in] hiPolicy Optional `.hi` suffix policy.
    /// @param[in] encodingPolicy Strict UTF-8 or auto-detect/normalize to UTF-8.
    /// @param[in] hint Optional explicit source encoding (default Auto).
    /// @param[out] outSavedPath Final written sidecar path on FileError::Ok.
    /// @return FileError::Ok on success, AlreadyExists, or I/O/InvalidPath error.
    [[nodiscard]] static tfm::file::FileError saveSidecar(
        tfm::file::IFileSystem& fs,
        std::string_view videoPath,
        const SubtitleResult& sub,
        std::string_view payload,
        SubtitleCollisionPolicy collision,
        HiSuffixPolicy hiPolicy,
        EncodingPolicy encodingPolicy,
        SubtitleEncoding hint,
        std::string& outSavedPath);

    /// @brief Compute hash (when enabled), search via scraper, and rank subtitle candidates.
    /// @param[in] fs Filesystem seam used for OpenSubtitlesHash::compute().
    /// @param[in,out] scraper Active ISubtitleScraper provider.
    /// @param[in] videoPath Video file path.
    /// @param[in] query Base query (movieHash auto-populated when empty and searchMode != NameOnly).
    /// @param[out] outRanked Deterministically ranked subtitle candidates.
    /// @return ScraperError::Ok on success, or provider error status.
    [[nodiscard]] static ScraperError searchForVideo(
        const tfm::file::IFileSystem& fs,
        ISubtitleScraper& scraper,
        std::string_view videoPath,
        SubtitleQuery query,
        std::vector<SubtitleResult>& outRanked);

    /// @brief One-shot search, pick highest-ranked candidate, download, and save sidecar atomically.
    /// @param[in,out] fs Filesystem seam.
    /// @param[in,out] scraper Active ISubtitleScraper provider.
    /// @param[in] videoPath Video file path.
    /// @param[in] query Search query and language/mode preferences.
    /// @param[in] collision Collision handling policy.
    /// @param[in] hiPolicy Hearing Impaired suffix policy.
    /// @param[out] outOutcome Populated outcome with error codes, selected candidate, and path.
    /// @return True iff search, download, and atomic save all succeeded.
    [[nodiscard]] static bool downloadBest(tfm::file::IFileSystem& fs,
                                           ISubtitleScraper& scraper,
                                           std::string_view videoPath,
                                           const SubtitleQuery& query,
                                           SubtitleCollisionPolicy collision,
                                           HiSuffixPolicy hiPolicy,
                                           SubtitleDownloadOutcome& outOutcome);

    /// @brief Parse CLI/config slug ("auto", "hash", "name") into SubtitleSearchMode.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool parseSearchMode(std::string_view text,
                                              SubtitleSearchMode& outMode) noexcept;

    /// @brief Parse CLI/config slug ("include", "exclude", "only") into HearingImpairedPolicy.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool parseHiPolicy(std::string_view text,
                                            HearingImpairedPolicy& outPolicy) noexcept;

    /// @brief Validate plain subtitle text or extract the first stored-ZIP subtitle entry safely.
    /// @param[in] rawBytes Raw HTTP response bytes (plain .srt/.vtt/.ass or stored PKZIP).
    /// @param[out] outText Extracted UTF-8 subtitle text (<= 4 MiB, zero NUL bytes).
    /// @return True on valid subtitle extraction; false on unsafe/malformed/compressed-only data.
    [[nodiscard]] static bool extractSubtitlePayload(std::string_view rawBytes,
                                                     std::string& outText);

    /// @brief Validate plain text or pick the best matching entry inside a multi-entry ZIP archive.
    /// @param[in] rawBytes Raw HTTP response bytes (plain text or archive).
    /// @param[in] query Season/episode/language/video-name ranking hint.
    /// @param[out] outText Extracted subtitle bytes (<= 4 MiB, zero NUL bytes).
    /// @param[out] outEntryName Optional selected archive entry filename.
    /// @return True on success; false for unsupported RAR/7z without external tool or unsafe data.
    [[nodiscard]] static bool extractSubtitlePayload(std::string_view rawBytes,
                                                     const ArchiveSelectQuery& query,
                                                     std::string& outText,
                                                     std::string* outEntryName = nullptr);

    /// @brief Search across multiple ISubtitleScraper providers, deduplicate, and rank candidates.
    /// @param[in] fs Filesystem seam used to compute OpenSubtitlesHash once.
    /// @param[in] providers Non-owning list of active subtitle providers.
    /// @param[in] videoPath Video file path.
    /// @param[in] query Base query (movieHash auto-computed once when empty and mode != NameOnly).
    /// @param[out] outRanked Deduplicated, deterministically ranked candidates.
    /// @return ScraperError::Ok if at least one provider succeeded.
    [[nodiscard]] static ScraperError aggregateSearch(
        const tfm::file::IFileSystem& fs,
        const std::vector<ISubtitleScraper*>& providers,
        std::string_view videoPath,
        SubtitleQuery query,
        std::vector<SubtitleResult>& outRanked);
};

} // namespace tfm::scraper
