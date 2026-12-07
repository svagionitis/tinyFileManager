/// @file TestMqttCodecZeroHeap.cpp
/// @brief Zero-heap CERT ERR55-CPP and MC/DC tests for MqttCodec.
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include "MqttCodec.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::sync::DecodeStatus;
using tfm::sync::MqttCodec;
using tfm::sync::MqttConnectOpts;
using tfm::sync::MqttFixedHeader;
using tfm::sync::MqttPacketType;
using tfm::sync::MqttPublishPacket;
using tfm::sync::MqttQos;
using tfm::sync::MqttTopic;
using tfm::test::ZeroHeapGuard;

TEST(TestMqttCodecZeroHeap, DecodeHeaderAllocatesZeroHeapAndChecksBoundaries) {
    // 1-byte max remaining length (127)
    const std::uint8_t hdr1[2U]{0x30U, 0x7FU};
    // 2-byte min remaining length (128)
    const std::uint8_t hdr2[3U]{0x30U, 0x80U, 0x01U};
    // 2-byte max (16383)
    const std::uint8_t hdr3[3U]{0x30U, 0xFFU, 0x7FU};
    // 3-byte min (16384)
    const std::uint8_t hdr4[4U]{0x30U, 0x80U, 0x80U, 0x01U};
    // 4-byte max (268,435,455)
    const std::uint8_t hdrMax[5U]{0x30U, 0xFFU, 0xFFU, 0xFFU, 0x7FU};
    // 5-byte overflow (malformed)
    const std::uint8_t hdrOverflow[5U]{0x30U, 0x80U, 0x80U, 0x80U, 0x80U};
    // Reserved type 0 (malformed)
    const std::uint8_t hdrBadType[2U]{0x00U, 0x00U};
    // Truncated multi-byte length (incomplete)
    const std::uint8_t hdrTrunc[2U]{0x30U, 0x80U};

    MqttFixedHeader out{};
    {
        ZeroHeapGuard guard{};

        EXPECT_EQ(MqttCodec::decodeHeader(hdr1, sizeof(hdr1), out), DecodeStatus::Complete);
        EXPECT_EQ(out.remainingLen, 127U);
        EXPECT_EQ(out.headerBytes, 2U);

        EXPECT_EQ(MqttCodec::decodeHeader(hdr2, sizeof(hdr2), out), DecodeStatus::Complete);
        EXPECT_EQ(out.remainingLen, 128U);
        EXPECT_EQ(out.headerBytes, 3U);

        EXPECT_EQ(MqttCodec::decodeHeader(hdr3, sizeof(hdr3), out), DecodeStatus::Complete);
        EXPECT_EQ(out.remainingLen, 16383U);

        EXPECT_EQ(MqttCodec::decodeHeader(hdr4, sizeof(hdr4), out), DecodeStatus::Complete);
        EXPECT_EQ(out.remainingLen, 16384U);
        EXPECT_EQ(out.headerBytes, 4U);

        EXPECT_EQ(MqttCodec::decodeHeader(hdrMax, sizeof(hdrMax), out), DecodeStatus::Complete);
        EXPECT_EQ(out.remainingLen, MqttCodec::kMaxRemainingLen);
        EXPECT_EQ(out.headerBytes, 5U);

        EXPECT_EQ(MqttCodec::decodeHeader(hdrOverflow, sizeof(hdrOverflow), out),
                  DecodeStatus::Malformed);
        EXPECT_EQ(MqttCodec::decodeHeader(hdrBadType, sizeof(hdrBadType), out),
                  DecodeStatus::Malformed);
        EXPECT_EQ(MqttCodec::decodeHeader(hdrTrunc, sizeof(hdrTrunc), out),
                  DecodeStatus::Incomplete);
        EXPECT_EQ(MqttCodec::decodeHeader(nullptr, 0U, out), DecodeStatus::Incomplete);

        EXPECT_EQ(guard.allocCount(), 0U);
    }
}

TEST(TestMqttCodecZeroHeap, RoundTripsPublishConnectAndControlPackets) {
    MqttConnectOpts opts{};
    opts.clientId = "tfm-node-1";
    opts.keepAliveSec = 30U;
    opts.willTopic = "tfm/v1/lib/presence/node1";
    opts.willPayload = "offline";
    opts.username = "user";
    opts.password = "secret";

    std::vector<std::uint8_t> connectWire{};
    ASSERT_TRUE(MqttCodec::encodeConnect(opts, connectWire));
    MqttFixedHeader hdr{};
    ASSERT_EQ(MqttCodec::decodeHeader(connectWire.data(), connectWire.size(), hdr),
              DecodeStatus::Complete);
    EXPECT_EQ(hdr.type, MqttPacketType::Connect);
    EXPECT_EQ(hdr.headerBytes + hdr.remainingLen, connectWire.size());

    // QoS 1 PUBLISH round-trip
    MqttPublishPacket pub{};
    pub.topic = "tfm/v1/lib/manifest/node1";
    pub.payload = {0x01U, 0x02U, 0x03U, 0x04U};
    pub.qos = MqttQos::AtLeastOnce;
    pub.retain = true;
    pub.packetId = 42U;

    std::vector<std::uint8_t> pubWire{};
    ASSERT_TRUE(MqttCodec::encodePublish(pub, pubWire));
    ASSERT_EQ(MqttCodec::decodeHeader(pubWire.data(), pubWire.size(), hdr),
              DecodeStatus::Complete);

    MqttPublishPacket decoded{};
    ASSERT_TRUE(MqttCodec::decodePublish(
        hdr, pubWire.data() + hdr.headerBytes, hdr.remainingLen, decoded));
    EXPECT_EQ(decoded.topic, pub.topic);
    EXPECT_EQ(decoded.payload, pub.payload);
    EXPECT_EQ(decoded.qos, MqttQos::AtLeastOnce);
    EXPECT_TRUE(decoded.retain);
    EXPECT_EQ(decoded.packetId, 42U);

    // Reject wildcard topic on PUBLISH
    MqttPublishPacket badPub{pub};
    badPub.topic = "tfm/v1/lib/#";
    EXPECT_FALSE(MqttCodec::encodePublish(badPub, pubWire));

    // SUBSCRIBE / SUBACK / PUBACK round-trip
    std::vector<std::uint8_t> subWire{};
    const auto filter{MqttTopic::create("tfm/v1/lib/#").value()};
    ASSERT_TRUE(MqttCodec::encodeSubscribe(7U, filter, MqttQos::AtLeastOnce, subWire));
    ASSERT_EQ(MqttCodec::decodeHeader(subWire.data(), subWire.size(), hdr),
              DecodeStatus::Complete);
    EXPECT_EQ(hdr.type, MqttPacketType::Subscribe);

    std::vector<std::uint8_t> pubAckWire{};
    MqttCodec::encodePubAck(99U, pubAckWire);
    std::uint16_t ackId{0U};
    ASSERT_TRUE(MqttCodec::decodePubAck(pubAckWire.data() + 2U, 2U, ackId));
    EXPECT_EQ(ackId, 99U);
}

} // namespace
