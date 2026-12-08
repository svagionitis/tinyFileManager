/// @file IFileSystem.h
/// @brief Abstract filesystem seam enabling offline deterministic testing.
#pragma once

#include <cstdint>

#include <string_view>
#include <vector>

#include "FileTypes.h"

namespace tfm::file {

/// @class IFileSystem
/// @brief Cross-platform filesystem abstraction for Core libraries.
/// @details Encapsulates POSIX and Win32 filesystem mechanics behind a
///          non-throwing interface so scanners, renamers, and sync engines
///          can run deterministically against MockFileSystem in tests.
class IFileSystem {
public:
    /// @brief Virtual destructor for polymorphic ownership.
    virtual ~IFileSystem() = default;

    /// @brief Check whether a path exists on the filesystem.
    /// @param[in] path Normalized path to query.
    /// @return True if the file or directory exists; false otherwise.
    [[nodiscard]] virtual bool exists(std::string_view path) const noexcept = 0;

    /// @brief Query metadata for a path.
    /// @param[in] path Normalized path to inspect.
    /// @param[out] outStat Populated on FileError::Ok.
    /// @return FileError::Ok on success, or an error code on failure.
    [[nodiscard]] virtual FileError stat(std::string_view path,
                                         FileStat& outStat) const noexcept = 0;

    /// @brief Read all bytes of a file into a caller-supplied buffer.
    /// @param[in] path Normalized path to read.
    /// @param[out] outBytes Cleared and populated with file contents on success.
    /// @return FileError::Ok on success, or an error code on failure.
    [[nodiscard]] virtual FileError readBytes(std::string_view path,
                                              std::vector<std::uint8_t>& outBytes) const = 0;

    /// @brief Atomically write bytes to a file (write temp + replace).
    /// @param[in] path Destination path.
    /// @param[in] data Byte buffer to persist.
    /// @return FileError::Ok on success, or an error code on failure.
    [[nodiscard]] virtual FileError writeAtomic(std::string_view path,
                                                const std::vector<std::uint8_t>& data) = 0;

    /// @brief Rename or move a file atomically within the filesystem.
    /// @param[in] fromPath Existing source path.
    /// @param[in] toPath Destination path.
    /// @return FileError::Ok on success, or an error code on failure.
    [[nodiscard]] virtual FileError renameFile(std::string_view fromPath,
                                               std::string_view toPath) = 0;

    /// @brief Remove a file at the specified path.
    /// @param[in] path Path to remove.
    /// @return FileError::Ok on success, or an error code on failure.
    [[nodiscard]] virtual FileError removeFile(std::string_view path) = 0;

    /// @brief Recursively create directories for the given path.
    /// @param[in] path Directory path to create.
    /// @return FileError::Ok on success, or an error code on failure.
    [[nodiscard]] virtual FileError createDirs(std::string_view path) = 0;

    /// @brief List direct children of a directory.
    /// @param[in] dirPath Directory path to enumerate.
    /// @param[out] outEntries Cleared and populated with directory entries on success.
    /// @return FileError::Ok on success, or an error code on failure.
    [[nodiscard]] virtual FileError listDir(std::string_view dirPath,
                                            std::vector<DirEntry>& outEntries) const = 0;

    /// @brief Fast directory enumeration with configurable sort order and symlink handling.
    /// @details Defaults to delegating to listDir() so existing mock implementations remain valid.
    /// @param[in] dirPath Directory path to enumerate.
    /// @param[in] order Whether to sort entries or preserve OS order.
    /// @param[in] symlinks Symlink and reparse-point handling policy.
    /// @param[out] outEntries Cleared and populated with directory entries on success.
    /// @return FileError::Ok on success, or an error code on failure.
    [[nodiscard]] virtual FileError listDirFast(std::string_view dirPath,
                                                ListOrder order,
                                                SymlinkPolicy symlinks,
                                                std::vector<DirEntry>& outEntries) const {
        (void)order;
        (void)symlinks;
        return listDir(dirPath, outEntries);
    }

    /// @brief Resolve the physical device or network share root for a path.
    /// @details Defaults to a single generic device so mock filesystems require no override.
    /// @param[in] path Directory or file path to inspect.
    /// @param[out] outInfo Populated with device root ID and detected storage kind.
    /// @return FileError::Ok on success, or an error code on invalid path.
    [[nodiscard]] virtual FileError resolveDeviceRoot(std::string_view path,
                                                      DeviceRootInfo& outInfo) const {
        if (path.empty()) {
            return FileError::InvalidPath;
        }
        outInfo = DeviceRootInfo{"default", StorageKind::Unknown};
        return FileError::Ok;
    }
};

} // namespace tfm::file
