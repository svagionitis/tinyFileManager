/// @file TestPeerAndHttpChannels.cpp
/// @brief Zero-heap, CRC32, fragmented P2P TCP, and HTTP/WebDAV sync channel tests.
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "ContentHasher.h"
#include "DirectTcpSyncChannel.h"
#include "HttpSyncChannel.h"
#include "ITransport.h"
#include "MockTransport.h"
#include "PeerFrameCodec.h"
#include "SyncStateDb.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::file::ContentHash;
using tfm::file::ContentHasher;
using tfm::file::FileSize;
using tfm::file::FileTimestamp;
using tfm::file::RelativePath;
using tfm::sync::DecodeStatus;
using tfm::sync::DirectTcpConfig;
using tfm::sync::DirectTcpSyncChannel;
using tfm::sync::HttpChannelConfig;
using tfm::sync::HttpSyncChannel;
using tfm::sync::ITransport;
using tfm::sync::PeerFrameCodec;
using tfm::sync::PeerFrameHeader;
using tfm::sync::PeerOpcode;
using tfm::sync::SyncChannelKind;
using tfm::sync::SyncEntry;
using tfm::sync::SyncError;
using tfm::sync::SyncRevision;
using tfm::sync::SyncStateDb;
using tfm::test::ZeroHeapGuard;

class MockWireTransport final : public ITransport {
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

    void feedText(std::string_view text) {
        std::vector<std::uint8_t> bytes{};
        bytes.reserve(text.size());
        for (const char ch : text) {
            bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
        }
        inner.feedRx(bytes);
    }
};

TEST(TestPeerAndHttpChannels, PeerFrameCodecDecodeHeaderIsZeroHeapAndValidatesBounds) {
    std::vector<std::uint8_t> frame{};
    const std::vector<std::uint8_t> payload{'t', 'f', 'm'};
    ASSERT_TRUE(PeerFrameCodec::encodeFrame(
        PeerOpcode::FileChunk, PeerFrameCodec::kFlagFinal, payload, frame));

    std::vector<std::uint8_t> badMagic{frame};
    badMagic[0U] = static_cast<std::uint8_t>('X');

    std::vector<std::uint8_t> badVer{frame};
    badVer[4U] = 9U;

    std::vector<std::uint8_t> badLen{frame};
    badLen[8U] = 0x10U; // > 4 MiB

    PeerFrameHeader hdr{};
    {
        ZeroHeapGuard guard{};

        EXPECT_EQ(PeerFrameCodec::decodeHeader(frame.data(), frame.size(), hdr),
                  DecodeStatus::Complete);
        EXPECT_EQ(hdr.opcode, PeerOpcode::FileChunk);
        EXPECT_EQ(hdr.payloadLen, 3U);
        EXPECT_EQ(hdr.payloadCrc32, PeerFrameCodec::computeCrc32(payload.data(), payload.size()));

        EXPECT_EQ(PeerFrameCodec::decodeHeader(frame.data(), 10U, hdr), DecodeStatus::Incomplete);
        EXPECT_EQ(PeerFrameCodec::decodeHeader(badMagic.data(), badMagic.size(), hdr),
                  DecodeStatus::Malformed);
        EXPECT_EQ(PeerFrameCodec::decodeHeader(badVer.data(), badVer.size(), hdr),
                  DecodeStatus::Malformed);
        EXPECT_EQ(PeerFrameCodec::decodeHeader(badLen.data(), badLen.size(), hdr),
                  DecodeStatus::Malformed);

        EXPECT_EQ(guard.allocCount(), 0U);
    }
}

