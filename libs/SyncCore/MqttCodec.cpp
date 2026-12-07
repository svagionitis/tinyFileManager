/// @file MqttCodec.cpp
/// @brief Implementation of zero-dependency MQTT v3.1.1 wire codec.
#include "MqttCodec.h"

#include <cstddef>
#include <cstdint>

#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace tfm::sync {

namespace {

void appendU16Be(std::vector<std::uint8_t>& dst, std::uint16_t val) {
    dst.push_back(static_cast<std::uint8_t>((val >> 8U) & 0xFFU));
    dst.push_back(static_cast<std::uint8_t>(val & 0xFFU));
}

[[nodiscard]] bool appendUtf8(std::vector<std::uint8_t>& dst, std::string_view text) {
    if (text.size() > static_cast<std::size_t>(std::numeric_limits<std::uint16_t>::max())) {
        return false;
    }
    appendU16Be(dst, static_cast<std::uint16_t>(text.size()));
    for (const char ch : text) {
        dst.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return true;
}

[[nodiscard]] bool appendRemainingLen(std::vector<std::uint8_t>& dst, std::size_t len) {
    if (len > static_cast<std::size_t>(MqttCodec::kMaxRemainingLen)) {
        return false;
    }

    std::uint32_t value{static_cast<std::uint32_t>(len)};
    do {
        std::uint8_t byte{static_cast<std::uint8_t>(value & 0x7FU)};
        value >>= 7U;
        if (value > 0U) {
            byte = static_cast<std::uint8_t>(byte | 0x80U);
        }
        dst.push_back(byte);
    } while (value > 0U);
    return true;
}

[[nodiscard]] bool isValidPacketType(std::uint8_t rawType) noexcept {
    return (rawType >= 1U) && (rawType <= 14U);
}

} // namespace

DecodeStatus MqttCodec::decodeHeader(const std::uint8_t* data,
                                     std::size_t len,
                                     MqttFixedHeader& out) noexcept {
    if ((data == nullptr) || (len < 2U)) {
        return DecodeStatus::Incomplete;
    }

    const std::uint8_t firstByte{data[0U]};
    const std::uint8_t rawType{static_cast<std::uint8_t>((firstByte >> 4U) & 0x0FU)};
    if (!isValidPacketType(rawType)) {
        return DecodeStatus::Malformed;
    }

    std::uint32_t multiplier{1U};
    std::uint32_t value{0U};
    std::size_t index{1U};

    for (std::size_t count{0U}; count < 4U; ++count) {
        if (index >= len) {
            return DecodeStatus::Incomplete;
        }

        const std::uint8_t encoded{data[index]};
        ++index;

        value += static_cast<std::uint32_t>(encoded & 0x7FU) * multiplier;
        if ((encoded & 0x80U) == 0U) {
            out.type = static_cast<MqttPacketType>(rawType);
            out.flags = static_cast<std::uint8_t>(firstByte & 0x0FU);
            out.remainingLen = value;
            out.headerBytes = index;
            return DecodeStatus::Complete;
        }

        if (count == 3U) {
            // 4th byte still has continuation bit set: MQTT v3.1.1 overflow.
            return DecodeStatus::Malformed;
        }
        multiplier *= 128U;
    }

    return DecodeStatus::Malformed;
}

bool MqttCodec::encodeConnect(const MqttConnectOpts& opts,
                              std::vector<std::uint8_t>& out) {
    out.clear();
    if (opts.clientId.empty()) {
        return false;
    }

    std::vector<std::uint8_t> body{};
    body.reserve(64U);

    // Variable header: Protocol Name "MQTT" + Level 4 + Flags + KeepAlive.
    if (!appendUtf8(body, "MQTT")) {
        return false;
    }
    body.push_back(0x04U);

    std::uint8_t connectFlags{0U};
    if (opts.cleanSession) {
        connectFlags = static_cast<std::uint8_t>(connectFlags | 0x02U);
    }
    const bool hasWill{!opts.willTopic.empty()};
    if (hasWill) {
        connectFlags = static_cast<std::uint8_t>(connectFlags | 0x04U);
        if (opts.willQos == MqttQos::AtLeastOnce) {
            connectFlags = static_cast<std::uint8_t>(connectFlags | 0x08U);
        }
        if (opts.willRetain) {
            connectFlags = static_cast<std::uint8_t>(connectFlags | 0x20U);
        }
    }
    const bool hasUser{!opts.username.empty()};
    const bool hasPass{!opts.password.empty()};
    if (hasPass && !hasUser) {
        return false;
    }
    if (hasUser) {
        connectFlags = static_cast<std::uint8_t>(connectFlags | 0x80U);
    }
    if (hasPass) {
        connectFlags = static_cast<std::uint8_t>(connectFlags | 0x40U);
    }

    body.push_back(connectFlags);
    appendU16Be(body, opts.keepAliveSec);

    if (!appendUtf8(body, opts.clientId)) {
        return false;
    }
    if (hasWill) {
        if (!appendUtf8(body, opts.willTopic) || !appendUtf8(body, opts.willPayload)) {
            return false;
        }
    }
    if (hasUser && !appendUtf8(body, opts.username)) {
        return false;
    }
    if (hasPass && !appendUtf8(body, opts.password)) {
        return false;
    }

    out.push_back(0x10U);
    if (!appendRemainingLen(out, body.size())) {
        out.clear();
        return false;
    }
    out.insert(out.end(), body.begin(), body.end());
    return true;
}

bool MqttCodec::decodeConnAck(const std::uint8_t* payload,
                              std::size_t len,
                              bool& sessionPresent,
                              std::uint8_t& returnCode) noexcept {
    if ((payload == nullptr) || (len != 2U)) {
        return false;
    }
    if ((payload[0U] & 0xFEU) != 0U) {
        return false;
    }
    sessionPresent = ((payload[0U] & 0x01U) != 0U);
    returnCode = payload[1U];
    return true;
}

bool MqttCodec::encodePublish(const MqttPublishPacket& pkt,
                              std::vector<std::uint8_t>& out) {
    out.clear();
    const auto validTopic{MqttTopic::create(pkt.topic)};
    if (!validTopic.has_value() || !validTopic->isPublishValid()) {
        return false;
    }
    if ((pkt.qos == MqttQos::AtLeastOnce) && (pkt.packetId == 0U)) {
        return false;
    }

    std::vector<std::uint8_t> body{};
    body.reserve(pkt.topic.size() + pkt.payload.size() + 4U);

    if (!appendUtf8(body, pkt.topic)) {
        return false;
    }
    if (pkt.qos == MqttQos::AtLeastOnce) {
        appendU16Be(body, pkt.packetId);
    }
    body.insert(body.end(), pkt.payload.begin(), pkt.payload.end());

    std::uint8_t firstByte{0x30U};
    if (pkt.dup) {
        firstByte = static_cast<std::uint8_t>(firstByte | 0x08U);
    }
    if (pkt.qos == MqttQos::AtLeastOnce) {
        firstByte = static_cast<std::uint8_t>(firstByte | 0x02U);
    }
    if (pkt.retain) {
        firstByte = static_cast<std::uint8_t>(firstByte | 0x01U);
    }

    out.push_back(firstByte);
    if (!appendRemainingLen(out, body.size())) {
        out.clear();
        return false;
    }
    out.insert(out.end(), body.begin(), body.end());
    return true;
}

bool MqttCodec::decodePublish(const MqttFixedHeader& hdr,
                              const std::uint8_t* body,
                              std::size_t bodyLen,
                              MqttPublishPacket& out) {
    if ((hdr.type != MqttPacketType::Publish) || (body == nullptr) || (bodyLen < 2U)) {
        return false;
    }

    const std::uint8_t rawQos{static_cast<std::uint8_t>((hdr.flags >> 1U) & 0x03U)};
    if (rawQos > 1U) {
        return false;
    }

    const std::size_t topicLen{
        (static_cast<std::size_t>(body[0U]) << 8U) |
        static_cast<std::size_t>(body[1U])};
    if ((topicLen == 0U) || (2U + topicLen > bodyLen)) {
        return false;
    }

    std::string topic{};
    topic.reserve(topicLen);
    for (std::size_t i{0U}; i < topicLen; ++i) {
        topic.push_back(static_cast<char>(body[2U + i]));
    }

    const auto validTopic{MqttTopic::create(topic)};
    if (!validTopic.has_value() || !validTopic->isPublishValid()) {
        return false;
    }

    std::size_t cursor{2U + topicLen};
    std::uint16_t packetId{0U};
    if (rawQos == 1U) {
        if (cursor + 2U > bodyLen) {
            return false;
        }
        packetId = static_cast<std::uint16_t>(
            (static_cast<std::uint16_t>(body[cursor]) << 8U) |
            static_cast<std::uint16_t>(body[cursor + 1U]));
        cursor += 2U;
    }

    out.topic = std::move(topic);
    out.qos = (rawQos == 1U) ? MqttQos::AtLeastOnce : MqttQos::AtMostOnce;
    out.retain = ((hdr.flags & 0x01U) != 0U);
    out.dup = ((hdr.flags & 0x08U) != 0U);
    out.packetId = packetId;
    out.payload.assign(body + cursor, body + bodyLen);
    return true;
}

void MqttCodec::encodePubAck(std::uint16_t packetId, std::vector<std::uint8_t>& out) {
    out.clear();
    out.reserve(4U);
    out.push_back(0x40U);
    out.push_back(0x02U);
    appendU16Be(out, packetId);
}

bool MqttCodec::decodePubAck(const std::uint8_t* body,
                             std::size_t bodyLen,
                             std::uint16_t& packetId) noexcept {
    if ((body == nullptr) || (bodyLen != 2U)) {
        return false;
    }
    packetId = static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(body[0U]) << 8U) |
        static_cast<std::uint16_t>(body[1U]));
    return true;
}

