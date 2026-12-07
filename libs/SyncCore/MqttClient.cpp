/// @file MqttClient.cpp
/// @brief Implementation of bounded MQTT v3.1.1 client with fragmented reassembly.
#include "MqttClient.h"

#include <cstddef>
#include <cstdint>

#include <array>
#include <optional>
#include <utility>
#include <vector>

namespace tfm::sync {

namespace {

constexpr std::size_t kReadChunkBytes{4096U};
constexpr std::size_t kHandshakeMaxReads{1024U};

} // namespace

MqttClient::MqttClient(ITransport& transport, MqttBrokerConfig config)
    : transport_{transport}, config_{std::move(config)} {}

void MqttClient::setMessageCallback(MessageCallback callback) {
    onMessage_ = std::move(callback);
}

bool MqttClient::writeAll(const std::vector<std::uint8_t>& data) noexcept {
    std::size_t offset{0U};
    while (offset < data.size()) {
        const std::size_t written{transport_.write(data.data() + offset, data.size() - offset)};
        if (written == 0U) {
            sessionOpen_ = false;
            return false;
        }
        offset += written;
    }
    return true;
}

std::uint16_t MqttClient::nextPacketId() noexcept {
    ++packetIdSeq_;
    if (packetIdSeq_ == 0U) {
        packetIdSeq_ = 1U;
    }
    return packetIdSeq_;
}

SyncError MqttClient::readPacket(MqttFixedHeader& outHdr,
                                 std::vector<std::uint8_t>& outBody,
                                 std::size_t maxReads) {
    std::array<std::uint8_t, kReadChunkBytes> scratch{};

    for (std::size_t step{0U}; step <= maxReads; ++step) {
        MqttFixedHeader hdr{};
        const DecodeStatus status{MqttCodec::decodeHeader(rxBuf_.data(), rxBuf_.size(), hdr)};
        if (status == DecodeStatus::Malformed) {
            disconnect();
            return SyncError::ProtocolError;
        }

        if (status == DecodeStatus::Complete) {
            if (static_cast<std::size_t>(hdr.remainingLen) > config_.maxPacketBytes) {
                disconnect();
                return SyncError::SizeExceeded;
            }
            const std::size_t totalBytes{hdr.headerBytes + static_cast<std::size_t>(hdr.remainingLen)};
            if (rxBuf_.size() >= totalBytes) {
                outHdr = hdr;
                outBody.assign(rxBuf_.begin() + static_cast<std::ptrdiff_t>(hdr.headerBytes),
                               rxBuf_.begin() + static_cast<std::ptrdiff_t>(totalBytes));
                rxBuf_.erase(rxBuf_.begin(), rxBuf_.begin() + static_cast<std::ptrdiff_t>(totalBytes));
                return SyncError::Ok;
            }
        }

        if (step == maxReads) {
            break;
        }

        if (!transport_.isConnected()) {
            sessionOpen_ = false;
            return SyncError::Disconnected;
        }

        const std::size_t got{transport_.read(scratch.data(), scratch.size(), config_.timeoutMs)};
        if (got == 0U) {
            return transport_.isConnected() ? SyncError::NotFound : SyncError::Disconnected;
        }

        if (rxBuf_.size() + got > config_.maxPacketBytes + 5U) {
            disconnect();
            return SyncError::SizeExceeded;
        }
        rxBuf_.insert(rxBuf_.end(), scratch.begin(), scratch.begin() + static_cast<std::ptrdiff_t>(got));
    }

    return SyncError::NotFound;
}

void MqttClient::handlePublish(const MqttFixedHeader& hdr, const std::vector<std::uint8_t>& body) {
    MqttPublishPacket pkt{};
    if (!MqttCodec::decodePublish(hdr, body.data(), body.size(), pkt)) {
        return;
    }

    if (pkt.qos == MqttQos::AtLeastOnce) {
        std::vector<std::uint8_t> ack{};
        MqttCodec::encodePubAck(pkt.packetId, ack);
        static_cast<void>(writeAll(ack));
    }

    if (onMessage_) {
        onMessage_(pkt);
    } else {
        inbox_.push_back(std::move(pkt));
    }
}

SyncError MqttClient::connect() {
    rxBuf_.clear();
    sessionOpen_ = false;

    if (!transport_.isConnected()) {
        if (!transport_.connect(config_.host, config_.port, config_.timeoutMs)) {
            return SyncError::Disconnected;
        }
    }

    std::vector<std::uint8_t> wire{};
    if (!MqttCodec::encodeConnect(config_.connectOpts, wire)) {
        return SyncError::InvalidArg;
    }
    if (!writeAll(wire)) {
        return SyncError::Disconnected;
    }

    MqttFixedHeader hdr{};
    std::vector<std::uint8_t> body{};
    const SyncError readErr{readPacket(hdr, body, kHandshakeMaxReads)};
    if (readErr != SyncError::Ok) {
        return (readErr == SyncError::NotFound) ? SyncError::Disconnected : readErr;
    }
    if (hdr.type != MqttPacketType::ConnAck) {
        disconnect();
        return SyncError::ProtocolError;
    }

    bool sessionPresent{false};
    std::uint8_t returnCode{0xFFU};
    if (!MqttCodec::decodeConnAck(body.data(), body.size(), sessionPresent, returnCode)) {
        disconnect();
        return SyncError::ProtocolError;
    }
    if (returnCode != 0x00U) {
        disconnect();
        return (returnCode == 0x04U || returnCode == 0x05U)
            ? SyncError::AuthError
            : SyncError::ProtocolError;
    }

    sessionOpen_ = true;
    return SyncError::Ok;
}

void MqttClient::disconnect() noexcept {
    if (sessionOpen_ && transport_.isConnected()) {
        std::vector<std::uint8_t> wire{};
        MqttCodec::encodeDisconnect(wire);
        static_cast<void>(writeAll(wire));
    }
    sessionOpen_ = false;
    transport_.disconnect();
    rxBuf_.clear();
}

SyncError MqttClient::subscribe(const MqttTopic& filter, MqttQos qos) {
    if (!isConnected()) {
        return SyncError::Disconnected;
    }

    const std::uint16_t pktId{nextPacketId()};
    std::vector<std::uint8_t> wire{};
    if (!MqttCodec::encodeSubscribe(pktId, filter, qos, wire)) {
        return SyncError::InvalidArg;
    }
    if (!writeAll(wire)) {
        return SyncError::Disconnected;
    }

    for (std::size_t attempts{0U}; attempts < 16U; ++attempts) {
        MqttFixedHeader hdr{};
        std::vector<std::uint8_t> body{};
        const SyncError err{readPacket(hdr, body, kHandshakeMaxReads)};
        if (err != SyncError::Ok) {
            return (err == SyncError::NotFound) ? SyncError::Disconnected : err;
        }
        if (hdr.type == MqttPacketType::Publish) {
            handlePublish(hdr, body);
            continue;
        }
        if (hdr.type != MqttPacketType::SubAck) {
            return SyncError::ProtocolError;
        }
        std::uint16_t ackId{0U};
        std::uint8_t granted{0x80U};
        if (!MqttCodec::decodeSubAck(body.data(), body.size(), ackId, granted)) {
            return SyncError::ProtocolError;
        }
        if ((ackId != pktId) || (granted == 0x80U)) {
            return SyncError::ProtocolError;
        }
        return SyncError::Ok;
    }

    return SyncError::ProtocolError;
}

SyncError MqttClient::publish(const MqttTopic& topic,
                              const std::vector<std::uint8_t>& payload,
                              MqttQos qos,
                              bool retain) {
    if (!isConnected()) {
        return SyncError::Disconnected;
    }
    if (!topic.isPublishValid()) {
        return SyncError::InvalidArg;
    }

    MqttPublishPacket pkt{};
    pkt.topic = topic.str();
    pkt.payload = payload;
    pkt.qos = qos;
    pkt.retain = retain;
    pkt.packetId = (qos == MqttQos::AtLeastOnce) ? nextPacketId() : 0U;

    std::vector<std::uint8_t> wire{};
    if (!MqttCodec::encodePublish(pkt, wire)) {
        return SyncError::InvalidArg;
    }
    if (!writeAll(wire)) {
        return SyncError::Disconnected;
    }

    if (qos == MqttQos::AtMostOnce) {
        return SyncError::Ok;
    }

    for (std::size_t attempts{0U}; attempts < 16U; ++attempts) {
        MqttFixedHeader hdr{};
        std::vector<std::uint8_t> body{};
        const SyncError err{readPacket(hdr, body, kHandshakeMaxReads)};
        if (err != SyncError::Ok) {
            return (err == SyncError::NotFound) ? SyncError::Disconnected : err;
        }
        if (hdr.type == MqttPacketType::Publish) {
            handlePublish(hdr, body);
            continue;
        }
        if (hdr.type != MqttPacketType::PubAck) {
            return SyncError::ProtocolError;
        }
        std::uint16_t ackId{0U};
        if (!MqttCodec::decodePubAck(body.data(), body.size(), ackId) || (ackId != pkt.packetId)) {
            return SyncError::ProtocolError;
        }
        return SyncError::Ok;
    }

    return SyncError::ProtocolError;
}

SyncError MqttClient::ping() {
    if (!isConnected()) {
        return SyncError::Disconnected;
    }

    std::vector<std::uint8_t> wire{};
    MqttCodec::encodePingReq(wire);
    if (!writeAll(wire)) {
        return SyncError::Disconnected;
    }

    MqttFixedHeader hdr{};
    std::vector<std::uint8_t> body{};
    const SyncError err{readPacket(hdr, body, kHandshakeMaxReads)};
    if (err != SyncError::Ok) {
        return (err == SyncError::NotFound) ? SyncError::Disconnected : err;
    }
    return (hdr.type == MqttPacketType::PingResp) ? SyncError::Ok : SyncError::ProtocolError;
}

SyncError MqttClient::poll(std::size_t maxSteps) {
    if (!isConnected()) {
        return SyncError::Disconnected;
    }

    for (std::size_t i{0U}; i < maxSteps; ++i) {
        MqttFixedHeader hdr{};
        std::vector<std::uint8_t> body{};
        const SyncError err{readPacket(hdr, body, maxSteps)};
        if (err == SyncError::NotFound) {
            return SyncError::Ok;
        }
        if (err != SyncError::Ok) {
            return err;
        }
        if (hdr.type == MqttPacketType::Publish) {
            handlePublish(hdr, body);
        }
    }
    return SyncError::Ok;
}

std::optional<MqttPublishPacket> MqttClient::popMessage() {
    if (inbox_.empty()) {
        return std::nullopt;
    }
    MqttPublishPacket pkt{std::move(inbox_.front())};
    inbox_.pop_front();
    return pkt;
}

} // namespace tfm::sync
