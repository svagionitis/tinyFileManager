/// @file TestSyncValueObjects.cpp
/// @brief MC/DC unit tests for SyncCore value objects and SyncStateDb validation.
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "ContentHasher.h"
#include "SyncStateDb.h"
#include "SyncValueObjects.h"

namespace {

using tfm::file::ContentHash;
using tfm::file::ContentHasher;
using tfm::file::FileSize;
using tfm::file::FileTimestamp;
using tfm::file::RelativePath;
using tfm::sync::LibraryId;
using tfm::sync::MqttTopic;
using tfm::sync::NodeId;
using tfm::sync::SyncEntry;
using tfm::sync::SyncError;
using tfm::sync::SyncRevision;
using tfm::sync::SyncStateDb;

TEST(TestSyncValueObjects, ValidatesNodeAndLibraryIds) {
    EXPECT_TRUE(NodeId::create("nas-01_main").has_value());
    EXPECT_FALSE(NodeId::create("").has_value());
    EXPECT_FALSE(NodeId::create("bad/slash").has_value());
    EXPECT_FALSE(NodeId::create("bad+plus").has_value());
    EXPECT_FALSE(NodeId::create("bad#hash").has_value());
    EXPECT_FALSE(NodeId::create(std::string(49U, 'a')).has_value());
    EXPECT_TRUE(NodeId::create(std::string(48U, 'a')).has_value());

    EXPECT_TRUE(LibraryId::create("movies_4k").has_value());
    EXPECT_FALSE(LibraryId::create("movies/4k").has_value());
}

TEST(TestSyncValueObjects, ValidatesMqttTopicAndWildcards) {
    const auto pubTopic{MqttTopic::create("tfm/v1/lib1/manifest/nodeA")};
    ASSERT_TRUE(pubTopic.has_value());
    EXPECT_TRUE(pubTopic->isPublishValid());

    const auto subFilter{MqttTopic::create("tfm/v1/lib1/#")};
    ASSERT_TRUE(subFilter.has_value());
    EXPECT_FALSE(subFilter->isPublishValid());

    const auto plusFilter{MqttTopic::create("tfm/v1/+/manifest/+")};
    ASSERT_TRUE(plusFilter.has_value());
    EXPECT_FALSE(plusFilter->isPublishValid());

    EXPECT_FALSE(MqttTopic::create("").has_value());
    EXPECT_FALSE(MqttTopic::create(std::string(1025U, 'x')).has_value());

    std::string withNul{"tfm/v1"};
    withNul.push_back('\0');
    withNul.append("tail");
    EXPECT_FALSE(MqttTopic::create(withNul).has_value());
}

TEST(TestSyncValueObjects, SyncRevisionIncrementsAndSaturates) {
    const SyncRevision r0{0U};
    EXPECT_EQ(r0.next().value(), 1U);
    EXPECT_LT(r0, r0.next());

    const SyncRevision maxRev{~std::uint64_t{0U}};
    EXPECT_EQ(maxRev.next().value(), maxRev.value());
}

TEST(TestSyncValueObjects, SyncStateDbRoundTripsAndRejectsPathTraversal) {
    ContentHasher hasher{};
    const std::uint8_t msg[3U]{'a', 'b', 'c'};
    hasher.update(msg, 3U);
    const ContentHash digest{hasher.finalize()};

    SyncEntry e{};
    e.path = RelativePath::create("Movies/Matrix/movie.nfo").value();
    e.hash = digest;
    e.size = FileSize{123U};
    e.mtime = FileTimestamp{1700000000000};
    e.revision = SyncRevision{7U};
    e.deleted = false;

    const std::vector<std::uint8_t> raw{SyncStateDb::serialize({e})};
    std::vector<SyncEntry> parsed{};
    EXPECT_EQ(SyncStateDb::parse(raw, parsed), SyncError::Ok);
    ASSERT_EQ(parsed.size(), 1U);
    EXPECT_EQ(parsed[0U].path.view(), "Movies/Matrix/movie.nfo");
    EXPECT_EQ(parsed[0U].hash, digest);
    EXPECT_EQ(parsed[0U].size.value(), 123U);
    EXPECT_EQ(parsed[0U].mtime.value(), 1700000000000);
    EXPECT_EQ(parsed[0U].revision.value(), 7U);

    // Path traversal injection must be rejected cleanly.
    const std::string malicious{
        "TFM_SYNC_DB_V1\n../etc/passwd\t" + digest.toHexString() + "\t10\t100\t1\t0\n"};
    std::vector<std::uint8_t> badBytes{};
    badBytes.reserve(malicious.size());
    for (const char ch : malicious) {
        badBytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    std::vector<SyncEntry> badParsed{};
    EXPECT_EQ(SyncStateDb::parse(badBytes, badParsed), SyncError::ProtocolError);
    EXPECT_TRUE(badParsed.empty());
}

} // namespace
