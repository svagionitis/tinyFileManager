/// @file IFileSystem.h
/// @brief Abstract filesystem seam enabling offline deterministic testing.
#pragma once

#include <cstddef>
#include <cstdint>

#include <limits>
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

    /// @brief Read up to maxBytes starting at byte offset into outBytes.
    /// @details Defaults to slicing readBytes() so existing mock implementations stay valid.
    ///          Returns FileError::Ok with empty outBytes when maxBytes == 0 or offset >= size.
    /// @param[in] path Normalized path to read.
    /// @param[in] offset Zero-based byte offset.
    /// @param[in] maxBytes Maximum number of bytes to read.
    /// @param[out] outBytes Cleared and populated with the requested slice on success.
    /// @return FileError::Ok on success (including short read at EOF), or an error code.
    [[nodiscard]] virtual FileError readRange(std::string_view path,
                                              std::uint64_t offset,
                                              std::size_t maxBytes,
                                              std::vector<std::uint8_t>& outBytes) const {
        outBytes.clear();
        if (maxBytes == 0U) {
            FileStat st{};
            const FileError stErr{stat(path, st)};
            if (stErr != FileError::Ok) {
                return stErr;
            }
            return st.isDirectory ? FileError::InvalidPath : FileError::Ok;
        }

        std::vector<std::uint8_t> full{};
        const FileError err{readBytes(path, full)};
        if (err != FileError::Ok) {
            return err;
        }
        const std::uint64_t totalSize{static_cast<std::uint64_t>(full.size())};
        if (offset >= totalSize) {
            return FileError::Ok;
        }

        const std::size_t startIdx{static_cast<std::size_t>(offset)};
        const std::size_t remain{full.size() - startIdx};
        const std::size_t count{(remain < maxBytes) ? remain : maxBytes};
        outBytes.assign(full.begin() + static_cast<std::ptrdiff_t>(startIdx),
                        full.begin() + static_cast<std::ptrdiff_t>(startIdx + count));
        return FileError::Ok;
    }

    /// @brief Atomically write bytes to a file (write temp + replace).
    /// @param[in] path Destination path.
    /// @param[in] data Byte buffer to persist.
    /// @return FileError::Ok on success, or an error code on failure.
    [[nodiscard]] virtual FileError writeAtomic(std::string_view path,
                                                const std::vector<std::uint8_t>& data) = 0;

    /// @brief Write a chunk of bytes at a specific byte offset (creating the file if needed).
    /// @details Defaults to read-modify-write via writeAtomic() so existing mocks stay valid.
    /// @param[in] path Destination file path.
    /// @param[in] offset Zero-based byte offset to write at.
    /// @param[in] data Chunk bytes to write.
    /// @param[in] truncate When true, truncates/recreates the file before writing.
    /// @return FileError::Ok on success, or an error code on failure.
    [[nodiscard]] virtual FileError writeRange(std::string_view path,
                                               std::uint64_t offset,
                                               const std::vector<std::uint8_t>& data,
                                               bool truncate = false) {
        std::vector<std::uint8_t> buf{};
        if (!truncate && exists(path)) {
            const FileError rErr{readBytes(path, buf)};
            if (rErr != FileError::Ok) {
                return rErr;
            }
        }
        const std::uint64_t endPos{offset + static_cast<std::uint64_t>(data.size())};
        if (endPos > static_cast<std::uint64_t>(buf.size())) {
            buf.resize(static_cast<std::size_t>(endPos), 0U);
        }
        for (std::size_t i{0U}; i < data.size(); ++i) {
            buf[static_cast<std::size_t>(offset) + i] = data[i];
        }
        return writeAtomic(path, buf);
    }

    /// @brief Append bytes sequentially to the end of a file (creating it if absent).
    /// @details Defaults to stat() + writeRange() at EOF so existing mocks remain valid.
    /// @param[in] path Destination file path.
    /// @param[in] data Byte buffer to append.
    /// @return FileError::Ok on success, or an error code on failure.
    [[nodiscard]] virtual FileError appendBytes(std::string_view path,
                                                const std::vector<std::uint8_t>& data) {
        if (path.empty()) {
            return FileError::InvalidPath;
        }
        std::uint64_t offset{0U};
        if (exists(path)) {
            FileStat st{};
            const FileError stErr{stat(path, st)};
            if (stErr != FileError::Ok) {
                return stErr;
            }
            if (st.isDirectory) {
                return FileError::InvalidPath;
            }
            offset = st.sizeBytes;
        }
        return writeRange(path, offset, data, false);
    }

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

    /// @brief Move a file or directory to the OS Recycle Bin / Trash.
    /// @param[in] path Existing local path to move to Trash.
    /// @return FileError::Ok on success, InvalidPath on unsafe input, or IoError if unsupported.
    [[nodiscard]] virtual FileError moveToTrash(std::string_view /*path*/) {
        return FileError::IoError;
    }

    /// @brief Flush file data and metadata to non-volatile storage (fsync / FlushFileBuffers).
    /// @param[in] path Existing file path to synchronize.
    /// @return FileError::Ok on success, FileError::SyncFailed on barrier failure, or error.
    [[nodiscard]] virtual FileError syncFile(std::string_view path) = 0;

    /// @brief Restrict file permissions to owner read/write (POSIX 0600).
    /// @details On Windows, user-profile ACLs govern access and this method returns FileError::Ok.
    ///          Custom mock filesystems inherit a no-op returning FileError::Ok.
    /// @param[in] path Existing regular file path.
    /// @return FileError::Ok on success, or an error code on failure.
    [[nodiscard]] virtual FileError setPrivateMode(std::string_view path) {
        static_cast<void>(path);
        return FileError::Ok;
    }

    /// @brief Flush directory entries to non-volatile storage (POSIX fsync on O_DIRECTORY).
    /// @param[in] dirPath Existing directory path to synchronize.
    /// @return FileError::Ok on success, FileError::SyncFailed on barrier failure, or error.
    [[nodiscard]] virtual FileError syncDir(std::string_view dirPath) = 0;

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

    /// @brief Atomically create a new file only if it does not already exist.
    /// @details Uses OS-level exclusive creation (Win32 CREATE_NEW / POSIX O_EXCL) in
    ///          LocalFileSystem to prevent TOCTOU races on lockfiles. Defaults to an
    ///          exists()+writeAtomic() fallback for custom mocks.
    /// @param[in] path Destination file path.
    /// @param[in] data Byte buffer to write into the newly created file.
    /// @return FileError::Ok on creation, FileError::AlreadyExists if present, or an error.
    [[nodiscard]] virtual FileError createFileExclusive(std::string_view path,
                                                        const std::vector<std::uint8_t>& data) {
        if (exists(path)) {
            return FileError::AlreadyExists;
        }
        return writeAtomic(path, data);
    }

    /// @brief Query available free bytes on the filesystem containing path.
    /// @details Defaults to reporting unlimited free space (UINT64_MAX) so legacy
    ///          mock filesystems remain backward-compatible.
    /// @param[in] path Existing directory or file path on the target volume.
    /// @param[out] outFreeBytes Populated with available bytes on FileError::Ok.
    /// @return FileError::Ok on success, or an error code on failure.
    [[nodiscard]] virtual FileError queryFreeSpace(std::string_view path,
                                                   std::uint64_t& outFreeBytes) const {
        if (path.empty()) {
            return FileError::InvalidPath;
        }
        outFreeBytes = std::numeric_limits<std::uint64_t>::max();
        return FileError::Ok;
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
