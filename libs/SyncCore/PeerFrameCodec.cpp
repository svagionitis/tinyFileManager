/// @file PeerFrameCodec.cpp
/// @brief Implementation of zero-heap 16-byte PeerFrameCodec with CRC32.
#include "PeerFrameCodec.h"

#include <cstddef>
#include <cstdint>

#include <vector>

namespace tfm::sync {

namespace {

[[nodiscard]] std::uint32_t readU32Be(const std::uint8_t* ptr) noexcept {
    return (static_cast<std::uint32_t>(ptr[0U]) << 24U) |
           (static_cast<std::uint32_t>(ptr[1U]) << 16U) |
           (static_cast<std::uint32_t>(ptr[2U]) << 8U) |
           static_cast<std::uint32_t>(ptr[3U]);
}

void appendU32Be(std::vector<std::uint8_t>& dst, std::uint32_t val) {
    dst.push_back(static_cast<std::uint8_t>((val >> 24U) & 0xFFU));
    dst.push_back(static_cast<std::uint8_t>((val >> 16U) & 0xFFU));
    dst.push_back(static_cast<std::uint8_t>((val >> 8U) & 0xFFU));
    dst.push_back(static_cast<std::uint8_t>(val & 0xFFU));
}

[[nodiscard]] bool isValidOpcode(std::uint8_t raw) noexcept {
    return (raw >= 0x01U) && (raw <= 0x0BU);
}

} // namespace

std::uint32_t PeerFrameCodec::computeCrc32(const std::uint8_t* data,
                                           std::size_t len) noexcept {
    std::uint32_t crc{0xFFFFFFFFU};
    if (data == nullptr) {
        return 0U;
    }

    for (std::size_t i{0U}; i < len; ++i) {
        crc ^= static_cast<std::uint32_t>(data[i]);
        for (std::uint8_t bit{0U}; bit < 8U; ++bit) {
            const std::uint32_t mask{
                (crc & 1U) != 0U ? 0xEDB88320U : 0U};
            crc = (crc >> 1U) ^ mask;
        }
    }
    return ~crc;
}

DecodeStatus PeerFrameCodec::decodeHeader(const std::uint8_t* data,
                                          std::size_t len,
                                          PeerFrameHeader& out) noexcept {
    if ((data == nullptr) || (len < kHeaderSize)) {
        return DecodeStatus::Incomplete;
    }

    if ((data[0U] != static_cast<std::uint8_t>('T')) ||
        (data[1U] != static_cast<std::uint8_t>('F')) ||
        (data[2U] != static_cast<std::uint8_t>('M')) ||
        (data[3U] != static_cast<std::uint8_t>('S'))) {
        return DecodeStatus::Malformed;
    }

    const std::uint8_t version{data[4U]};
    const std::uint8_t rawOpcode{data[5U]};
    const std::uint8_t flags{data[6U]};
    const std::uint8_t reserved{data[7U]};

    if ((version != kProtocolVersion) || !isValidOpcode(rawOpcode) || (reserved != 0U)) {
        return DecodeStatus::Malformed;
    }

    const std::uint32_t payloadLen{readU32Be(data + 8U)};
    if (payloadLen > kMaxPayloadBytes) {
        return DecodeStatus::Malformed;
    }

    out.version = version;
    out.opcode = static_cast<PeerOpcode>(rawOpcode);
    out.flags = flags;
    out.payloadLen = payloadLen;
    out.payloadCrc32 = readU32Be(data + 12U);
    return DecodeStatus::Complete;
}

bool PeerFrameCodec::encodeFrame(PeerOpcode opcode,
                                 std::uint8_t flags,
                                 const std::vector<std::uint8_t>& payload,
                                 std::vector<std::uint8_t>& out) {
    out.clear();
    if (payload.size() > static_cast<std::size_t>(kMaxPayloadBytes)) {
        return false;
    }

    const std::uint32_t crc{
        payload.empty() ? 0U : computeCrc32(payload.data(), payload.size())};

    out.reserve(kHeaderSize + payload.size());
    out.push_back(static_cast<std::uint8_t>('T'));
    out.push_back(static_cast<std::uint8_t>('F'));
    out.push_back(static_cast<std::uint8_t>('M'));
    out.push_back(static_cast<std::uint8_t>('S'));
    out.push_back(kProtocolVersion);
    out.push_back(static_cast<std::uint8_t>(opcode));
    out.push_back(flags);
    out.push_back(0U);
    appendU32Be(out, static_cast<std::uint32_t>(payload.size()));
    appendU32Be(out, crc);
    out.insert(out.end(), payload.begin(), payload.end());
    return true;
}

} // namespace tfm::sync
