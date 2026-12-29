/// @file ArtworkDownloader.h
/// @brief Artwork & trailer ranking, configurable naming templates, magic-byte validation, and atomic save.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "CancelToken.h"
#include "IFileSystem.h"
#include "IHttpClient.h"
#include "IScraper.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MovieSetArtwork.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

/// @enum ArtworkError
/// @brief Status codes returned by ArtworkDownloader operations.
enum class ArtworkError : std::uint8_t {
    Ok = 0U,         ///< Operation succeeded.
    InvalidUrl,      ///< URL failed http(s):// or ASCII safety validation.
    InvalidTemplate, ///< Naming template malformed, unknown token, or traversal attempt.
    InvalidImage,    ///< Payload failed JPEG/PNG/WebP magic-byte check or exceeded size cap.
    NetworkError,    ///< HTTP GET failed or returned non-2xx status.
    AlreadyExists,   ///< Target exists and collision policy is SkipExisting.
    IoError,         ///< Atomic filesystem write failed.
    ToolUnavailable, ///< Required external binary (e.g. yt-dlp) not found.
    Canceled         ///< Cooperative cancellation requested.
};

/// @struct YtDlpOptions
/// @brief Execution bounds and binary selection for external `yt-dlp` trailer download.
struct YtDlpOptions final {
    std::string binaryPath{};                               ///< Optional explicit yt-dlp(.exe) path.
    std::uint32_t maxHeight{1080U};                         ///< Preferred max video height [240..2160].
    std::uint32_t timeoutMs{180000U};                       ///< Hard wall-clock timeout in milliseconds.
    std::uint64_t maxFileBytes{256ULL * 1024ULL * 1024ULL}; ///< Max downloaded file size cap.
};

/// @struct ArtworkNamingConfig
/// @brief Configurable Kodi/Jellyfin/tinyMediaManager naming templates for artwork and trailers.
struct ArtworkNamingConfig final {
    std::string posterTemplate{"poster.${ext}"};
    std::string fanartTemplate{"fanart.${ext}"};
    std::string bannerTemplate{"banner.${ext}"};
    std::string clearLogoTemplate{"clearlogo.${ext}"};
    std::string thumbTemplate{"thumb.${ext}"};
    std::string discArtTemplate{"discart.${ext}"};
    std::string clearArtTemplate{"clearart.${ext}"};
    std::string keyArtTemplate{"keyart.${ext}"};
    std::string characterArtTemplate{"characterart.${ext}"};
    std::string extraFanartTemplate{"extrafanart/fanart${index}.${ext}"};
    std::string extraThumbsTemplate{"extrathumbs/thumb${index}.${ext}"};
    std::string seasonPosterTemplate{"season${index}-poster.${ext}"};
    std::string seasonFanartTemplate{"season${index}-fanart.${ext}"};
    std::string seasonBannerTemplate{"season${index}-banner.${ext}"};
    std::string seasonThumbTemplate{"season${index}-thumb.${ext}"};
    std::string albumCoverTemplate{"folder.${ext}"};
    std::string trailerTemplate{"${stem}-trailer.${ext}"};
    bool useStemPrefix{false}; ///< When true, default Movie/TV artwork uses `${stem}-<kind>.${ext}`.
};

/// @struct ArtworkQualityPolicy
/// @brief Resolution floor, aspect-ratio bounds, and textless preference for artwork ranking.
struct ArtworkQualityPolicy final {
    std::uint32_t minWidth{0U};          ///< Minimum pixel width (0 = no floor).
    std::uint32_t minHeight{0U};         ///< Minimum pixel height (0 = no floor).
    float minAspectRatio{0.0F};          ///< Minimum width/height ratio (0.0F = disabled).
    float maxAspectRatio{0.0F};          ///< Maximum width/height ratio (0.0F = disabled).
    float targetAspectRatio{0.0F};       ///< Preferred ratio (0.0F = kind default).
    bool rejectUnknownDimensions{false}; ///< Drop width==0 or height==0 when floor/ratio active.
    bool preferTextless{true};           ///< Prefer empty language for non-poster kinds.
};