bool MqttCodec::encodeSubscribe(std::uint16_t packetId,
                                const MqttTopic& filter,
                                MqttQos qos,
                                std::vector<std::uint8_t>& out) {
    out.clear();
    if (packetId == 0U) {
        return false;
    }

    std::vector<std::uint8_t> body{};
    body.reserve(filter.view().size() + 5U);
    appendU16Be(body, packetId);
    if (!appendUtf8(body, filter.view())) {
        return false;
    }
    body.push_back(static_cast<std::uint8_t>(qos));

    out.push_back(0x82U);
    if (!appendRemainingLen(out, body.size())) {
        out.clear();
        return false;
    }
    out.insert(out.end(), body.begin(), body.end());
    return true;
}

bool MqttCodec::decodeSubAck(const std::uint8_t* body,
                             std::size_t bodyLen,
                             std::uint16_t& packetId,
                             std::uint8_t& grantedCode) noexcept {
    if ((body == nullptr) || (bodyLen < 3U)) {
        return false;
    }
    packetId = static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(body[0U]) << 8U) |
        static_cast<std::uint16_t>(body[1U]));
    grantedCode = body[2U];
    return true;
}

void MqttCodec::encodePingReq(std::vector<std::uint8_t>& out) {
    out.assign({0xC0U, 0x00U});
}

void MqttCodec::encodeDisconnect(std::vector<std::uint8_t>& out) {
    out.assign({0xE0U, 0x00U});
}

} // namespace tfm::sync
