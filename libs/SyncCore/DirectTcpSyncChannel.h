/// @file DirectTcpSyncChannel.h
/// @brief Brokerless LAN peer-to-peer ISyncChannel over ITransport + PeerFrameCodec.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <vector>

#include "ISyncChannel.h"
#include "ITransport.h"
#include "PeerFrameCodec.h"

namespace tfm::sync {

/// @struct DirectTcpConfig
/// @brief Endpoint and chunking configuration for DirectTcpSyncChannel.
struct DirectTcpConfig final {
    std::string host{"127.0.0.1"};
    std::uint16_t port{7440U};
    std::uint32_t timeoutMs{3000U};
    std::size_t chunkSizeBytes{64U * 1024U};
    NodeId localNodeId{NodeId::create("node-a").value()};
    LibraryId libraryId{LibraryId::create("default").value()};
};

/// @class DirectTcpSyncChannel
/// @brief Brokerless peer-to-peer sync channel over TCP using 16-byte framed binary protocol.
class DirectTcpSyncChannel final : public ISyncChannel {
public:
    /// @brief Construct a DirectTcpSyncChannel over an ITransport seam.
    /// @param[in] transport Non-owning reference to transport.
    /// @param[in] config Peer endpoint and chunking config.
    DirectTcpSyncChannel(ITransport& transport, DirectTcpConfig config);

    /// @copydoc ISyncChannel::channelKind
    [[nodiscard]] SyncChannelKind channelKind() const noexcept override {
        return SyncChannelKind::DirectTcp;
    }

    /// @copydoc ISyncChannel::connect
    [[nodiscard]] SyncError connect() override;

    /// @copydoc ISyncChannel::disconnect
    void disconnect() noexcept override;

    /// @copydoc ISyncChannel::isConnected
    [[nodiscard]] bool isConnected() const noexcept override {
        return handshakeDone_ && transport_.isConnected();
    }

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

private:
    [[nodiscard]] bool sendFrame(PeerOpcode opcode,
                                 std::uint8_t flags,
                                 const std::vector<std::uint8_t>& payload);
    [[nodiscard]] SyncError recvFrame(PeerFrameHeader& outHdr,
                                      std::vector<std::uint8_t>& outPayload);

    ITransport& transport_;
    DirectTcpConfig config_{};
    std::vector<std::uint8_t> rxBuf_{};
    bool handshakeDone_{false};
};

} // namespace tfm::sync
