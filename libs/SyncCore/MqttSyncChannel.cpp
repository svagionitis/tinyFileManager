/// @file MqttSyncChannel.cpp
/// @brief Implementation of MqttSyncChannel over MqttClient.
#include "MqttSyncChannel.h"

#include <cstdint>

#include <string>
#include <utility>
#include <vector>

#include "SyncStateDb.h"

namespace tfm::sync {

MqttSyncChannel::MqttSyncChannel(MqttClient& client, MqttChannelConfig config)
    : client_{client}, config_{std::move(config)} {}

std::string MqttSyncChannel::topicPrefix() const {
    return "tfm/v1/" + config_.libraryId.str() + "/";
}

SyncError MqttSyncChannel::connect() {
    const SyncError err{client_.connect()};
    if (err != SyncError::Ok) {
        return err;
    }

    const auto filter{MqttTopic::create(topicPrefix() + "#")};
    if (!filter.has_value()) {
        return SyncError::InvalidArg;
    }
    return client_.subscribe(*filter, MqttQos::AtLeastOnce);
}

void MqttSyncChannel::disconnect() noexcept {
    client_.disconnect();
}

bool MqttSyncChannel::isConnected() const noexcept {
    return client_.isConnected();
}

void MqttSyncChannel::ingestPendingMessages() {
    static_cast<void>(client_.poll(32U));

    const std::string remoteManifestTopic{
        topicPrefix() + "manifest/" + config_.remoteNodeId.str()};
    const std::string blobPrefix{
        topicPrefix() + "blob/" + config_.remoteNodeId.str() + "/"};

    while (auto msg = client_.popMessage()) {
        if (msg->topic == remoteManifestTopic) {
            std::vector<SyncEntry> parsed{};
            if (SyncStateDb::parse(msg->payload, parsed) == SyncError::Ok) {
                cachedRemoteManifest_ = std::move(parsed);
                hasRemoteManifest_ = true;
            }
            continue;
        }
        if (msg->topic.rfind(blobPrefix, 0U) == 0U) {
            const std::string relStr{msg->topic.substr(blobPrefix.size())};
            const auto validRel{tfm::file::RelativePath::create(relStr)};
            if (validRel.has_value()) {
                receivedBlobs_[validRel->str()] = std::move(msg->payload);
            }
        }
    }
}

SyncError MqttSyncChannel::fetchManifest(std::vector<SyncEntry>& outEntries) {
    if (!isConnected()) {
        return SyncError::Disconnected;
    }
    ingestPendingMessages();
    outEntries = cachedRemoteManifest_;
    return SyncError::Ok;
}

SyncError MqttSyncChannel::publishManifest(const std::vector<SyncEntry>& entries) {
    if (!isConnected()) {
        return SyncError::Disconnected;
    }
    const auto topic{MqttTopic::create(
        topicPrefix() + "manifest/" + config_.localNodeId.str())};
    if (!topic.has_value()) {
        return SyncError::InvalidArg;
    }
    const std::vector<std::uint8_t> bytes{SyncStateDb::serialize(entries)};
    return client_.publish(*topic, bytes, MqttQos::AtLeastOnce, true);
}

SyncError MqttSyncChannel::pullFile(const tfm::file::RelativePath& relPath,
                                    std::vector<std::uint8_t>& outBytes) {
    outBytes.clear();
    if (!isConnected()) {
        return SyncError::Disconnected;
    }
    ingestPendingMessages();

    const auto it{receivedBlobs_.find(relPath.str())};
    if (it == receivedBlobs_.end()) {
        return SyncError::NotFound;
    }
    outBytes = it->second;
    return SyncError::Ok;
}

SyncError MqttSyncChannel::pushFile(const tfm::file::RelativePath& relPath,
                                    const tfm::file::ContentHash& /*hash*/,
                                    const std::vector<std::uint8_t>& data) {
    if (!isConnected()) {
        return SyncError::Disconnected;
    }
    if (static_cast<std::uint64_t>(data.size()) > config_.maxInlineFileBytes) {
        return SyncError::SizeExceeded;
    }
    const auto topic{MqttTopic::create(
        topicPrefix() + "blob/" + config_.localNodeId.str() + "/" + relPath.str())};
    if (!topic.has_value() || !topic->isPublishValid()) {
        return SyncError::InvalidArg;
    }
    return client_.publish(*topic, data, MqttQos::AtLeastOnce, false);
}

SyncError MqttSyncChannel::moveRemote(const tfm::file::RelativePath& fromPath,
                                      const tfm::file::RelativePath& toPath) {
    if (!isConnected()) {
        return SyncError::Disconnected;
    }
    const auto topic{MqttTopic::create(
        topicPrefix() + "delta/" + config_.localNodeId.str())};
    if (!topic.has_value()) {
        return SyncError::InvalidArg;
    }
    const std::string payloadStr{"MOVE\t" + fromPath.str() + "\t" + toPath.str()};
    std::vector<std::uint8_t> bytes{};
    bytes.reserve(payloadStr.size());
    for (const char ch : payloadStr) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return client_.publish(*topic, bytes, MqttQos::AtLeastOnce, false);
}

SyncError MqttSyncChannel::deleteRemote(const tfm::file::RelativePath& relPath) {
    if (!isConnected()) {
        return SyncError::Disconnected;
    }
    const auto topic{MqttTopic::create(
        topicPrefix() + "delta/" + config_.localNodeId.str())};
    if (!topic.has_value()) {
        return SyncError::InvalidArg;
    }
    const std::string payloadStr{"DELETE\t" + relPath.str()};
    std::vector<std::uint8_t> bytes{};
    bytes.reserve(payloadStr.size());
    for (const char ch : payloadStr) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return client_.publish(*topic, bytes, MqttQos::AtLeastOnce, false);
}

} // namespace tfm::sync