TEST(TestPeerAndHttpChannels, DirectTcpHandlesFragmentedExchangeAndCrcCorruption) {
    MockWireTransport transport{};
    transport.inner.setMaxReadChunk(3U);

    // Stage: Ack (connect), ManifestResp, FileChunk (2 chunks), Ack (move), Ack (delete).
    std::vector<std::uint8_t> fAck{};
    ASSERT_TRUE(PeerFrameCodec::encodeFrame(PeerOpcode::Ack, PeerFrameCodec::kFlagFinal, {}, fAck));

    const std::vector<std::uint8_t> manifestBytes{SyncStateDb::serialize({})};
    std::vector<std::uint8_t> fManifest{};
    ASSERT_TRUE(PeerFrameCodec::encodeFrame(
        PeerOpcode::ManifestResp, PeerFrameCodec::kFlagFinal, manifestBytes, fManifest));

    std::vector<std::uint8_t> fChunk1{};
    std::vector<std::uint8_t> fChunk2{};
    ASSERT_TRUE(PeerFrameCodec::encodeFrame(PeerOpcode::FileChunk, 0U, {'A', 'B'}, fChunk1));
    ASSERT_TRUE(PeerFrameCodec::encodeFrame(
        PeerOpcode::FileChunk, PeerFrameCodec::kFlagFinal, {'C', 'D'}, fChunk2));

    transport.inner.feedRx(fAck);
    transport.inner.feedRx(fManifest);
    transport.inner.feedRx(fChunk1);
    transport.inner.feedRx(fChunk2);
    transport.inner.feedRx(fAck);
    transport.inner.feedRx(fAck);

    DirectTcpSyncChannel ch{transport, DirectTcpConfig{}};
    EXPECT_EQ(ch.channelKind(), SyncChannelKind::DirectTcp);
    EXPECT_EQ(ch.connect(), SyncError::Ok);

    std::vector<SyncEntry> remote{};
    EXPECT_EQ(ch.fetchManifest(remote), SyncError::Ok);
    EXPECT_TRUE(remote.empty());

    std::vector<std::uint8_t> fileBytes{};
    const auto rel{RelativePath::create("doc.txt").value()};
    EXPECT_EQ(ch.pullFile(rel, fileBytes), SyncError::Ok);
    EXPECT_EQ(fileBytes, (std::vector<std::uint8_t>{'A', 'B', 'C', 'D'}));

    const auto moved{RelativePath::create("doc2.txt").value()};
    EXPECT_EQ(ch.moveRemote(rel, moved), SyncError::Ok);
    EXPECT_EQ(ch.deleteRemote(moved), SyncError::Ok);

    // Inject CRC32 corruption on next frame -> must reject and disconnect.
    std::vector<std::uint8_t> badChunk{fChunk2};
    badChunk.back() ^= 0xFFU;
    transport.inner.feedRx(badChunk);
    EXPECT_EQ(ch.pullFile(rel, fileBytes), SyncError::ProtocolError);
    EXPECT_FALSE(ch.isConnected());
}

TEST(TestPeerAndHttpChannels, HttpSyncChannelHandlesCrudAuthAndHeaderLimits) {
    MockWireTransport transport{};
    HttpChannelConfig cfg{};
    cfg.basePath = "/library";
    cfg.authHeader = "Bearer test-token";
    cfg.maxHeaderBytes = 256U;

    HttpSyncChannel ch{transport, cfg};
    EXPECT_EQ(ch.channelKind(), SyncChannelKind::HttpRest);
    EXPECT_EQ(ch.connect(), SyncError::Ok);

    // 404 on manifest -> empty manifest (SyncError::Ok)
    transport.feedText("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n");
    std::vector<SyncEntry> entries{};
    EXPECT_EQ(ch.fetchManifest(entries), SyncError::Ok);
    EXPECT_TRUE(entries.empty());

    // PUT file -> 201 Created
    transport.feedText("HTTP/1.1 201 Created\r\nContent-Length: 0\r\n\r\n");
    const std::vector<std::uint8_t> payload{'h', 'e', 'l', 'l', 'o'};
    ContentHasher hasher{};
    hasher.update(payload.data(), payload.size());
    const ContentHash digest{hasher.finalize()};
    const auto rel{RelativePath::create("Movies/a.nfo").value()};
    EXPECT_EQ(ch.pushFile(rel, digest, payload), SyncError::Ok);

    // GET file -> 200 OK
    transport.feedText("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello");
    std::vector<std::uint8_t> pulled{};
    EXPECT_EQ(ch.pullFile(rel, pulled), SyncError::Ok);
    EXPECT_EQ(pulled, payload);

    // MOVE -> 204 No Content
    transport.feedText("HTTP/1.1 204 No Content\r\nContent-Length: 0\r\n\r\n");
    const auto dst{RelativePath::create("Movies/b.nfo").value()};
    EXPECT_EQ(ch.moveRemote(rel, dst), SyncError::Ok);

    // DELETE -> 401 Unauthorized -> AuthError
    transport.feedText("HTTP/1.1 401 Unauthorized\r\nContent-Length: 0\r\n\r\n");
    EXPECT_EQ(ch.deleteRemote(dst), SyncError::AuthError);

    // Oversized HTTP response headers -> SizeExceeded
    const std::string hugeHeader(300U, 'A');
    transport.feedText(hugeHeader);
    EXPECT_EQ(ch.pullFile(dst, pulled), SyncError::SizeExceeded);
    EXPECT_FALSE(ch.isConnected());
}

} // namespace
