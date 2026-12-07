/// @file PeerFrameCodec.h
/// @brief Zero-heap 16-byte binary frame codec for DirectTcpSyncChannel.
#pragma once

#include <cstddef>
#include <cstdint>

#include <vector>

#include "MqttCodec.h"

namespace tfm::sync {

/// @enum PeerOpcode
/// @brief Wire opcodes for brokerless DirectTcpSyncChannel frames.
enum class PeerOpcode : std::uint8_t {
    Hello = 0x01U,
    ManifestReq = 0x02U,
    ManifestResp = 0x03U,
    FileGet = 0x04U,
    FileChunk = 0x05U,
    FileMove = 0x06U,
    FileDelete = 0x07U,
    Ack = 0x08U,
    Err = 0x09U,
    Ping = 0x0AU,
    Pong = 0x0BU
};

/// @struct PeerFrameHeader
/// @brief Decoded 16-byte big-endian PeerFrameCodec header.
struct PeerFrameHeader final {
    std::uint8_t version{1U};
    PeerOpcode opcode{PeerOpcode::Hello};
    std::uint8_t flags{0U};
    std::uint32_t payloadLen{0U};
    std::uint32_t payloadCrc32{0U};
};

/// @class PeerFrameCodec
/// @brief Encoder/decoder for 16-byte "TFMS" peer sync frames with CRC32 integrity.
class PeerFrameCodec final {
public:
    static constexpr std::size_t kHeaderSize{16U};
    static constexpr std::uint8_t kProtocolVersion{1U};
    static constexpr std::uint32_t kMaxPayloadBytes{4U * 1024U * 1024U};
    static constexpr std::uint8_t kFlagFinal{0x01U};

    /// @brief Compute standard IEEE 802.3 CRC32 without heap allocations.
    /// @param[in] data Input byte buffer (may be nullptr if len == 0).
    /// @param[in] len Byte count.
    /// @return 32-bit CRC32 checksum.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static std::uint32_t computeCrc32(const std::uint8_t* data,
                                                    std::size_t len) noexcept;

    /// @brief Decode and validate a 16-byte frame header without heap allocation.
    /// @param[in] data Pointer to raw inbound bytes.
    /// @param[in] len Number of bytes available.
    /// @param[out] out Populated on DecodeStatus::Complete.
    /// @return DecodeStatus::Complete, Incomplete, or Malformed.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations (CERT ERR55-CPP).
    [[nodiscard]] static DecodeStatus decodeHeader(const std::uint8_t* data,
                                                   std::size_t len,
                                                   PeerFrameHeader& out) noexcept;

    /// @brief Encode a complete peer frame (16-byte header + payload).
    /// @param[in] opcode Frame opcode.
    /// @param[in] flags Frame bit flags (e.g. kFlagFinal).
    /// @param[in] payload Raw payload bytes (must be <= kMaxPayloadBytes).
    /// @param[out] out Cleared and populated with wire bytes.
    /// @return True on success; false if payload exceeds kMaxPayloadBytes.
    [[nodiscard]] static bool encodeFrame(PeerOpcode opcode,
                                          std::uint8_t flags,
                                          const std::vector<std::uint8_t>& payload,
                                          std::vector<std::uint8_t>& out);
};

} // namespace tfm::sync
