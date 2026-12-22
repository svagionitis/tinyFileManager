/// @file TestSyncEngine.cpp
/// @brief End-to-end multi-transport SyncEngine tests (LocalFolder & MQTT).
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "CancelToken.h"
#include "ContentHasher.h"
#include "ITransport.h"
#include "LocalFolderSyncChannel.h"
#include "MockFileSystem.h"
#include "MockTransport.h"
#include "MqttClient.h"
#include "MqttSyncChannel.h"
#include "SyncEngine.h"
#include "SyncStateDb.h"

namespace {

using tfm::file::ContentHash;
using tfm::file::ContentHasher;
using tfm::file::FileSize;
using tfm::file::FileTimestamp;
using tfm::file::RelativePath;
using tfm::sync::ConflictPolicy;
using tfm::sync::DeletionPolicy;
using tfm::sync::ITransport;
using tfm::sync::LibraryId;
using tfm::sync::LocalFolderConfig;
using tfm::sync::LocalFolderSyncChannel;
using tfm::sync::MqttBrokerConfig;
using tfm::sync::MqttChannelConfig;
using tfm::sync::MqttClient;
using tfm::sync::MqttCodec;
using tfm::sync::MqttPublishPacket;
using tfm::sync::MqttQos;
using tfm::sync::MqttSyncChannel;
using tfm::sync::NodeId;
using tfm::sync::SyncConfig;
using tfm::sync::SyncEngine;
using tfm::sync::SyncEntry;
using tfm::sync::SyncError;
using tfm::sync::SyncRevision;
using tfm::sync::SyncStateDb;
using tfm::sync::SyncSummary;
using tfm::sync::SyncVariant;
using tfm::test::MockFileSystem;

[[nodiscard]] std::vector<std::uint8_t> strBytes(std::string_view s) {
    std::vector<std::uint8_t> out{};
    out.reserve(s.size());
    for (const char ch : s) {
        out.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return out;
}

TEST(TestSyncEngine, LocalFolderTwoWaySyncMoveVersioningAndKeepBothConflict) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/local"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/remote"), tfm::file::FileError::Ok);

    // Initial files: local has a.nfo, remote has b.nfo.
    ASSERT_EQ(fs.writeAtomic("/local/a.nfo", strBytes("<movie>A</movie>")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/remote/b.nfo", strBytes("<movie>B</movie>")),
              tfm::file::FileError::Ok);

    LocalFolderConfig remCfg{};
    remCfg.remoteRoot = "/remote";
    remCfg.deletionPolicy = DeletionPolicy::Versioning;
    remCfg.nowEpochMs = 1000;
    LocalFolderSyncChannel channel{fs, remCfg};

    SyncConfig cfg{};
    cfg.variant = SyncVariant::TwoWay;
    cfg.conflictPolicy = ConflictPolicy::KeepBoth;
    cfg.deletionPolicy = DeletionPolicy::Versioning;
    cfg.nowEpochMs = 1000;

    SyncEngine engine{fs, "/local", channel, NodeId::create("nodeA").value(), cfg};

    // Cycle 1: pushes a.nfo and pulls b.nfo.
    SyncSummary s1{};
    ASSERT_EQ(engine.syncOnce(s1), SyncError::Ok);
    EXPECT_EQ(s1.pushedFiles, 1U);
    EXPECT_EQ(s1.pulledFiles, 1U);
    EXPECT_TRUE(fs.exists("/remote/a.nfo"));
    EXPECT_TRUE(fs.exists("/local/b.nfo"));

    // Cycle 2: rename a.nfo -> renamed.nfo locally -> MoveRemote (no push).
    ASSERT_EQ(fs.renameFile("/local/a.nfo", "/local/renamed.nfo"), tfm::file::FileError::Ok);
    SyncSummary s2{};
    ASSERT_EQ(engine.syncOnce(s2), SyncError::Ok);
    EXPECT_EQ(s2.movedRemote, 1U);
    EXPECT_EQ(s2.pushedFiles, 0U);
    EXPECT_TRUE(fs.exists("/remote/renamed.nfo"));
    EXPECT_FALSE(fs.exists("/remote/a.nfo"));

    // Cycle 3: modify b.nfo on both sides -> KeepBoth creates conflict copy.
    ASSERT_EQ(fs.writeAtomic("/local/b.nfo", strBytes("<movie>B-local</movie>")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/remote/b.nfo", strBytes("<movie>B-remote</movie>")),
              tfm::file::FileError::Ok);
    SyncSummary s3{};
    ASSERT_EQ(engine.syncOnce(s3), SyncError::Ok);
    EXPECT_EQ(s3.pulledFiles, 1U);
    EXPECT_TRUE(fs.exists("/local/b.conflict-nodeA-1000.nfo"));

    // Cycle 4: remote deletes renamed.nfo -> local archives it into .tfm-versions/.
    ASSERT_EQ(fs.removeFile("/remote/renamed.nfo"), tfm::file::FileError::Ok);
    SyncSummary s4{};
    ASSERT_EQ(engine.syncOnce(s4), SyncError::Ok);
    EXPECT_EQ(s4.deletedLocal, 1U);
    EXPECT_EQ(s4.archivedVersions, 1U);
    EXPECT_FALSE(fs.exists("/local/renamed.nfo"));
    EXPECT_TRUE(fs.exists("/local/.tfm-versions/1000/renamed.nfo"));

    // Cycle 5: Large-file chunked streaming (> maxInlineFileBytes) + .tfm-part resume.
    std::vector<std::uint8_t> big(12U * 1024U, 0x42U);
    ASSERT_EQ(fs.writeAtomic("/local/big.bin", big), tfm::file::FileError::Ok);
    tfm::file::ContentHash bigHash{};
    ASSERT_EQ(tfm::file::ContentHasher::hashFile(fs, "/local/big.bin", tfm::file::CancelToken{}, bigHash),
              tfm::file::FileError::Ok);

    // Pre-populate a 4 KiB remote .tfm-part + matching .meta to verify resume.
    std::vector<std::uint8_t> partial(4U * 1024U, 0x42U);
    ASSERT_EQ(fs.writeAtomic("/remote/big.bin.tfm-part", partial), tfm::file::FileError::Ok);
    const std::string metaStr{
        "size=" + std::to_string(big.size()) + "\nsha256=" + bigHash.toHexString() + "\n"};
    ASSERT_EQ(fs.writeAtomic("/remote/big.bin.tfm-part.meta", strBytes(metaStr)),
              tfm::file::FileError::Ok);

    SyncConfig streamCfg{cfg};
    streamCfg.maxInlineFileBytes = 2048U;
    streamCfg.streamChunkBytes = 4U * 1024U;
    streamCfg.enableResume = true;
    SyncEngine streamEng{fs, "/local", channel, *NodeId::create("nodeA"), streamCfg};
    SyncSummary s5{};
    ASSERT_EQ(streamEng.syncOnce(s5), SyncError::Ok);
    EXPECT_EQ(s5.pushedFiles, 1U);
    EXPECT_EQ(s5.resumedFiles, 1U);
    EXPECT_EQ(s5.streamedBytes, 8U * 1024U);
    EXPECT_TRUE(fs.exists("/remote/big.bin"));
    EXPECT_FALSE(fs.exists("/remote/big.bin.tfm-part"));
}

class MockMqttWire final : public ITransport {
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
        const std::size_t n{inner.write(src, len)};
        // Simulate broker auto-PUBACK when a QoS 1 PUBLISH is transmitted.
        if ((n > 0U) && (src != nullptr)) {
            tfm::sync::MqttFixedHeader hdr{};
            if (MqttCodec::decodeHeader(src, len, hdr) == tfm::sync::DecodeStatus::Complete) {
                if ((hdr.type == tfm::sync::MqttPacketType::Publish) &&
                    (((hdr.flags >> 1U) & 0x03U) == 1U) &&
                    (hdr.headerBytes + hdr.remainingLen <= len)) {
                    MqttPublishPacket pkt{};
                    if (MqttCodec::decodePublish(
                            hdr, src + hdr.headerBytes, hdr.remainingLen, pkt)) {
                        std::vector<std::uint8_t> ack{};
                        MqttCodec::encodePubAck(pkt.packetId, ack);
                        inner.feedRx(ack);
                    }
                }
            }
        }
        return n;
    }
};

