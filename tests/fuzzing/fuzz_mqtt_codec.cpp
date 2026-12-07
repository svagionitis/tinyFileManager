/// @file fuzz_mqtt_codec.cpp
/// @brief libFuzzer harness for SyncCore MqttCodec wire decoders.
#include <cstddef>
#include <cstdint>

#include "MqttCodec.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if ((data == nullptr) || (size == 0U)) {
        return 0;
    }

    tfm::sync::MqttFixedHeader hdr{};
    const tfm::sync::DecodeStatus st{tfm::sync::MqttCodec::decodeHeader(data, size, hdr)};
    if ((st == tfm::sync::DecodeStatus::Complete) &&
        (hdr.headerBytes <= size)) {
        const std::uint8_t* body{data + hdr.headerBytes};
        const std::size_t bodyLen{size - hdr.headerBytes};

        tfm::sync::MqttPublishPacket pub{};
        static_cast<void>(tfm::sync::MqttCodec::decodePublish(hdr, body, bodyLen, pub));

        bool sess{false};
        std::uint8_t rc{0U};
        static_cast<void>(tfm::sync::MqttCodec::decodeConnAck(body, bodyLen, sess, rc));

        std::uint16_t pktId{0U};
        static_cast<void>(tfm::sync::MqttCodec::decodePubAck(body, bodyLen, pktId));

        std::uint8_t granted{0U};
        static_cast<void>(tfm::sync::MqttCodec::decodeSubAck(body, bodyLen, pktId, granted));
    }

    return 0;
}