/// @class ArtworkDownloader
/// @brief Pure C++17 artwork & trailer ranker, template resolver, and atomic downloader.
class ArtworkDownloader final {
public:
    static constexpr std::size_t kMaxArtworkBytes{16U * 1024U * 1024U};
    static constexpr std::size_t kMaxTrailerBytes{64U * 1024U * 1024U};
    static constexpr std::size_t kMaxTemplateLen{256U};

    /// @brief Validate that a URL is an http:// or https:// printable ASCII URL (zero-heap).
    /// @param[in] url Candidate URL string.
    /// @return True if safe HTTP(S) URL without whitespace, control chars, or leading '-'.
    [[nodiscard]] static bool isSafeHttpUrl(std::string_view url) noexcept;

    /// @brief Sniff image format from raw leading magic bytes (zero-heap).
    /// @param[in] data Pointer to image payload bytes.
    /// @param[in] len Byte length of payload.
    /// @return Static extension ("jpg", "png", "webp") or "" if unrecognized.
    [[nodiscard]] static std::string_view sniffImageExt(const std::uint8_t* data,
                                                        std::size_t len) noexcept;

    /// @brief Map ArtworkKind to canonical lowercase slug (zero-heap).
    /// @param[in] kind Artwork category.
    /// @return Static slug (e.g. "poster", "clearart", "extrafanart", "seasonposter").
    [[nodiscard]] static std::string_view artworkKindSlug(tfm::media::ArtworkKind kind) noexcept;

    /// @brief Parse an artwork kind slug or alias (ASCII case-insensitive, zero-heap).
    /// @param[in] slug Input text (e.g. "poster", "landscape", "clearart", "season-poster").
    /// @param[out] outKind Parsed ArtworkKind on true.
    /// @return True if recognized.
    [[nodiscard]] static bool parseArtworkKind(std::string_view slug,
                                               tfm::media::ArtworkKind& outKind) noexcept;

    /// @brief Render a configurable artwork/trailer relative path template safely.
    /// @param[in] tmpl Template supporting `${stem}`, `${kind}`, `${lang}`, `${index}`, `${ext}`.
    /// @param[in] stem Primary media filename stem (may be empty for folder-level artwork).
    /// @param[in] kind Artwork kind slug.
    /// @param[in] lang Optional language code.
    /// @param[in] ext File extension without leading dot (e.g. "jpg", "png", "strm").
    /// @param[in] index Optional collision index (0 = omitted unless `${index}` used).
    /// @param[out] outRelPath Validated relative filename/path on ArtworkError::Ok.
    /// @return ArtworkError::Ok or ArtworkError::InvalidTemplate.
    [[nodiscard]] static ArtworkError renderName(std::string_view tmpl,
                                                 std::string_view stem,
                                                 tfm::media::ArtworkKind kind,
                                                 std::string_view lang,
                                                 std::string_view ext,
                                                 std::uint32_t index,
                                                 std::string& outRelPath);

    /// @brief Resolve the template string from ArtworkNamingConfig for a given kind and media type.
    /// @param[in] cfg Naming configuration.
    /// @param[in] kind Artwork kind.
    /// @param[in] mediaKind Target media kind (Album uses albumCoverTemplate for Poster).
    /// @return Template string.
    [[nodiscard]] static std::string selectTemplate(const ArtworkNamingConfig& cfg,
                                                    tfm::media::ArtworkKind kind,
                                                    ScraperMediaKind mediaKind);

    /// @brief Return canonical default aspect ratio target for an ArtworkKind (0 if neutral).
    /// @param[in] kind Artwork category.
    /// @return Target width/height ratio (e.g. 0.667F for Poster, 1.778F for Fanart).
    [[nodiscard]] static float defaultAspectTarget(tfm::media::ArtworkKind kind) noexcept;

    /// @brief Check whether an artwork candidate satisfies resolution and aspect-ratio thresholds.
    /// @param[in] candidate Candidate to evaluate.
    /// @param[in] policy Quality policy bounds.
    /// @return True iff candidate meets all active policy constraints.
    [[nodiscard]] static bool meetsQuality(const ArtworkCandidate& candidate,
                                           const ArtworkQualityPolicy& policy) noexcept;

    /// @brief Remove artwork candidates failing the quality policy in place.
    /// @param[in,out] candidates Vector filtered in place.
    /// @param[in] policy Quality policy bounds.
    static void filterArtwork(std::vector<ArtworkCandidate>& candidates,
                              const ArtworkQualityPolicy& policy);

