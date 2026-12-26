/// @file MovieSetArtwork.h
/// @brief Zero-Qt shared Movie Set artwork folder resolver and local asset discovery.
#pragma once

#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "IFileSystem.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"

namespace tfm::media {

/// @enum SetArtworkLayout
/// @brief On-disk layout convention inside the shared movieset-artwork directory.
enum class SetArtworkLayout : std::uint8_t {
    KodiSubfolder = 0U, ///< <artworkFolder>/<folder>/<kind>.<ext>
    FlatPrefixed        ///< <artworkFolder>/<folder>-<kind>.<ext>
};

/// @enum SetIdSuffix
/// @brief Optional TMDb collection ID suffix appended to the set folder/prefix name.
enum class SetIdSuffix : std::uint8_t {
    None = 0U,   ///< "<Set Name>"
    TmdbCurly,   ///< "<Set Name> {tmdb-<id>}"
    TmdbBracket  ///< "<Set Name> [tmdbid=<id>]"
};

/// @struct SetArtworkPolicy
/// @brief Configuration controlling shared Movie Set artwork folder naming and layout.
struct SetArtworkPolicy final {
    std::string artworkFolder{"movieset-artwork"};
    SetArtworkLayout layout{SetArtworkLayout::KodiSubfolder};
    SetIdSuffix idSuffix{SetIdSuffix::None};
};

/// @class MovieSetArtwork
/// @brief Sanitizes set names, resolves safe POSIX artwork paths, and discovers local files.
class MovieSetArtwork final {
public:
    /// @brief Sanitize a MovieSet name into a safe single path segment (no traversal).
    /// @param[in] name Raw collection name.
    /// @return Sanitized segment, or empty string if empty or dot/dot-dot.
    [[nodiscard]] static std::string sanitizeName(std::string_view name);

    /// @brief Resolve folder or filename prefix (with optional numeric TMDb ID suffix).
    [[nodiscard]] static std::string resolveFolderName(const MovieSet& set,
                                                       SetIdSuffix idSuffix);

    /// @brief Build a validated relative POSIX path for a collection artwork asset.
    /// @return Empty string if set name, artworkFolder, kind, or ext is invalid/unsafe.
    [[nodiscard]] static std::string resolvePath(const SetArtworkPolicy& policy,
                                                 const MovieSet& set,
                                                 ArtworkKind kind,
                                                 std::string_view ext);

    /// @brief Discover existing local collection artwork files under rootDir.
    [[nodiscard]] static std::vector<ArtworkRef> discoverLocal(
        const tfm::file::IFileSystem& fs,
        std::string_view rootDir,
        const SetArtworkPolicy& policy,
        const MovieSet& set);
};

} // namespace tfm::media
