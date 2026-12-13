/// @file ISyncChannel.h
/// @brief Pluggable transport seam decoupling SyncEngine from wire protocols.
#pragma once

#include <cstddef>
#include <cstdint>

#include <vector>

#include "FileValueObjects.h"
#include "SyncTypes.h"

namespace tfm::sync {

/// @class ISyncChannel
/// @brief Transport-agnostic sync channel (MQTT, LocalFolder, DirectTcp, HttpRest).
class ISyncChannel {
public:
    /// @brief Virtual destructor for polymorphic ownership.
    virtual ~ISyncChannel() = default;

    /// @brief Identify the concrete transport backend kind.
    /// @return SyncChannelKind enum value.
    [[nodiscard]] virtual SyncChannelKind channelKind() const noexcept = 0;

    /// @brief Open or prepare the underlying sync channel.
    /// @return SyncError::Ok on success.
    [[nodiscard]] virtual SyncError connect() = 0;

    /// @brief Close the sync channel cleanly.
    virtual void disconnect() noexcept = 0;

    /// @brief Query whether the channel is ready for operations.
    /// @return True if connected.
    [[nodiscard]] virtual bool isConnected() const noexcept = 0;

    /// @brief Fetch the remote peer or folder manifest snapshot.
    /// @param[out] outEntries Populated with validated remote SyncEntry records.
    /// @return SyncError::Ok on success.
    [[nodiscard]] virtual SyncError fetchManifest(std::vector<SyncEntry>& outEntries) = 0;

    /// @brief Publish the updated local manifest snapshot to the remote target.
    /// @param[in] entries Current manifest entries.
    /// @return SyncError::Ok on success.
    [[nodiscard]] virtual SyncError publishManifest(const std::vector<SyncEntry>& entries) = 0;

    /// @brief Download a remote file payload.
    /// @param[in] relPath Validated relative path of the file.
    /// @param[out] outBytes Cleared and populated with file payload bytes.
    /// @return SyncError::Ok on success.
    [[nodiscard]] virtual SyncError pullFile(const tfm::file::RelativePath& relPath,
                                             std::vector<std::uint8_t>& outBytes) = 0;

    /// @brief Upload a local file payload to the remote target.
    /// @param[in] relPath Validated relative path of the file.
    /// @param[in] hash SHA-256 digest of the payload.
    /// @param[in] data Raw file bytes to transfer.
    /// @return SyncError::Ok on success.
    [[nodiscard]] virtual SyncError pushFile(const tfm::file::RelativePath& relPath,
                                             const tfm::file::ContentHash& hash,
                                             const std::vector<std::uint8_t>& data) = 0;

    /// @brief Move or rename a file on the remote target without re-transferring bytes.
    /// @param[in] fromPath Existing remote relative path.
    /// @param[in] toPath New remote relative path.
    /// @return SyncError::Ok on success.
    [[nodiscard]] virtual SyncError moveRemote(const tfm::file::RelativePath& fromPath,
                                               const tfm::file::RelativePath& toPath) = 0;

    /// @brief Delete a file on the remote target.
    /// @param[in] relPath Remote relative path to remove.
    /// @return SyncError::Ok on success.
    [[nodiscard]] virtual SyncError deleteRemote(const tfm::file::RelativePath& relPath) = 0;

    /// @brief Indicate whether this channel supports O(1)-memory chunked push/pull/resume.
    [[nodiscard]] virtual bool supportsChunkedTransfer() const noexcept { return false; }

    /// @brief Query a valid resumable byte offset for a pending remote `.tfm-part` upload.
    [[nodiscard]] virtual SyncError queryResumeOffset(
        const tfm::file::RelativePath& relPath,
        std::uint64_t expectedSize,
        const tfm::file::ContentHash& expectedHash,
        std::uint64_t& outOffset) {
        (void)relPath;
        (void)expectedSize;
        (void)expectedHash;
        outOffset = 0U;
        return SyncError::Ok;
    }

    /// @brief Pull a single bounded chunk from a remote file starting at offset.
    [[nodiscard]] virtual SyncError pullChunk(const tfm::file::RelativePath& relPath,
                                              std::uint64_t offset,
                                              std::size_t maxBytes,
                                              std::vector<std::uint8_t>& outBytes) {
        (void)relPath;
        (void)offset;
        (void)maxBytes;
        outBytes.clear();
        return SyncError::ProtocolError;
    }

    /// @brief Push a single bounded chunk to a remote `.tfm-part` file, committing on isFinal.
    [[nodiscard]] virtual SyncError pushChunk(const tfm::file::RelativePath& relPath,
                                              std::uint64_t offset,
                                              const std::vector<std::uint8_t>& data,
                                              bool isFinal,
                                              const tfm::file::ContentHash& expectedHash,
                                              std::uint64_t totalSize) {
        (void)relPath;
        (void)offset;
        (void)data;
        (void)isFinal;
        (void)expectedHash;
        (void)totalSize;
        return SyncError::ProtocolError;
    }
};

} // namespace tfm::sync
