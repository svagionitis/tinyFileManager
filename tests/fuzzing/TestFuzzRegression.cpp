/// @file TestFuzzRegression.cpp
/// @brief Deterministic cross-platform fuzz-seed and adversarial payload regression tests.
#include <cstddef>
#include <cstdint>

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "BuiltinMediaProbe.h"
#include "FileValueObjects.h"
#include "JsonLite.h"
#include "MediaEntities.h"
#include "MqttCodec.h"
#include "NfoCodec.h"
#include "PeerFrameCodec.h"
#include "RenamerEngine.h"

namespace {

using tfm::file::RelativePath;
using tfm::file::RenameMetadata;
using tfm::file::RenamerEngine;
using tfm::media::BuiltinMediaProbe;
using tfm::media::Movie;
using tfm::media::NfoCodec;
using tfm::media::TechInfo;
using tfm::media::XmlError;
using tfm::scraper::JsonError;
using tfm::scraper::JsonLite;
using tfm::scraper::JsonValue;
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

} // namespace