TEST(TestSyncEngine, MqttSyncChannelPullsVerifiedFileAndRejectsCorruptedHash) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/local"), tfm::file::FileError::Ok);

    const std::vector<std::uint8_t> goodData{strBytes("verified-song-metadata")};
    ContentHasher hasher{};
    hasher.update(goodData.data(), goodData.size());
    const ContentHash goodHash{hasher.finalize()};

    SyncEntry remEntry{};
    remEntry.path = RelativePath::create("Music/song.nfo").value();
    remEntry.hash = goodHash;
    remEntry.size = FileSize{goodData.size()};
    remEntry.mtime = FileTimestamp{2000};
    remEntry.revision = SyncRevision{1U};

    MockMqttWire wire{};
    // CONNACK + SUBACK(1) + inbound manifest + inbound blob + PUBACK(2) for publishManifest.
    wire.inner.feedRx({0x20U, 0x02U, 0x00U, 0x00U});
    wire.inner.feedRx({0x90U, 0x03U, 0x00U, 0x01U, 0x01U});

    MqttPublishPacket manifestPkt{};
    manifestPkt.topic = "tfm/v1/music/manifest/nodeB";
    manifestPkt.payload = SyncStateDb::serialize({remEntry});
    manifestPkt.qos = MqttQos::AtMostOnce;
    std::vector<std::uint8_t> mWire{};
    ASSERT_TRUE(MqttCodec::encodePublish(manifestPkt, mWire));
    wire.inner.feedRx(mWire);

    MqttPublishPacket blobPkt{};
    blobPkt.topic = "tfm/v1/music/blob/nodeB/Music/song.nfo";
    blobPkt.payload = goodData;
    blobPkt.qos = MqttQos::AtMostOnce;
    std::vector<std::uint8_t> bWire{};
    ASSERT_TRUE(MqttCodec::encodePublish(blobPkt, bWire));
    wire.inner.feedRx(bWire);

    // PUBACK for local publishManifest is generated reactively by MockMqttWire::write().

    MqttBrokerConfig brokerCfg{};
    brokerCfg.connectOpts.clientId = "nodeA";
    MqttClient client{wire, brokerCfg};

    MqttChannelConfig chCfg{};
    chCfg.libraryId = LibraryId::create("music").value();
    chCfg.localNodeId = NodeId::create("nodeA").value();
    chCfg.remoteNodeId = NodeId::create("nodeB").value();
    MqttSyncChannel channel{client, chCfg};

    SyncConfig cfg{};
    cfg.variant = SyncVariant::TwoWay;
    SyncEngine engine{fs, "/local", channel, NodeId::create("nodeA").value(), cfg};

    SyncSummary summary{};
    ASSERT_EQ(engine.syncOnce(summary), SyncError::Ok);
    EXPECT_EQ(summary.pulledFiles, 1U);
    EXPECT_TRUE(fs.exists("/local/Music/song.nfo"));

    // Now test fail-safe SHA-256 rejection with corrupted remote blob.
    MockFileSystem fsBad{};
    ASSERT_EQ(fsBad.createDirs("/local"), tfm::file::FileError::Ok);
    MockMqttWire badWire{};
    badWire.inner.feedRx({0x20U, 0x02U, 0x00U, 0x00U});
    badWire.inner.feedRx({0x90U, 0x03U, 0x00U, 0x01U, 0x01U});
    badWire.inner.feedRx(mWire);

    MqttPublishPacket corruptBlob{blobPkt};
    corruptBlob.payload = strBytes("TAMPERED-PAYLOAD");
    std::vector<std::uint8_t> corruptWire{};
    ASSERT_TRUE(MqttCodec::encodePublish(corruptBlob, corruptWire));
    badWire.inner.feedRx(corruptWire);

    MqttClient badClient{badWire, brokerCfg};
    MqttSyncChannel badChannel{badClient, chCfg};
    SyncEngine badEngine{fsBad, "/local", badChannel, NodeId::create("nodeA").value(), cfg};

    SyncSummary badSummary{};
    EXPECT_EQ(badEngine.syncOnce(badSummary), SyncError::HashMismatch);
    EXPECT_FALSE(fsBad.exists("/local/Music/song.nfo"));
}

