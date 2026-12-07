/// @file TestMqttClient.cpp
/// @brief Fragmented TCP stream and fault-injection tests for MqttClient.
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "ITransport.h"
#include "MockTransport.h"
#include "MqttClient.h"

namespace {

using tfm::sync::ITransport;
using tfm::sync::MqttBrokerConfig;
using tfm::sync::MqttClient;
using tfm::sync::MqttCodec;
using tfm::sync::MqttPublishPacket;
using tfm::sync::MqttQos;
using tfm::sync::MqttTopic;
using tfm::sync::SyncError;

class MockSyncTransport final : public ITransport {
public:
    tfm::test::MockTransport inner{};

    bool connect(std::string_view /*host*/,
                 std::uint16_t /*port*/,
                 std::uint32_t /*timeoutMs*/) override {
        inner.setConnected(true);
        return true;
    }

    void disconnect() noexcept override { inner.setConnected(false); }

    bool isConnected() const noexcept override { return inner.isConnected(); }

    std::size_t read(std::uint8_t* dst,
                     std::size_t maxLen,
                     std::uint32_t /*timeoutMs*/) noexcept override {
        return inner.read(dst, maxLen);
    }

    std::size_t write(const std::uint8_t* src, std::size_t len) noexcept override {
        return inner.write(src, len);
    }
};

TEST(TestMqttClient, HandlesOneByteFragmentedHandshakeSubPubAndPing) {
    MockSyncTransport transport{};
    transport.inner.setMaxReadChunk(1U);

    // Stage CONNACK (0x00), SUBACK (id=1, qos=1), PUBACK (id=2), PINGRESP, and inbound PUBLISH.
    transport.inner.feedRx({0x20U, 0x02U, 0x00U, 0x00U});
    transport.inner.feedRx({0x90U, 0x03U, 0x00U, 0x01U, 0x01U});
    transport.inner.feedRx({0x40U, 0x02U, 0x00U, 0x02U});
    transport.inner.feedRx({0xD0U, 0x00U});

    MqttPublishPacket inbound{};
    inbound.topic = "tfm/v1/lib1/manifest/nodeB";
    inbound.payload = {'O', 'K'};
    inbound.qos = MqttQos::AtLeastOnce;
    inbound.packetId = 55U;
    std::vector<std::uint8_t> pubWire{};
    ASSERT_TRUE(MqttCodec::encodePublish(inbound, pubWire));
    transport.inner.feedRx(pubWire);

    MqttBrokerConfig cfg{};
    cfg.connectOpts.clientId = "nodeA";
    MqttClient client{transport, cfg};

    EXPECT_EQ(client.connect(), SyncError::Ok);
    EXPECT_TRUE(client.isConnected());

    const auto filter{MqttTopic::create("tfm/v1/lib1/#").value()};
    EXPECT_EQ(client.subscribe(filter, MqttQos::AtLeastOnce), SyncError::Ok);

    const auto pubTopic{MqttTopic::create("tfm/v1/lib1/manifest/nodeA").value()};
    EXPECT_EQ(client.publish(pubTopic, {'H', 'I'}, MqttQos::AtLeastOnce, true), SyncError::Ok);

    EXPECT_EQ(client.ping(), SyncError::Ok);

    EXPECT_EQ(client.poll(128U), SyncError::Ok);
    const auto msg{client.popMessage()};
    ASSERT_TRUE(msg.has_value());
    EXPECT_EQ(msg->topic, inbound.topic);
    EXPECT_EQ(msg->payload, inbound.payload);

    client.disconnect();
    EXPECT_FALSE(client.isConnected());
}

TEST(TestMqttClient, RejectsAuthFailureAndOversizedPackets) {
    MockSyncTransport transport{};
    transport.inner.feedRx({0x20U, 0x02U, 0x00U, 0x05U}); // CONNACK not authorized

    MqttBrokerConfig cfg{};
    cfg.connectOpts.clientId = "nodeA";
    cfg.maxPacketBytes = 64U;
    MqttClient client{transport, cfg};

    EXPECT_EQ(client.connect(), SyncError::AuthError);
    EXPECT_FALSE(client.isConnected());

    // Now accept connect, then feed an oversized PUBLISH header (remainingLen = 128 > 64).
    transport.inner.feedRx({0x20U, 0x02U, 0x00U, 0x00U});
    transport.inner.feedRx({0x30U, 0x80U, 0x01U});
    EXPECT_EQ(client.connect(), SyncError::Ok);
    EXPECT_EQ(client.poll(8U), SyncError::SizeExceeded);
    EXPECT_FALSE(client.isConnected());
}

} // namespace
