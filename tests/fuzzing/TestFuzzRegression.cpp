/// @file TestFuzzRegression.cpp
/// @brief Deterministic cross-platform fuzz-seed and adversarial payload regression tests.
#include <cstddef>
#include <cstdint>

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "BuiltinMediaProbe.h"
#include "FileValueObjects.h"
#include "HttpClientUtils.h"
#include "JsonLite.h"
#include "MediaEntities.h"
#include "MqttCodec.h"
#include "NfoCodec.h"
#include "PeerFrameCodec.h"
#include "RenameJournal.h"
#include "RenamerEngine.h"
#include "SevenZDecode.h"
#include "SrtCodec.h"
#include "SubtitleArchive.h"
#include "SubtitleEncoding.h"
#include "SyncStateDb.h"
#include "XmlLite.h"
#include "ZipInflate.h"

namespace {

using tfm::file::RelativePath;
using tfm::file::RenameMetadata;
using tfm::file::RenamerEngine;
using tfm::media::BuiltinMediaProbe;
using tfm::media::Movie;
using tfm::media::NfoCodec;
using tfm::media::TechInfo;
using tfm::media::XmlError;
using tfm::file::JsonError;
using tfm::file::JsonLite;
using tfm::file::JsonValue;
using tfm::sync::DecodeStatus;
using tfm::sync::MqttCodec;
using tfm::sync::MqttFixedHeader;
using tfm::sync::PeerFrameCodec;
using tfm::sync::PeerFrameHeader;

TEST(TestFuzzRegression, RejectsDeeplyNestedXmlAndMalformedNfo) {
    std::string deepXml{};
    for (std::size_t i{0U}; i < 128U; ++i) {
        deepXml.append("<a>");
    }
    for (std::size_t i{0U}; i < 128U; ++i) {
        deepXml.append("</a>");
    }
    Movie m{};
    EXPECT_NE(NfoCodec::parseMovieNfo(deepXml, m), XmlError::Ok);

    // Unclosed CDATA, truncated tag, and stray entities must never crash.
    EXPECT_NE(NfoCodec::parseMovieNfo("<movie><![CDATA[unterminated", m), XmlError::Ok);
    EXPECT_NE(NfoCodec::parseMovieNfo("<movie><title>&bogus;</title>", m), XmlError::Ok);
}

TEST(TestFuzzRegression, RejectsDeeplyNestedJsonAndCorruptEscapes) {
    std::string deepJson(128U, '[');
    deepJson.append(128U, ']');
    JsonValue root{};
    EXPECT_EQ(JsonLite::parse(deepJson, root), JsonError::DepthLimitExceeded);

    EXPECT_NE(JsonLite::parse("{\"a\":\"\\uZZZZ\"}", root), JsonError::Ok);
    EXPECT_NE(JsonLite::parse("{\"a\":1e999999}", root), JsonError::Ok);
    EXPECT_NE(JsonLite::parse("\"unterminated", root), JsonError::Ok);
}

TEST(TestFuzzRegression, HandlesAdversarialMqttAndPeerFramesSafely) {
    // 5-byte remaining-length overflow
    const std::uint8_t mqttOverflow[5U]{0x30U, 0xFFU, 0xFFU, 0xFFU, 0x80U};
    MqttFixedHeader mHdr{};
    EXPECT_EQ(MqttCodec::decodeHeader(mqttOverflow, sizeof(mqttOverflow), mHdr),
              DecodeStatus::Malformed);

    // All-0xFF and all-0x00 buffers across PeerFrameCodec and BuiltinMediaProbe
    const std::vector<std::uint8_t> ones(64U, 0xFFU);
    const std::vector<std::uint8_t> zeros(64U, 0x00U);
    PeerFrameHeader pHdr{};
    EXPECT_EQ(PeerFrameCodec::decodeHeader(ones.data(), ones.size(), pHdr),
              DecodeStatus::Malformed);
    EXPECT_EQ(PeerFrameCodec::decodeHeader(zeros.data(), zeros.size(), pHdr),
              DecodeStatus::Malformed);

    TechInfo tech{};
    EXPECT_NE(BuiltinMediaProbe::probeBytes(ones.data(), ones.size(), tech),
              tfm::media::ProbeError::Ok);
    EXPECT_NE(BuiltinMediaProbe::probeBytes(zeros.data(), zeros.size(), tech),
              tfm::media::ProbeError::Ok);
}

TEST(TestFuzzRegression, RejectsTraversalTemplatesAndOversizedInputs) {
    RenameMetadata meta{};
    meta.title = "../CON\\..\\NUL";
    meta.year = 1999U;

    std::string out{};
    const std::string huge(1024U, 'A');
    EXPECT_NE(RenamerEngine::renderTemplate(huge, meta, "mkv", out),
              tfm::file::RenameError::Ok);
    EXPECT_NE(RenamerEngine::renderTemplate("${unclosed", meta, "mkv", out),
              tfm::file::RenameError::Ok);

    EXPECT_FALSE(RelativePath::create("../etc/passwd").has_value());
    EXPECT_FALSE(RelativePath::create("C:/Windows/System32").has_value());
    EXPECT_FALSE(RelativePath::create("/etc/shadow").has_value());
}

TEST(TestFuzzRegression, HandlesAdversarialSevenZPayloadsSafely) {
    // 7z magic followed by deterministic mutated bytes must never crash or overrun bounds.
    std::uint32_t state{0x7A5EED11U};
    std::string buf(256U, '\0');
    const std::uint8_t magic[6U]{0x37U, 0x7AU, 0xBCU, 0xAFU, 0x27U, 0x1CU};
    for (std::size_t round{0U}; round < 64U; ++round) {
        for (std::size_t i{0U}; i < 6U; ++i) {
            buf[i] = static_cast<char>(magic[i]);
        }
        for (std::size_t i{6U}; i < buf.size(); ++i) {
            state = (state * 1664525U) + 1013904223U;
            buf[i] = static_cast<char>((state >> 24U) & 0xFFU);
        }
        std::vector<tfm::scraper::ArchiveEntry> entries{};
        (void)tfm::scraper::list7zEntries(buf, entries);
        std::vector<std::uint8_t> out{};
        (void)tfm::scraper::extract7zEntry(buf, 0U, 64U * 1024U, out);
    }
}

TEST(TestFuzzRegression, HandlesAdversarialDeflatePayloadsSafely) {
    // Deterministic PRNG mutations must never crash or exceed maxOutBytes.
    constexpr std::size_t kMaxOut{64U * 1024U};
    std::uint32_t state{0x1951F00DU};
    std::vector<std::uint8_t> buf(256U, 0U);
    std::vector<std::uint8_t> out{};
    for (std::size_t round{0U}; round < 64U; ++round) {
        for (std::size_t i{0U}; i < buf.size(); ++i) {
            state = (state * 1664525U) + 1013904223U;
            buf[i] = static_cast<std::uint8_t>((state >> 24U) & 0xFFU);
        }
        const tfm::scraper::InflateError err{
            tfm::scraper::inflateDeflate(buf.data(), buf.size(), kMaxOut, out)};
        if (err != tfm::scraper::InflateError::Ok) {
            EXPECT_TRUE(out.empty());
        } else {
            EXPECT_LE(out.size(), kMaxOut);
        }
    }
}

TEST(TestFuzzRegression, HandlesAdversarialJsonAndXmlPayloadsSafely) {
    std::uint32_t state{0x82590011U};
    std::string buf(256U, '\0');
    for (std::size_t round{0U}; round < 64U; ++round) {
        for (std::size_t i{0U}; i < buf.size(); ++i) {
            state = (state * 1664525U) + 1013904223U;
            buf[i] = static_cast<char>((state >> 24U) & 0xFFU);
        }
        JsonValue jRoot{};
        (void)JsonLite::parse(buf, jRoot);

        tfm::media::XmlNode xRoot{};
        if (tfm::media::XmlLite::parse(buf, xRoot) == XmlError::Ok) {
            (void)tfm::media::XmlLite::serialize(xRoot);
        }
        (void)tfm::media::XmlLite::unescapeXml(buf);
    }
}

TEST(TestFuzzRegression, HandlesAdversarialPhase2ParsersSafely) {
    std::uint32_t state{0xFA22EED2U};
    std::vector<std::uint8_t> bytes(256U, 0U);
    std::string str(256U, '\0');
    for (std::size_t round{0U}; round < 64U; ++round) {
        for (std::size_t i{0U}; i < bytes.size(); ++i) {
            state = (state * 1664525U) + 1013904223U;
            const auto b{static_cast<std::uint8_t>((state >> 24U) & 0xFFU)};
            bytes[i] = b;
            str[i] = static_cast<char>(b);
        }

        TechInfo tech{};
        (void)BuiltinMediaProbe::probeBytes(bytes.data(), bytes.size(), tech);

        (void)tfm::scraper::sniffArchiveKind(str);
        std::vector<tfm::scraper::ArchiveEntry> arcEntries{};
        if (tfm::scraper::listZipEntries(str, arcEntries)) {
            for (const tfm::scraper::ArchiveEntry& e : arcEntries) {
                EXPECT_TRUE(tfm::scraper::isSafeArchiveEntry(e.name));
            }
        }
        std::string subOut{};
        (void)tfm::scraper::extractBestZipSub(
            str, tfm::scraper::ArchiveSelectQuery{}, 64U * 1024U, subOut);

        std::uint64_t tsMs{0U};
        (void)tfm::media::SrtCodec::parseTimestamp(str, tsMs);
        std::vector<tfm::media::SubtitleCue> cues{};
        (void)tfm::media::SrtCodec::parseSrt(str, cues);
        (void)tfm::scraper::normalizeSubtitleUtf8(
            str, tfm::scraper::SubtitleEncoding::Auto,
            tfm::scraper::SubtitleEncoding::Windows1252);

        std::vector<tfm::sync::SyncEntry> syncEntries{};
        (void)tfm::sync::SyncStateDb::parse(bytes, syncEntries);

        tfm::file::RenameJournal journal{};
        (void)tfm::file::RenameJournalStore::parse(str, journal);

        (void)tfm::scraper::hasCrlfOrNul(str);
        (void)tfm::scraper::isSensitiveHeader(str);
        (void)tfm::scraper::isBlockedIpLiteral(str);
        std::uint32_t retrySec{0U};
        (void)tfm::scraper::parseRetryAfterLine(str, retrySec);
        tfm::scraper::ParsedHttpUrl parsedUrl{};
        (void)tfm::scraper::parseHttpUrl(str, parsedUrl);
    }
}

} // namespace