TEST(SyncEngineTests, DirectoryLockBlocksFreshReclaimsStaleAndReleasesOnSpaceFailure) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/local"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/remote"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/local/movie.mkv", strBytes("0123456789ABCDEF")),
              tfm::file::FileError::Ok);

    // 1. Fresh remote .tfm.lock blocks syncOnce with SyncError::Locked and zero mutations.
    ASSERT_EQ(fs.writeAtomic(
                  "/remote/.tfm.lock",
                  strBytes("nodeId=peerHost\nacquiredMs=50000\nstaleAfterMs=10000\n")),
              tfm::file::FileError::Ok);

    LocalFolderConfig folderCfg{};
    folderCfg.remoteRoot = "/remote";
    LocalFolderSyncChannel channel{fs, folderCfg};

    SyncConfig cfg{};
    cfg.variant = SyncVariant::Mirror;
    cfg.nowEpochMs = 55000;
    cfg.lockStaleAfterMs = 10000;
    cfg.enableLockfiles = true;
    cfg.enableFreeSpaceCheck = true;

    SyncEngine engine{fs, "/local", channel, NodeId::create("nodeA").value(), cfg};
    SyncSummary summary{};
    EXPECT_EQ(engine.syncOnce(summary), SyncError::Locked);
    EXPECT_FALSE(fs.exists("/remote/movie.mkv"));
    // Local lock was released via RAII on remote lock failure; remote lock stays intact.
    EXPECT_FALSE(fs.exists("/local/.tfm.lock"));
    EXPECT_TRUE(fs.exists("/remote/.tfm.lock"));

    // 2. Insufficient free space on /remote aborts before copying and releases both locks.
    cfg.nowEpochMs = 70000; // Remote lock (50000) is now stale (age 20000 >= 10000).
    fs.setFreeSpaceBytes("/remote", 4U);
    SyncEngine lowSpaceEngine{fs, "/local", channel, NodeId::create("nodeA").value(), cfg};
    SyncSummary lowSummary{};
    EXPECT_EQ(lowSpaceEngine.syncOnce(lowSummary), SyncError::InsufficientSpace);
    EXPECT_FALSE(fs.exists("/remote/movie.mkv"));
    EXPECT_FALSE(fs.exists("/local/.tfm.lock"));
    EXPECT_FALSE(fs.exists("/remote/.tfm.lock"));

    // 3. Sufficient free space + stale lock -> reclaims lock, syncs file, cleans up .tfm.lock.
    ASSERT_EQ(fs.writeAtomic(
                  "/remote/.tfm.lock",
                  strBytes("nodeId=crashedHost\nacquiredMs=1000\nstaleAfterMs=10000\n")),
              tfm::file::FileError::Ok);
    fs.setFreeSpaceBytes("/remote", 1024U);
    SyncEngine okEngine{fs, "/local", channel, NodeId::create("nodeA").value(), cfg};
    SyncSummary okSummary{};
    ASSERT_EQ(okEngine.syncOnce(okSummary), SyncError::Ok);
    EXPECT_EQ(okSummary.pushedFiles, 1U);
    EXPECT_TRUE(fs.exists("/remote/movie.mkv"));
    EXPECT_FALSE(fs.exists("/local/.tfm.lock"));
    EXPECT_FALSE(fs.exists("/remote/.tfm.lock"));
}

