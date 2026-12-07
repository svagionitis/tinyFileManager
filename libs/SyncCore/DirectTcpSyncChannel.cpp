/// @file DirectTcpSyncChannel.cpp
/// @brief Implementation of brokerless DirectTcpSyncChannel over PeerFrameCodec.
#include "DirectTcpSyncChannel.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "SyncStateDb.h"

namespace tfm::sync {

namespace {

constexpr std::size_t kReadScratchBytes{4096U};
constexpr std::size_t kMaxFrameReads{4096U};

[[nodiscard]] std::vector<std::uint8_t> toBytes(std::string_view text) {
    std::vector<std::uint8_t> out{};
    out.reserve(text.size());
    for (const char ch : text) {
        out.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return out;
}

} // namespace

DirectTcpSyncChannel::DirectTcpSyncChannel(ITransport& transport, DirectTcpConfig config)
    : transport_{transport}, config_{std::move(config)} {}

bool DirectTcpSyncChannel::sendFrame(PeerOpcode opcode,
                                     std::uint8_t flags,
                                     const std::vector<std::uint8_t>& payload) {
    std::vector<std::uint8_t> wire{};
    if (!PeerFrameCodec::encodeFrame(opcode, flags, payload, wire)) {
        return false;
    }

    std::size_t offset{0U};
    while (offset < wire.size()) {
        const std::size_t written{transport_.write(wire.data() + offset, wire.size() - offset)};
        if (written == 0U) {
            handshakeDone_ = false;
            return false;
        }
        offset += written;
    }
    return true;
}

SyncError DirectTcpSyncChannel::recvFrame(PeerFrameHeader& outHdr,
                                          std::vector<std::uint8_t>& outPayload) {
    std::array<std::uint8_t, kReadScratchBytes> scratch{};

    for (std::size_t step{0U}; step <= kMaxFrameReads; ++step) {
        PeerFrameHeader hdr{};
        const DecodeStatus st{PeerFrameCodec::decodeHeader(rxBuf_.data(), rxBuf_.size(), hdr)};
        if (st == DecodeStatus::Malformed) {
            disconnect();
            return SyncError::ProtocolError;
        }

        if (st == DecodeStatus::Complete) {
            const std::size_t total{
                PeerFrameCodec::kHeaderSize + static_cast<std::size_t>(hdr.payloadLen)};
            if (rxBuf_.size() >= total) {
                outPayload.assign(
                    rxBuf_.begin() + static_cast<std::ptrdiff_t>(PeerFrameCodec::kHeaderSize),
                    rxBuf_.begin() + static_cast<std::ptrdiff_t>(total));
                rxBuf_.erase(rxBuf_.begin(), rxBuf_.begin() + static_cast<std::ptrdiff_t>(total));

                const std::uint32_t actualCrc{
                    outPayload.empty()
                        ? 0U
                        : PeerFrameCodec::computeCrc32(outPayload.data(), outPayload.size())};
                if (actualCrc != hdr.payloadCrc32) {
                    disconnect();
                    return SyncError::ProtocolError;
                }
                outHdr = hdr;
                return SyncError::Ok;
            }
        }

        if (step == kMaxFrameReads) {
            break;
        }
        if (!transport_.isConnected()) {
            handshakeDone_ = false;
            return SyncError::Disconnected;
        }
        const std::size_t got{transport_.read(scratch.data(), scratch.size(), config_.timeoutMs)};
        if (got == 0U) {
            return SyncError::Disconnected;
        }
        if (rxBuf_.size() + got >
            PeerFrameCodec::kHeaderSize + static_cast<std::size_t>(PeerFrameCodec::kMaxPayloadBytes)) {
            disconnect();
            return SyncError::SizeExceeded;
        }
        rxBuf_.insert(rxBuf_.end(), scratch.begin(), scratch.begin() + static_cast<std::ptrdiff_t>(got));
    }

    return SyncError::Disconnected;
}

SyncError DirectTcpSyncChannel::connect() {
    rxBuf_.clear();
    handshakeDone_ = false;

    if (!transport_.isConnected()) {
        if (!transport_.connect(config_.host, config_.port, config_.timeoutMs)) {
            return SyncError::Disconnected;
        }
    }

    const std::string hello{config_.localNodeId.str() + "\t" + config_.libraryId.str()};
    if (!sendFrame(PeerOpcode::Hello, PeerFrameCodec::kFlagFinal, toBytes(hello))) {
        return SyncError::Disconnected;
    }

    PeerFrameHeader hdr{};
    std::vector<std::uint8_t> body{};
    const SyncError err{recvFrame(hdr, body)};
    if (err != SyncError::Ok) {
        return err;
    }
    if (hdr.opcode != PeerOpcode::Ack) {
        disconnect();
        return SyncError::ProtocolError;
    }

    handshakeDone_ = true;
    return SyncError::Ok;
}

void DirectTcpSyncChannel::disconnect() noexcept {
    handshakeDone_ = false;
    transport_.disconnect();
    rxBuf_.clear();
}

SyncError DirectTcpSyncChannel::fetchManifest(std::vector<SyncEntry>& outEntries) {
    outEntries.clear();
    if (!isConnected()) {
        return SyncError::Disconnected;
    }

    if (!sendFrame(PeerOpcode::ManifestReq, PeerFrameCodec::kFlagFinal, {})) {
        return SyncError::Disconnected;
    }

    PeerFrameHeader hdr{};
    std::vector<std::uint8_t> body{};
    const SyncError err{recvFrame(hdr, body)};
    if (err != SyncError::Ok) {
        return err;
    }
    if (hdr.opcode != PeerOpcode::ManifestResp) {
        return SyncError::ProtocolError;
    }
    return SyncStateDb::parse(body, outEntries);
}

SyncError DirectTcpSyncChannel::publishManifest(const std::vector<SyncEntry>& entries) {
    if (!isConnected()) {
        return SyncError::Disconnected;
    }

    const std::vector<std::uint8_t> payload{SyncStateDb::serialize(entries)};
    if (!sendFrame(PeerOpcode::ManifestResp, PeerFrameCodec::kFlagFinal, payload)) {
        return SyncError::Disconnected;
    }

    PeerFrameHeader hdr{};
    std::vector<std::uint8_t> body{};
    const SyncError err{recvFrame(hdr, body)};
    if (err != SyncError::Ok) {
        return err;
    }
    return (hdr.opcode == PeerOpcode::Ack) ? SyncError::Ok : SyncError::ProtocolError;
}

SyncError DirectTcpSyncChannel::pullFile(const tfm::file::RelativePath& relPath,
                                         std::vector<std::uint8_t>& outBytes) {
    outBytes.clear();
    if (!isConnected()) {
        return SyncError::Disconnected;
    }

    if (!sendFrame(PeerOpcode::FileGet, PeerFrameCodec::kFlagFinal, toBytes(relPath.view()))) {
        return SyncError::Disconnected;
    }

    for (;;) {
        PeerFrameHeader hdr{};
        std::vector<std::uint8_t> chunk{};
        const SyncError err{recvFrame(hdr, chunk)};
        if (err != SyncError::Ok) {
            return err;
        }
        if (hdr.opcode == PeerOpcode::Err) {
            return SyncError::NotFound;
        }
        if (hdr.opcode != PeerOpcode::FileChunk) {
            return SyncError::ProtocolError;
        }
        outBytes.insert(outBytes.end(), chunk.begin(), chunk.end());
        if ((hdr.flags & PeerFrameCodec::kFlagFinal) != 0U) {
            return SyncError::Ok;
        }
    }
}

SyncError DirectTcpSyncChannel::pushFile(const tfm::file::RelativePath& relPath,
                                         const tfm::file::ContentHash& /*hash*/,
                                         const std::vector<std::uint8_t>& data) {
    if (!isConnected()) {
        return SyncError::Disconnected;
    }

    const std::size_t chunkLimit{
        std::max<std::size_t>(1U, std::min<std::size_t>(config_.chunkSizeBytes, 65536U))};
    std::size_t offset{0U};

    do {
        const std::size_t sliceLen{std::min<std::size_t>(chunkLimit, data.size() - offset)};
        const bool isFinal{(offset + sliceLen) >= data.size()};

        std::vector<std::uint8_t> payload{};
        if (offset == 0U) {
            payload = toBytes(relPath.str() + "\n");
        }
        payload.insert(payload.end(),
                       data.begin() + static_cast<std::ptrdiff_t>(offset),
                       data.begin() + static_cast<std::ptrdiff_t>(offset + sliceLen));

        const std::uint8_t flags{isFinal ? PeerFrameCodec::kFlagFinal : std::uint8_t{0U}};
        if (!sendFrame(PeerOpcode::FileChunk, flags, payload)) {
            return SyncError::Disconnected;
        }
        offset += sliceLen;
    } while (offset < data.size());

    PeerFrameHeader hdr{};
    std::vector<std::uint8_t> ackBody{};
    const SyncError err{recvFrame(hdr, ackBody)};
    if (err != SyncError::Ok) {
        return err;
    }
    return (hdr.opcode == PeerOpcode::Ack) ? SyncError::Ok : SyncError::ProtocolError;
}

SyncError DirectTcpSyncChannel::moveRemote(const tfm::file::RelativePath& fromPath,
                                           const tfm::file::RelativePath& toPath) {
    if (!isConnected()) {
        return SyncError::Disconnected;
    }

    const std::string body{fromPath.str() + "\t" + toPath.str()};
    if (!sendFrame(PeerOpcode::FileMove, PeerFrameCodec::kFlagFinal, toBytes(body))) {
        return SyncError::Disconnected;
    }

    PeerFrameHeader hdr{};
    std::vector<std::uint8_t> ackBody{};
    const SyncError err{recvFrame(hdr, ackBody)};
    if (err != SyncError::Ok) {
        return err;
    }
    return (hdr.opcode == PeerOpcode::Ack) ? SyncError::Ok : SyncError::ProtocolError;
}

SyncError DirectTcpSyncChannel::deleteRemote(const tfm::file::RelativePath& relPath) {
    if (!isConnected()) {
        return SyncError::Disconnected;
    }

    if (!sendFrame(PeerOpcode::FileDelete, PeerFrameCodec::kFlagFinal, toBytes(relPath.view()))) {
        return SyncError::Disconnected;
    }

    PeerFrameHeader hdr{};
    std::vector<std::uint8_t> ackBody{};
    const SyncError err{recvFrame(hdr, ackBody)};
    if (err != SyncError::Ok) {
        return err;
    }
    return (hdr.opcode == PeerOpcode::Ack) ? SyncError::Ok : SyncError::ProtocolError;
}

} // namespace tfm::sync
