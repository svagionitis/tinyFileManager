/// @file ConflictResolver.h
/// @brief Deterministic conflict resolution policies and conflict-copy path builder.
#pragma once

#include <cstdint>

#include <optional>
#include <string_view>

#include "FileValueObjects.h"
#include "SyncTypes.h"

namespace tfm::sync {

/// @enum ConflictDecision
/// @brief Resolved action for a SyncConflict under a ConflictPolicy.
enum class ConflictDecision : std::uint8_t {
    QueueManual = 0U, ///< Leave untouched and report in unresolvedConflicts.
    KeepBoth,         ///< Keep local file and save remote copy with .conflict suffix.
    UseLocal,         ///< Overwrite remote with local (or delete remote if local deleted).
    UseRemote         ///< Overwrite local with remote (or delete local if remote deleted).
};

/// @class ConflictResolver
/// @brief Evaluates ConflictPolicy deterministically for BothModified and ModifyDelete conflicts.
class ConflictResolver final {
public:
    /// @brief Decide how to resolve a conflict under the configured policy.
    /// @param[in] action Conflict SyncAction emitted by SyncPlanner.
    /// @param[in] policy Active ConflictPolicy.
    /// @return Deterministic ConflictDecision.
    [[nodiscard]] static ConflictDecision resolve(const SyncAction& action,
                                                  ConflictPolicy policy) noexcept;

    /// @brief Construct a non-destructive conflict copy RelativePath.
    /// @details Produces "<stem>.conflict-<nodeId>-<epochMs><ext>" inside the same parent folder.
    /// @param[in] original Original relative path.
    /// @param[in] nodeSlug Validated node identifier slug.
    /// @param[in] epochMs UTC epoch milliseconds.
    /// @return Validated RelativePath for the conflict copy, or std::nullopt on invalid input.
    [[nodiscard]] static std::optional<tfm::file::RelativePath> makeConflictPath(
        const tfm::file::RelativePath& original,
        std::string_view nodeSlug,
        std::int64_t epochMs);
};

} // namespace tfm::sync