TEST(SyncEngineTests, StreamingSyncEnforcesSyncFileBarrierBeforePartPromotion) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/loc"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/rem"), tfm::file::FileError::Ok);

    // Payload > chunkBytes so streaming push and pull paths execute.
    const std::vector<std::uint8_t> payload(8192U, static_cast<std::uint8_t>('Z'));
    ASSERT_EQ(fs.writeAtomic("/loc/push_big.mkv", payload), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/rem/pull_big.mkv", payload), tfm::file::FileError::Ok);

    LocalFolderConfig chCfg{};
    chCfg.remoteRoot = "/rem";
    LocalFolderSyncChannel channel{fs, chCfg};

    SyncConfig cfg{};
    cfg.maxInlineFileBytes = 1024U;
    cfg.enableResume = true;
    cfg.streamChunkBytes = 4096U;
    cfg.enableLockfiles = false;
    cfg.enableFreeSpaceCheck = false;

    fs.clearBarrierLog();
    SyncEngine engine{fs, "/loc", channel, NodeId::create("nodeA").value(), cfg};
    SyncSummary summary{};
    ASSERT_EQ(engine.syncOnce(summary), SyncError::Ok);
    EXPECT_EQ(summary.pushedFiles, 1U);
    EXPECT_EQ(summary.pulledFiles, 1U);

    // Verify syncFile(.tfm-part) occurred BEFORE rename(.tfm-part -> dst) for both push and pull.
    const std::vector<std::string> log{fs.barrierLog()};
    bool pushSyncSeen{false};
    bool pushRenameAfterSync{false};
    bool pullSyncSeen{false};
    bool pullRenameAfterSync{false};
    for (const std::string& e : log) {
        if (e == "syncFile:/rem/push_big.mkv.tfm-part") {
            pushSyncSeen = true;
        } else if (pushSyncSeen && (e == "rename:/rem/push_big.mkv.tfm-part->/rem/push_big.mkv")) {
            pushRenameAfterSync = true;
        }
        if (e == "syncFile:/loc/pull_big.mkv.tfm-part") {
            pullSyncSeen = true;
        } else if (pullSyncSeen && (e == "rename:/loc/pull_big.mkv.tfm-part->/loc/pull_big.mkv")) {
            pullRenameAfterSync = true;
        }
    }
    EXPECT_TRUE(pushSyncSeen);
    EXPECT_TRUE(pushRenameAfterSync);
    EXPECT_TRUE(pullSyncSeen);
    EXPECT_TRUE(pullRenameAfterSync);
}

