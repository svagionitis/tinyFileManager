/// @file OsTrash.h
/// @brief Cross-platform OS Recycle Bin / FreeDesktop Trash 1.0 helper (zero Qt, zero regex).
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>

#include "FileTypes.h"

namespace tfm::file {

class IFileSystem;

/// @class OsTrash
/// @brief Moves files safely to the Windows Recycle Bin or FreeDesktop.org Trash 1.0 directory.
class OsTrash final {
public:
    static constexpr std::size_t kMaxCollisionTries{1000U};

    /// @brief Percent-encode a UTF-8 path for FreeDesktop .trashinfo Path= entries.
    /// @param[in] path Raw path view.
    /// @return RFC 3986 / FreeDesktop percent-encoded path (preserves '/').
    [[nodiscard]] static std::string percentEncodePath(std::string_view path);

    /// @brief Format a UTC ISO-8601 timestamp (YYYY-MM-DDTHH:MM:SS) for .trashinfo DeletionDate=.
    /// @return Formatted UTC timestamp string.
    [[nodiscard]] static std::string formatUtcNow();

    /// @brief Move a file into a FreeDesktop.org Trash 1.0 root using an IFileSystem seam.
    /// @details Writes info/<name>.trashinfo atomically before renaming into files/<name>.
    ///          Rolls back .trashinfo if renaming the payload fails.
    /// @param[in,out] fs Filesystem seam to mutate.
    /// @param[in] trashRoot Trash root directory (e.g. ~/.local/share/Trash).
    /// @param[in] sourcePath Existing source file path.
    /// @param[in] isoTimestamp UTC timestamp string (e.g. "2026-12-24T12:00:00").
    /// @return FileError::Ok on success, or an error code on failure.
    [[nodiscard]] static FileError moveToXdgTrash(IFileSystem& fs,
                                                  std::string_view trashRoot,
                                                  std::string_view sourcePath,
                                                  std::string_view isoTimestamp);

    /// @brief Move a local path to the host OS Recycle Bin (Win32) or FreeDesktop Trash (POSIX).
    /// @param[in,out] fs Filesystem seam used for FreeDesktop Trash moves on POSIX.
    /// @param[in] path Existing local path.
    /// @return FileError::Ok on success, or an error code on failure.
    [[nodiscard]] static FileError moveToOsTrash(IFileSystem& fs, std::string_view path);
};

} // namespace tfm::file
