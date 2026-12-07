/// @file MqttCodec.h
/// @brief Zero-dependency MQTT v3.1.1 wire codec with zero-heap noexcept header decode.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "SyncValueObjects.h"

namespace tfm::sync {

/// @enum MqttPacketType
/// @brief MQTT v3.1.1 control packet types (high nibble of fixed header byte 0).
enum class MqttPacketType : std::uint8_t {
    Reserved = 0U,
    Connect = 1U,
    ConnAck = 2U,
    Publish = 3U,
    PubAck = 4U,
    Subscribe = 8U,
    SubAck = 9U,
    Unsubscribe = 10U,
    UnsubAck = 11U,
    PingReq = 12U,
    PingResp = 13U,
    Disconnect = 14U
};

/// @enum MqttQos
/// @brief Supported MQTT v3.1.1 Quality of Service levels.
enum class MqttQos : std::uint8_t {
    AtMostOnce = 0U,
    AtLeastOnce = 1U
};

/// @enum DecodeStatus
/// @brief Result of zero-heap header or frame decoding.
enum class DecodeStatus : std::uint8_t {
    Complete = 0U,   ///< Valid complete header decoded.
    Incomplete,      ///< More bytes required before header is complete.
    Malformed        ///< Protocol violation or overflow detected.
};

/// @struct MqttFixedHeader
/// @brief Decoded MQTT v3.1.1 fixed header (2 to 5 bytes on the wire).
struct MqttFixedHeader final {
    MqttPacketType type{MqttPacketType::Reserved};
    std::uint8_t flags{0U};
    std::uint32_t remainingLen{0U};
    std::size_t headerBytes{0U};
};

/// @struct MqttConnectOpts
/// @brief Parameters for encoding an MQTT v3.1.1 CONNECT packet.
struct MqttConnectOpts final {
    std::string clientId{};
    std::uint16_t keepAliveSec{60U};
    bool cleanSession{true};
    std::string username{};
    std::string password{};
    std::string willTopic{};
    std::string willPayload{};
    MqttQos willQos{MqttQos::AtLeastOnce};
    bool willRetain{true};
};

/// @struct MqttPublishPacket
/// @brief Decoded or outbound MQTT v3.1.1 PUBLISH packet.
struct MqttPublishPacket final {
    std::string topic{};
    std::vector<std::uint8_t> payload{};
    MqttQos qos{MqttQos::AtMostOnce};
    bool retain{false};
    bool dup{false};
    std::uint16_t packetId{0U};
};

/// @class MqttCodec
/// @brief Pure C++17 MQTT v3.1.1 wire encoder and decoder.
class MqttCodec final {
public:
    static constexpr std::uint32_t kMaxRemainingLen{268435455U};

    /// @brief Decode an MQTT v3.1.1 fixed header without any heap allocation.
    /// @param[in] data Pointer to raw inbound bytes.
    /// @param[in] len Number of available bytes in data.
    /// @param[out] out Populated on DecodeStatus::Complete.
    /// @return DecodeStatus::Complete, Incomplete, or Malformed.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations (CERT ERR55-CPP).
    [[nodiscard]] static DecodeStatus decodeHeader(const std::uint8_t* data,
                                                   std::size_t len,
                                                   MqttFixedHeader& out) noexcept;

    /// @brief Encode an MQTT v3.1.1 CONNECT packet.
    /// @param[in] opts Connection options.
    /// @param[out] out Wire packet bytes.
    /// @return True if encoded cleanly; false on invalid options.
    [[nodiscard]] static bool encodeConnect(const MqttConnectOpts& opts,
                                            std::vector<std::uint8_t>& out);

    /// @brief Decode a CONNACK payload (2 bytes).
    /// @param[in] payload Variable header bytes.
    /// @param[in] len Payload length.
    /// @param[out] sessionPresent True if broker resumed a session.
    /// @param[out] returnCode Broker return code (0x00 == accepted).
    /// @return True if valid 2-byte CONNACK; false otherwise.
    [[nodiscard]] static bool decodeConnAck(const std::uint8_t* payload,
                                            std::size_t len,
                                            bool& sessionPresent,
                                            std::uint8_t& returnCode) noexcept;

    /// @brief Encode an MQTT v3.1.1 PUBLISH packet (QoS 0 or QoS 1).
    /// @param[in] pkt Publish packet fields.
    /// @param[out] out Wire packet bytes.
    /// @return True if encoded cleanly; false on invalid topic/QoS/size.
    [[nodiscard]] static bool encodePublish(const MqttPublishPacket& pkt,
                                            std::vector<std::uint8_t>& out);

    /// @brief Decode a PUBLISH packet body (after fixed header).
    /// @param[in] hdr Fixed header already decoded.
    /// @param[in] body Pointer to remaining bytes of length hdr.remainingLen.
    /// @param[in] bodyLen Length of body buffer.
    /// @param[out] out Decoded MqttPublishPacket.
    /// @return True if valid; false if truncated or malformed.
    [[nodiscard]] static bool decodePublish(const MqttFixedHeader& hdr,
                                            const std::uint8_t* body,
                                            std::size_t bodyLen,
                                            MqttPublishPacket& out);

    /// @brief Encode a PUBACK packet for a QoS 1 packet identifier.
    /// @param[in] packetId Packet identifier to acknowledge.
    /// @param[out] out Wire packet bytes.
    static void encodePubAck(std::uint16_t packetId, std::vector<std::uint8_t>& out);

    /// @brief Decode a PUBACK body (2 bytes).
    /// @param[in] body Pointer to remaining bytes.
    /// @param[in] bodyLen Length of body buffer.
    /// @param[out] packetId Extracted packet identifier.
    /// @return True if valid 2-byte PUBACK; false otherwise.
    [[nodiscard]] static bool decodePubAck(const std::uint8_t* body,
                                           std::size_t bodyLen,
                                           std::uint16_t& packetId) noexcept;

    /// @brief Encode a SUBSCRIBE packet for a single topic filter.
    /// @param[in] packetId Non-zero packet identifier.
    /// @param[in] filter Validated topic filter.
    /// @param[in] qos Requested QoS.
    /// @param[out] out Wire packet bytes.
    /// @return True on success.
    [[nodiscard]] static bool encodeSubscribe(std::uint16_t packetId,
                                              const MqttTopic& filter,
                                              MqttQos qos,
                                              std::vector<std::uint8_t>& out);

    /// @brief Decode a SUBACK body (packetId + granted QoS bytes).
    /// @param[in] body Pointer to remaining bytes.
    /// @param[in] bodyLen Length of body buffer.
    /// @param[out] packetId Extracted packet identifier.
    /// @param[out] grantedCode First granted QoS byte (0x80 = failure).
    /// @return True if valid; false otherwise.
    [[nodiscard]] static bool decodeSubAck(const std::uint8_t* body,
                                           std::size_t bodyLen,
                                           std::uint16_t& packetId,
                                           std::uint8_t& grantedCode) noexcept;

    /// @brief Encode a 2-byte PINGREQ packet.
    /// @param[out] out Wire packet bytes.
    static void encodePingReq(std::vector<std::uint8_t>& out);

    /// @brief Encode a 2-byte DISCONNECT packet.
    /// @param[out] out Wire packet bytes.
    static void encodeDisconnect(std::vector<std::uint8_t>& out);
};

} // namespace tfm::sync