TEST(TestSyncEngine, PushChecksMetaWriteFailureAndPullPersistsAndResumesCheckpoint) {
    // 1. LocalFolderSyncChannel::pushChunk propagates writeAtomic(metaPath) failure.
    {
        MockFileSystem fs{};
        ASSERT_EQ(fs.createDirs("/rem"), tfm::file::FileError::Ok);
        LocalFolderConfig chCfg{};
        chCfg.remoteRoot = "/rem";
        LocalFolderSyncChannel channel{fs, chCfg};
        ASSERT_EQ(channel.connect(), SyncError::Ok);

        const tfm::file::RelativePath rel{tfm::file::RelativePath::create("clip.mkv").value()};
        // writeRange does not trigger syncFile; the subsequent writeAtomic(metaPath) hits this fault.
        fs.setNextSyncFileError(tfm::file::FileError::SyncFailed);
        const std::vector<std::uint8_t> chunk(4096U, 0x2AU);
        EXPECT_EQ(channel.pushChunk(rel, 0U, chunk, false, tfm::file::ContentHash{}, 8192U),
                  SyncError::IoError);
    }

    // 2. SyncEngine::execPull writes .tfm-part.meta mid-pull and resumes cleanly on retry.
    {
        MockFileSystem fs{};
        ASSERT_EQ(fs.createDirs("/loc"), tfm::file::FileError::Ok);
        ASSERT_EQ(fs.createDirs("/rem"), tfm::file::FileError::Ok);

        std::vector<std::uint8_t> payload(8192U, 0U);
        for (std::size_t i{0U}; i < payload.size(); ++i) {
            payload[i] = static_cast<std::uint8_t>((i * 13U) & 0xFFU);
        }
        ASSERT_EQ(fs.writeAtomic("/rem/resume_me.mkv", payload), tfm::file::FileError::Ok);

        LocalFolderConfig chCfg{};
        chCfg.remoteRoot = "/rem";
        LocalFolderSyncChannel channel{fs, chCfg};

        SyncConfig cfg{};
        cfg.maxInlineFileBytes = 1024U;
        cfg.enableResume = true;
        cfg.streamChunkBytes = 4096U;
        cfg.enableLockfiles = false;
        cfg.enableFreeSpaceCheck = false;

        // Fault remote read at offset 4096 so chunk 1 + meta checkpoint persist, then pull aborts.
        fs.setReadRangeFault("/rem/resume_me.mkv", 4096U, tfm::file::FileError::IoError);
        SyncEngine engine1{fs, "/loc", channel, NodeId::create("nodeA").value(), cfg};
        SyncSummary s1{};
        EXPECT_NE(engine1.syncOnce(s1), SyncError::Ok);
        EXPECT_TRUE(fs.exists("/loc/resume_me.mkv.tfm-part"));
        EXPECT_TRUE(fs.exists("/loc/resume_me.mkv.tfm-part.meta"));
        EXPECT_FALSE(fs.exists("/loc/resume_me.mkv"));

        // Clear fault and retry: execPull must validate meta and resume from offset 4096.
        fs.setReadRangeFault("/rem/resume_me.mkv", 4096U, tfm::file::FileError::Ok);
        SyncEngine engine2{fs, "/loc", channel, NodeId::create("nodeA").value(), cfg};
        SyncSummary s2{};
        ASSERT_EQ(engine2.syncOnce(s2), SyncError::Ok);
        EXPECT_EQ(s2.resumedFiles, 1U);
        EXPECT_EQ(s2.pulledFiles, 1U);
        EXPECT_EQ(s2.streamedBytes, 4096U);
        EXPECT_TRUE(fs.exists("/loc/resume_me.mkv"));
        EXPECT_FALSE(fs.exists("/loc/resume_me.mkv.tfm-part.meta"));
    }
}

} // namespace