    /// @brief Deterministically rank artwork candidates (preferred lang -> textless -> resolution -> likes).
    /// @param[in,out] candidates Vector sorted in-place best-first.
    /// @param[in] preferredLang Preferred display language.
    static void rankArtwork(std::vector<ArtworkCandidate>& candidates,
                            LanguageCode preferredLang);

    /// @brief Deterministically rank artwork candidates with aspect-ratio awareness.
    /// @param[in,out] candidates Vector sorted in-place best-first.
    /// @param[in] preferredLang Preferred display language.
    /// @param[in] policy Quality and aspect-ratio ranking preferences.
    static void rankArtwork(std::vector<ArtworkCandidate>& candidates,
                            LanguageCode preferredLang,
                            const ArtworkQualityPolicy& policy);

    /// @brief Deterministically rank trailer candidates (official -> language -> quality -> YouTube).
    /// @param[in,out] trailers Vector sorted in-place best-first.
    /// @param[in] preferredLang Preferred language.
    static void rankTrailers(std::vector<TrailerResult>& trailers,
                             LanguageCode preferredLang);

    /// @brief Aggregate and deduplicate artwork candidates across multiple IArtworkScraper providers.
    /// @param[in] providers Non-owning provider pointers.
    /// @param[in] extId External provider ID.
    /// @param[in] kind Target media kind.
    /// @param[in] lang Preferred language.
    /// @param[out] outCandidates Deduplicated, ranked candidate list.
    /// @return ScraperError::Ok if at least one provider succeeded or returned empty cleanly.
    [[nodiscard]] static ScraperError aggregateArtwork(
        const std::vector<IArtworkScraper*>& providers,
        const tfm::media::ExternalId& extId,
        ScraperMediaKind kind,
        LanguageCode lang,
        std::vector<ArtworkCandidate>& outCandidates);

    /// @brief Download an artwork image over IHttpClient, sniff magic bytes, and save atomically.
    /// @param[in,out] http HTTP client seam.
    /// @param[in,out] fs Filesystem seam.
    /// @param[in] targetDir Destination directory path.
    /// @param[in] stem Primary media filename stem.
    /// @param[in] candidate Selected artwork candidate.
    /// @param[in] mediaKind Target media kind for template selection.
    /// @param[in] cfg Configurable naming templates.
    /// @param[in] policy Collision handling policy.
    /// @param[out] outSavedPath Full saved path on ArtworkError::Ok.
    /// @return ArtworkError::Ok on success, or an error code.
    [[nodiscard]] static ArtworkError downloadArtwork(
        IHttpClient& http,
        tfm::file::IFileSystem& fs,
        std::string_view targetDir,
        std::string_view stem,
        const ArtworkCandidate& candidate,
        ScraperMediaKind mediaKind,
        const ArtworkNamingConfig& cfg,
        ArtworkCollisionPolicy policy,
        std::string& outSavedPath);

    /// @brief Save a Kodi-compatible `.strm` trailer pointer atomically (zero external dependencies).
    /// @param[in,out] fs Filesystem seam.
    /// @param[in] targetDir Destination directory path.
    /// @param[in] stem Primary media filename stem.
    /// @param[in] trailer Selected trailer candidate.
    /// @param[in] cfg Configurable naming templates.
    /// @param[in] policy Collision handling policy.
    /// @param[out] outSavedPath Full saved `.strm` path on ArtworkError::Ok.
    /// @return ArtworkError::Ok on success, or an error code.
    [[nodiscard]] static ArtworkError saveTrailerStrm(
        tfm::file::IFileSystem& fs,
        std::string_view targetDir,
        std::string_view stem,
        const TrailerResult& trailer,
        const ArtworkNamingConfig& cfg,
        ArtworkCollisionPolicy policy,
        std::string& outSavedPath);

