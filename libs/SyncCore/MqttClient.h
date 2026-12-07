/// @file MqttClient.h
/// @brief Bounded MQTT v3.1.1 client with fragmented TCP reassembly and QoS 1 tracking.
#pragma once

#include <cstddef>
#include <cstdint>

#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "ITransport.h"
#include "MqttCodec.h"
#include "SyncTypes.h"

namespace tfm::sync {

/// @struct MqttBrokerConfig
/// @brief Connection and safety limits for MqttClient.
struct MqttBrokerConfig final {
    std::string host{"127.0.0.1"};
    std::uint16_t port{1883U};
    std::uint32_t timeoutMs{3000U};
    std::size_t maxPacketBytes{4U * 1024U * 1024U};
    MqttConnectOpts connectOpts{};
};

/// @class MqttClient
/// @brief Non-throwing MQTT v3.1.1 session client operating over ITransport.
class MqttClient final {
public:
    using MessageCallback = std::function<void(const MqttPublishPacket&)>;

    /// @brief Construct an MqttClient bound to an external ITransport seam.
    /// @param[in] transport Non-owning reference to transport (TCP or MockTransport).
    /// @param[in] config Broker and packet-limit configuration.
    MqttClient(ITransport& transport, MqttBrokerConfig config);

    /// @brief Register callback invoked when inbound PUBLISH packets arrive.
    /// @param[in] callback Handler function.
    void setMessageCallback(MessageCallback callback);

    /// @brief Connect transport and perform MQTT CONNECT / CONNACK handshake.
    /// @return SyncError::Ok on CONNACK 0x00; error code otherwise.
    [[nodiscard]] SyncError connect();

    /// @brief Send MQTT DISCONNECT and close underlying transport.
    void disconnect() noexcept;

    /// @brief Check whether MQTT session is established.
    /// @return True if connected and CONNACK succeeded.
    [[nodiscard]] bool isConnected() const noexcept { return sessionOpen_ && transport_.isConnected(); }

    /// @brief Subscribe to an MQTT topic filter and await SUBACK.
    /// @param[in] filter Validated topic filter.
    /// @param[in] qos Requested QoS level.
    /// @return SyncError::Ok on granted subscription.
    [[nodiscard]] SyncError subscribe(const MqttTopic& filter, MqttQos qos);

    /// @brief Publish a message (QoS 0 or QoS 1 with PUBACK verification).
    /// @param[in] topic Validated publish topic (no wildcards).
    /// @param[in] payload Raw payload bytes.
    /// @param[in] qos QoS level.
    /// @param[in] retain Retain flag.
    /// @return SyncError::Ok on success.
    [[nodiscard]] SyncError publish(const MqttTopic& topic,
                                    const std::vector<std::uint8_t>& payload,
                                    MqttQos qos,
                                    bool retain);

    /// @brief Send PINGREQ and await PINGRESP.
    /// @return SyncError::Ok if PINGRESP received.
    [[nodiscard]] SyncError ping();

    /// @brief Pump inbound bytes from transport and dispatch complete packets.
    /// @param[in] maxSteps Maximum transport reads to execute in this poll.
    /// @return SyncError::Ok or protocol/disconnect error.
    [[nodiscard]] SyncError poll(std::size_t maxSteps = 16U);

    /// @brief Drain any buffered inbound PUBLISH packets (used when no callback set).
    /// @return Popped oldest packet, or std::nullopt if empty.
    [[nodiscard]] std::optional<MqttPublishPacket> popMessage();

private:
    [[nodiscard]] bool writeAll(const std::vector<std::uint8_t>& data) noexcept;
    [[nodiscard]] SyncError readPacket(MqttFixedHeader& outHdr,
                                       std::vector<std::uint8_t>& outBody,
                                       std::size_t maxReads);
    [[nodiscard]] std::uint16_t nextPacketId() noexcept;
    void handlePublish(const MqttFixedHeader& hdr, const std::vector<std::uint8_t>& body);

    ITransport& transport_;
    MqttBrokerConfig config_{};
    MessageCallback onMessage_{};
    std::vector<std::uint8_t> rxBuf_{};
    std::deque<MqttPublishPacket> inbox_{};
    std::uint16_t packetIdSeq_{0U};
    bool sessionOpen_{false};
};

} // namespace tfm::sync
