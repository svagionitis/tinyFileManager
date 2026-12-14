/// @file LocalFolderSyncChannel.h
/// @brief FreeFileSync-style direct folder/USB/SMB/NFS ISyncChannel over IFileSystem.
#pragma once

#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "DirectoryLock.h"
#include "IFileSystem.h"
#include "ISyncChannel.h"

namespace tfm::sync {

/// @struct LocalFolderConfig
/// @brief Target root and deletion/versioning options for LocalFolderSyncChannel.
struct LocalFolderConfig final {
    std::string remoteRoot{};
    DeletionPolicy deletionPolicy{DeletionPolicy::Versioning};
    std::int64_t nowEpochMs{0};
};

/// @class LocalFolderSyncChannel
/// @brief Direct filesystem sync channel for local disks, USB drives, and mounted SMB/NFS shares.
class LocalFolderSyncChannel final : public ISyncChannel {
public:
    /// @brief Construct a LocalFolderSyncChannel over an IFileSystem seam.
    /// @param[in] fs Non-owning reference to filesystem seam.
    /// @param[in] config Remote root path and versioning policy.
    LocalFolderSyncChannel(tfm::file::IFileSystem& fs, LocalFolderConfig config);

    /// @copydoc ISyncChannel::channelKind
    [[nodiscard]] SyncChannelKind channelKind() const noexcept override {
        return SyncChannelKind::LocalFolder;
    }

    /// @copydoc ISyncChannel::connect
    [[nodiscard]] SyncError connect() override;

    /// @copydoc ISyncChannel::disconnect
    void disconnect() noexcept override;

    /// @copydoc ISyncChannel::isConnected
    [[nodiscard]] bool isConnected() const noexcept override { return connected_; }

    /// @copydoc ISyncChannel::fetchManifest
    [[nodiscard]] SyncError fetchManifest(std::vector<SyncEntry>& outEntries) override;

    /// @copydoc ISyncChannel::publishManifest
    [[nodiscard]] SyncError publishManifest(const std::vector<SyncEntry>& entries) override;

    /// @copydoc ISyncChannel::pullFile
    [[nodiscard]] SyncError pullFile(const tfm::file::RelativePath& relPath,
                                     std::vector<std::uint8_t>& outBytes) override;

    /// @copydoc ISyncChannel::pushFile
    [[nodiscard]] SyncError pushFile(const tfm::file::RelativePath& relPath,
                                     const tfm::file::ContentHash& hash,
                                     const std::vector<std::uint8_t>& data) override;

    /// @copydoc ISyncChannel::moveRemote
    [[nodiscard]] SyncError moveRemote(const tfm::file::RelativePath& fromPath,
                                       const tfm::file::RelativePath& toPath) override;

    /// @copydoc ISyncChannel::deleteRemote
    [[nodiscard]] SyncError deleteRemote(const tfm::file::RelativePath& relPath) override;

    /// @copydoc ISyncChannel::supportsChunkedTransfer
    [[nodiscard]] bool supportsChunkedTransfer() const noexcept override { return true; }

    /// @copydoc ISyncChannel::queryResumeOffset
    [[nodiscard]] SyncError queryResumeOffset(const tfm::file::RelativePath& relPath,
                                              std::uint64_t expectedSize,
                                              const tfm::file::ContentHash& expectedHash,
                                              std::uint64_t& outOffset) override;

    /// @copydoc ISyncChannel::pullChunk
    [[nodiscard]] SyncError pullChunk(const tfm::file::RelativePath& relPath,
                                      std::uint64_t offset,
                                      std::size_t maxBytes,
                                      std::vector<std::uint8_t>& outBytes) override;

    /// @copydoc ISyncChannel::pushChunk
    [[nodiscard]] SyncError pushChunk(const tfm::file::RelativePath& relPath,
                                      std::uint64_t offset,
                                      const std::vector<std::uint8_t>& data,
                                      bool isFinal,
                                      const tfm::file::ContentHash& expectedHash,
                                      std::uint64_t totalSize) override;

    /// @copydoc ISyncChannel::acquireRemoteLock
    [[nodiscard]] SyncError acquireRemoteLock(std::string_view nodeId,
                                              std::int64_t nowEpochMs,
                                              std::int64_t staleAfterMs) override;

    /// @copydoc ISyncChannel::releaseRemoteLock
    void releaseRemoteLock() noexcept override;

    /// @copydoc ISyncChannel::queryRemoteFreeSpace
    [[nodiscard]] SyncError queryRemoteFreeSpace(std::uint64_t& outFreeBytes) const override;

private:
    [[nodiscard]] std::string joinRemote(std::string_view rel) const;
    [[nodiscard]] SyncError archiveVersion(const tfm::file::RelativePath& relPath);
    [[nodiscard]] SyncError scanRecursive(std::string_view dirPath,
                                          std::string_view relPrefix,
                                          std::size_t depth,
                                          std::vector<SyncEntry>& outEntries) const;

    tfm::file::IFileSystem& fs_;
    LocalFolderConfig config_{};
    DirectoryLock remoteLock_{};
    bool connected_{false};
};

} // namespace tfm::sync
