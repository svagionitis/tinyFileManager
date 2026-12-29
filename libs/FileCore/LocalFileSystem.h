/// @file LocalFileSystem.h
/// @brief Cross-platform POSIX and Win32 implementation of IFileSystem.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string_view>
#include <vector>

#include "FileTypes.h"
#include "IFileSystem.h"

namespace tfm::file {

/// @class LocalFileSystem
/// @brief OS-backed filesystem implementation supporting Linux (POSIX) and Windows (Win32).
/// @details Uses UTF-8 paths via std::filesystem::u8path, enforces a read-size cap in
///          readBytes(), and performs crash-safe atomic writes via temp file + OS replace.
class LocalFileSystem final : public IFileSystem {
public:
    static constexpr std::size_t kDefaultMaxReadBytes{64U * 1024U * 1024U};

    /// @brief Construct a LocalFileSystem with a maximum single-read byte cap.
    /// @param[in] maxReadBytes Maximum file size allowed by readBytes().
    explicit LocalFileSystem(std::size_t maxReadBytes = kDefaultMaxReadBytes) noexcept;

    /// @copydoc IFileSystem::exists
    [[nodiscard]] bool exists(std::string_view path) const noexcept override;

    /// @copydoc IFileSystem::stat
    [[nodiscard]] FileError stat(std::string_view path,
                                 FileStat& outStat) const noexcept override;

    /// @copydoc IFileSystem::readBytes
    [[nodiscard]] FileError readBytes(std::string_view path,
                                      std::vector<std::uint8_t>& outBytes) const override;

    /// @copydoc IFileSystem::readRange
    [[nodiscard]] FileError readRange(std::string_view path,
                                      std::uint64_t offset,
                                      std::size_t maxBytes,
                                      std::vector<std::uint8_t>& outBytes) const override;

    /// @copydoc IFileSystem::writeAtomic
    [[nodiscard]] FileError writeAtomic(std::string_view path,
                                        const std::vector<std::uint8_t>& data) override;

    /// @copydoc IFileSystem::writeRange
    [[nodiscard]] FileError writeRange(std::string_view path,
                                       std::uint64_t offset,
                                       const std::vector<std::uint8_t>& data,
                                       bool truncate = false) override;

    /// @copydoc IFileSystem::appendBytes
    [[nodiscard]] FileError appendBytes(std::string_view path,
                                        const std::vector<std::uint8_t>& data) override;

    /// @copydoc IFileSystem::renameFile
    [[nodiscard]] FileError renameFile(std::string_view fromPath,
                                       std::string_view toPath) override;

    /// @copydoc IFileSystem::removeFile
    [[nodiscard]] FileError removeFile(std::string_view path) override;

    /// @copydoc IFileSystem::moveToTrash
    [[nodiscard]] FileError moveToTrash(std::string_view path) override;

    /// @copydoc IFileSystem::syncFile
    [[nodiscard]] FileError syncFile(std::string_view path) override;

    /// @copydoc IFileSystem::setPrivateMode
    [[nodiscard]] FileError setPrivateMode(std::string_view path) override;

    /// @copydoc IFileSystem::syncDir
    [[nodiscard]] FileError syncDir(std::string_view dirPath) override;

    /// @copydoc IFileSystem::createDirs
    [[nodiscard]] FileError createDirs(std::string_view path) override;

    /// @copydoc IFileSystem::listDir
    [[nodiscard]] FileError listDir(std::string_view dirPath,
                                    std::vector<DirEntry>& outEntries) const override;

    /// @copydoc IFileSystem::listDirFast
    [[nodiscard]] FileError listDirFast(std::string_view dirPath,
                                        ListOrder order,
                                        SymlinkPolicy symlinks,
                                        std::vector<DirEntry>& outEntries) const override;

    /// @copydoc IFileSystem::createFileExclusive
    [[nodiscard]] FileError createFileExclusive(std::string_view path,
                                                const std::vector<std::uint8_t>& data) override;

    /// @copydoc IFileSystem::queryFreeSpace
    [[nodiscard]] FileError queryFreeSpace(std::string_view path,
                                           std::uint64_t& outFreeBytes) const override;

    /// @copydoc IFileSystem::resolveDeviceRoot
    [[nodiscard]] FileError resolveDeviceRoot(std::string_view path,
                                              DeviceRootInfo& outInfo) const override;

private:
    std::size_t maxReadBytes_{kDefaultMaxReadBytes};
};

} // namespace tfm::file
