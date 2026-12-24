/// @file RenamerEngine.h
/// @brief Safe token-based file and sidecar renamer with dry-run preview and rollback.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "FileTypes.h"
#include "FileValueObjects.h"

namespace tfm::file {

class IFileSystem;

/// @enum RenameError
/// @brief Error codes produced by RenamerEngine template parsing, planning, or execution.
enum class RenameError : std::uint8_t {
    Ok = 0U,          ///< Operation succeeded.
    InvalidTemplate,  ///< Malformed, oversized, or unknown token in template.
    InvalidPath,      ///< Rendered target path failed RelativePath invariants.
    Collision,        ///< Two outputs collide (case-insensitively) or destination exists.
    IoError           ///< Filesystem move failed (rollback attempted).
};

/// @struct RenameMetadata
/// @brief Token substitution values supplied for a media group rename.
struct RenameMetadata final {
    std::string title{};         ///< Primary title (e.g. "The Matrix").
    std::string resolution{};    ///< Video resolution label (e.g. "1080p", "4K").
    std::string codec{};         ///< Video codec label (e.g. "HEVC", "x265").
    std::uint16_t year{0U};      ///< Release year (0 if unknown).
    std::uint16_t season{0U};    ///< Season number (0 if movie).
    std::uint16_t episode{0U};   ///< Episode number (0 if movie).
    std::string hdr{};           ///< Dynamic range label (e.g. "HDR10", "DV"; empty for SDR).
    std::string bitDepth{};      ///< Video bit depth label (e.g. "10bit").
    std::string audioCodec{};    ///< Primary audio codec label (e.g. "TrueHD", "EAC3").
    std::string audioChannels{}; ///< Primary audio channel layout (e.g. "7.1", "5.1").
    std::string audioLangs{};    ///< Dash-joined unique audio languages (e.g. "en-el").
    std::string subLangs{};      ///< Dash-joined unique subtitle languages (e.g. "en-el").
    std::string showTitle{};     ///< TV series title (falls back to title if empty).
    std::string episodeTitle{};  ///< TV episode title.
    std::string artist{};        ///< Performing artist name (music).
    std::string album{};         ///< Album title (music).
    std::uint16_t track{0U};     ///< Track number (music, 0 if unset).
    std::uint16_t disc{0U};      ///< Disc number (music, 0 if unset).
    std::string originalTitle{}; ///< Original-language title.
    std::string sortTitle{};     ///< Explicit sort title (falls back to title if empty).
    std::string movieSet{};      ///< Collection / franchise name.
    std::string edition{};       ///< Release edition (e.g. "Director's Cut").
    std::string mediaSource{};   ///< Source tag (e.g. "BluRay", "WEB-DL").
    std::string imdb{};          ///< IMDb ID (e.g. "tt0133093").
    std::string tmdb{};          ///< TMDb ID (e.g. "603").
    std::string certification{}; ///< Content rating (e.g. "PG-13").
    std::string rating{};        ///< Formatted rating string (e.g. "8.7").
};

/// @struct RenameItem
/// @brief Single source-to-destination move inside a RenamePlan.
struct RenameItem final {
    std::string fromPath{};     ///< Source path passed to IFileSystem.
    std::string toPath{};       ///< Destination path passed to IFileSystem.
};

/// @struct RenameRequest
/// @brief Input specification for RenamerEngine::buildPlan().
struct RenameRequest final {
    std::string rootDir{};                 ///< Root library directory.
    std::string dirTemplate{};             ///< Optional relative folder template (may be empty).
    std::string fileTemplate{};            ///< Filename stem template (without extension).
    RelativePath primaryRel;               ///< Primary media file relative path.
    std::vector<RelativePath> sidecarRels; ///< Associated sidecar relative paths.
    RenameMetadata meta{};                 ///< Token values for substitution.
};

/// @struct RenamePlan
/// @brief Immutable dry-run rename plan produced before touching disk.
struct RenamePlan final {
    RenameError error{RenameError::Ok}; ///< Planning status.
    std::vector<RenameItem> items{};    ///< Ordered primary + sidecar moves.
    std::string detail{};               ///< Diagnostic message on error.
};

/// @struct RenameResult
/// @brief Outcome of RenamerEngine::applyPlan().
struct RenameResult final {
    RenameError error{RenameError::Ok}; ///< Execution status.
    std::size_t appliedCount{0U};       ///< Number of moves applied cleanly.
    std::size_t removedDirs{0U};        ///< Number of empty source directories pruned post-apply.
    bool rolledBack{false};             ///< True if a failure triggered rollback.
};

/// @struct RenameApplyOptions
/// @brief Optional durability and post-move cleanup settings for applyPlanWithOpts().
struct RenameApplyOptions final {
    std::string_view journalPath{}; ///< Optional durable journal path.
    bool cleanupEmptyDirs{false};   ///< Prune empty source directories after a clean batch.
    std::string_view rootDir{};     ///< Boundary root that pruneEmptyDirs() will never delete.
};

/// @class RenamerEngine
/// @brief Cross-platform token renamer with dry-run planning, collision checks, and rollback.
class RenamerEngine final {
public:
    static constexpr std::size_t kMaxTemplateLen{512U};
    static constexpr std::size_t kMaxTokenCount{64U};
    static constexpr std::size_t kMaxIfDepth{8U};
    static constexpr std::size_t kMaxOutputLen{1024U};