    /// @brief Download a direct HTTP(S) trailer media payload (<= 64 MiB) and save atomically.
    /// @param[in,out] http HTTP client seam.
    /// @param[in,out] fs Filesystem seam.
    /// @param[in] targetDir Destination directory path.
    /// @param[in] stem Primary media filename stem.
    /// @param[in] trailer Selected direct-URL trailer candidate.
    /// @param[in] cfg Configurable naming templates.
    /// @param[in] policy Collision handling policy.
    /// @param[out] outSavedPath Full saved path on ArtworkError::Ok.
    /// @return ArtworkError::Ok on success, or an error code.
    [[nodiscard]] static ArtworkError downloadTrailerDirect(
        IHttpClient& http,
        tfm::file::IFileSystem& fs,
        std::string_view targetDir,
        std::string_view stem,
        const TrailerResult& trailer,
        const ArtworkNamingConfig& cfg,
        ArtworkCollisionPolicy policy,
        std::string& outSavedPath);

    /// @brief Aggregate, deduplicate, and rank trailer candidates across multiple ITrailerScraper providers.
    /// @param[in] providers Non-owning provider pointers (e.g. TMDb + HD-Trailers.net).
    /// @param[in] extId External provider ID (or title slug for HD-Trailers).
    /// @param[in] kind Target media kind (Movie or TvShow).
    /// @param[in] lang Preferred language.
    /// @param[out] outTrailers Deduplicated, ranked trailer list.
    /// @return ScraperError::Ok if at least one provider succeeded.
    [[nodiscard]] static ScraperError aggregateTrailers(
        const std::vector<ITrailerScraper*>& providers,
        const tfm::media::ExternalId& extId,
        ScraperMediaKind kind,
        LanguageCode lang,
        std::vector<TrailerResult>& outTrailers);

    /// @brief Build a shell-free argv vector for `yt-dlp` with `--` URL delimiter.
    /// @param[in] exePath Resolved yt-dlp binary path.
    /// @param[in] url Validated HTTP(S) trailer URL.
    /// @param[in] outTmpPath Temporary destination path for yt-dlp `-o`.
    /// @param[in] opts Quality cap and execution options.
    /// @return Explicit argv vector suitable for ProcessPipe::runProcessPipe().
    [[nodiscard]] static std::vector<std::string> buildYtDlpArgv(
        std::string_view exePath,
        std::string_view url,
        std::string_view outTmpPath,
        const YtDlpOptions& opts);

    /// @brief Download a YouTube/Vimeo/direct trailer via external `yt-dlp` (zero shell invocation).
    /// @param[in,out] fs Filesystem seam for collision check, stat verification, and atomic rename.
    /// @param[in] targetDir Destination directory path.
    /// @param[in] stem Primary media filename stem.
    /// @param[in] trailer Selected trailer candidate.
    /// @param[in] cfg Configurable naming templates.
    /// @param[in] policy Collision handling policy.
    /// @param[in] ytOpts yt-dlp binary path, resolution cap, timeout, and size cap.
    /// @param[in] cancel Cooperative cancellation token.
    /// @param[out] outSavedPath Full saved `.mp4` path on ArtworkError::Ok.
    /// @return ArtworkError::Ok on success, or deterministic error code.
    [[nodiscard]] static ArtworkError downloadTrailerYtDlp(
        tfm::file::IFileSystem& fs,
        std::string_view targetDir,
        std::string_view stem,
        const TrailerResult& trailer,
        const ArtworkNamingConfig& cfg,
        ArtworkCollisionPolicy policy,
        const YtDlpOptions& ytOpts,
        const tfm::file::CancelToken& cancel,
        std::string& outSavedPath);

    /// @brief Download a single MovieSet artwork asset into the shared movieset-artwork folder.
    /// @param[in,out] http HTTP client seam.
    /// @param[in,out] fs Filesystem seam for atomic write.
    /// @param[in] rootDir Library root directory.
    /// @param[in] policy Shared Movie Set artwork folder policy.
    /// @param[in] set Target MovieSet entity.
    /// @param[in] candidate Artwork candidate to fetch.
    /// @param[in] collision Collision handling policy.
    /// @return ArtworkError::Ok on success, or deterministic error code.
    [[nodiscard]] static ArtworkError downloadSetArtwork(
        IHttpClient& http,
        tfm::file::IFileSystem& fs,
        std::string_view rootDir,
        const tfm::media::SetArtworkPolicy& policy,
        const tfm::media::MovieSet& set,
        const ArtworkCandidate& candidate,
        ArtworkCollisionPolicy collision = ArtworkCollisionPolicy::SkipExisting);
};

} // namespace tfm::scraper
