/// @file BackupRotator.h
/// @brief tinyMediaManager-inspired rolling backup rotator for catalog files.
#pragma once

#include <cstddef>

#include <string_view>

#include "FileTypes.h"
#include "IFileSystem.h"

namespace tfm::media {

class SqliteCatalogStore;

/// @class BackupRotator
/// @brief Maintains up to N rolling atomic backup copies (`<name>.bak.1`..`<name>.bak.N`)
///        before overwriting a persistent catalog or registry file.
class BackupRotator final {
public:
    static constexpr std::size_t kDefaultMaxBackups{5U};

    /// @brief Rotate existing backups and copy filePath into backupDir/<name>.bak.1.
    /// @details If filePath does not exist yet or maxBackups == 0, returns FileError::Ok
    ///          without creating any files.
    /// @param[in,out] fs Filesystem seam.
    /// @param[in] filePath Existing file to back up.
    /// @param[in] backupDir Destination directory for rolling backups.
    /// @param[in] maxBackups Maximum number of rolling backups to keep (1..N).
    /// @return FileError::Ok on success, or an error code on I/O failure.
    [[nodiscard]] static tfm::file::FileError rotate(
        tfm::file::IFileSystem& fs,
        std::string_view filePath,
        std::string_view backupDir,
        std::size_t maxBackups = kDefaultMaxBackups);

    /// @brief Rotate SQLite WAL catalog backups using the SQLite Online Backup API.
    /// @details Captures a consistent snapshot into a temp file, syncs it, shifts existing
    ///          `.bak.1`..`.bak.N` copies, and atomically promotes to `<base>.bak.1`.
    /// @param[in,out] fs Filesystem seam used for directory creation, sync, and promotion.
    /// @param[in] store Open SqliteCatalogStore handle to snapshot online.
    /// @param[in] dbPath Original database path (used to derive `<base>.bak.*` filename).
    /// @param[in] backupDir Destination directory for rolling backups.
    /// @param[in] maxBackups Maximum number of rolling backups to keep (1..N).
    /// @return FileError::Ok on success, or an error code on failure.
    [[nodiscard]] static tfm::file::FileError rotateSqlite(
        tfm::file::IFileSystem& fs,
        const SqliteCatalogStore& store,
        std::string_view dbPath,
        std::string_view backupDir,
        std::size_t maxBackups = kDefaultMaxBackups);
};

} // namespace tfm::media
