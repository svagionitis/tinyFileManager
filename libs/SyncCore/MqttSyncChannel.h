/// @file MqttSyncChannel.h
/// @brief MQTT v3.1.1 ISyncChannel implementation over MqttClient.
#pragma once

#include <cstddef>
#include <cstdint>

#include <map>
#include <string>
#include <vector>

#include "ISyncChannel.h"
#include "MqttClient.h"
#include "SyncValueObjects.h"

namespace tfm::sync {

/// @struct MqttChannelConfig
/// @brief Topic namespace and payload bounds for MqttSyncChannel.
struct MqttChannelConfig final {
    LibraryId libraryId{LibraryId::create("default").value()};
    NodeId localNodeId{NodeId::create("node-a").value()};
    NodeId remoteNodeId{NodeId::create("node-b").value()};
    std::uint64_t maxInlineFileBytes{64ULL * 1024ULL * 1024ULL};
    std::size_t chunkSizeBytes{64U * 1024U};
};

/// @class MqttSyncChannel
/// @brief Implements ISyncChannel over MQTT v3.1.1 topics (tfm/v1/<lib>/...).
class MqttSyncChannel final : public ISyncChannel {
public:
    /// @brief Construct an MqttSyncChannel bound to an MqttClient.
    /// @param[in] client Non-owning reference to MqttClient.
    /// @param[in] config Topic and chunking configuration.
    MqttSyncChannel(MqttClient& client, MqttChannelConfig config);

    /// @copydoc ISyncChannel::channelKind
    [[nodiscard]] SyncChannelKind channelKind() const noexcept override {
        return SyncChannelKind::Mqtt;
    }

    /// @copydoc ISyncChannel::connect
    [[nodiscard]] SyncError connect() override;

    /// @copydoc ISyncChannel::disconnect
    void disconnect() noexcept override;

    /// @copydoc ISyncChannel::isConnected
    [[nodiscard]] bool isConnected() const noexcept override;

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
    void ingestPendingMessages();
    [[nodiscard]] std::string topicPrefix() const;

    MqttClient& client_;
    MqttChannelConfig config_{};
    std::vector<SyncEntry> cachedRemoteManifest_{};
    std::map<std::string, std::vector<std::uint8_t>> receivedBlobs_{};
    bool hasRemoteManifest_{false};
};

} // namespace tfm::sync