    /// @brief Sanitize a single filename or directory segment for Windows and Linux portability.
    /// @details Strips control chars, replaces <>:"/\|?*, trims trailing dots/spaces, and
    ///          neutralizes Windows reserved device names (CON, PRN, AUX, NUL, COM1-9, LPT1-9).
    /// @param[in] raw Unsanitized segment.
    /// @return Portable filename segment (never empty if raw has non-separator chars).
    [[nodiscard]] static std::string sanitizeSegment(std::string_view raw);

    /// @brief Render a token template against RenameMetadata without touching the filesystem.
    /// @param[in] tmpl Template string (e.g. "${title} (${year}) [${resolution}]").
    /// @param[in] meta Token substitution metadata.
    /// @param[in] ext Primary file extension without leading dot.
    /// @param[out] outRendered Populated on RenameError::Ok.
    /// @return RenameError::Ok or RenameError::InvalidTemplate.
    [[nodiscard]] static RenameError renderTemplate(std::string_view tmpl,
                                                    const RenameMetadata& meta,
                                                    std::string_view ext,
                                                    std::string& outRendered);

    /// @brief Compute a dry-run RenamePlan for a primary file and its sidecars.
    /// @param[in] req Rename specification.
    /// @param[in] fs Read-only filesystem seam used solely for collision checks.
    /// @return Immutable RenamePlan (performs zero filesystem mutations).
    [[nodiscard]] static RenamePlan buildPlan(const RenameRequest& req, const IFileSystem& fs);

    /// @brief Execute a validated RenamePlan atomically with optional persistent crash journal.
    /// @param[in] plan Dry-run plan produced by buildPlan().
    /// @param[in,out] fs Filesystem seam to mutate.
    /// @param[in] journalPath Optional durable journal path persisted before moves and removed on clean finish.
    /// @return RenameResult indicating success or rollback status.
    [[nodiscard]] static RenameResult applyPlan(const RenamePlan& plan,
                                                IFileSystem& fs,
                                                std::string_view journalPath = {});

    /// @brief Execute a RenamePlan with optional durable journal and empty source-dir pruning.
    /// @param[in] plan Dry-run plan produced by buildPlan().
    /// @param[in,out] fs Filesystem seam to mutate.
    /// @param[in] opts Journal and empty-directory cleanup options.
    /// @return RenameResult indicating success, removedDirs count, or rollback status.
    [[nodiscard]] static RenameResult applyPlanWithOpts(const RenamePlan& plan,
                                                        IFileSystem& fs,
                                                        const RenameApplyOptions& opts);

    /// @brief Iteratively remove empty directories beneath rootDir (never deletes rootDir itself).
    /// @param[in,out] fs Filesystem seam to mutate.
    /// @param[in] rootDir Boundary directory that must never be removed.
    /// @param[in] startDirs Candidate directories to inspect and climb upward from.
    /// @return Number of empty directories removed.
    [[nodiscard]] static std::size_t pruneEmptyDirs(IFileSystem& fs,
                                                    std::string_view rootDir,
                                                    const std::vector<std::string>& startDirs);
};

} // namespace tfm::file
