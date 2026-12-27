/// @file TestBuiltinMediaProbeEdge.cpp
/// @brief Edge-case unit tests covering remaining branches across BuiltinMediaProbe*.cpp.

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include <array>
#include <limits>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "BuiltinMediaProbe.h"
#include "BuiltinMediaProbeHelpers.h"
#include "IMediaProbe.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MockFileSystem.h"

namespace {

using tfm::file::FileError;
using tfm::media::BuiltinMediaProbe;
using tfm::media::DiscFormat;
using tfm::media::HdrFormat;
using tfm::media::ProbeError;
using tfm::media::Stereo3DFormat;
using tfm::media::TechInfo;
using tfm::test::MockFileSystem;

void putBe16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>(v & 0xFFU));
}

void putBe32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int i{3}; i >= 0; --i) {
        out.push_back(static_cast<std::uint8_t>((v >> (static_cast<unsigned>(i) * 8U)) & 0xFFU));
    }
}

void putBe64(std::vector<std::uint8_t>& out, std::uint64_t v) {
    for (int i{7}; i >= 0; --i) {
        out.push_back(static_cast<std::uint8_t>((v >> (static_cast<unsigned>(i) * 8U)) & 0xFFU));
    }
}

void putLe16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
}

void putLe32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (std::size_t i{0U}; i < 4U; ++i) {
        out.push_back(static_cast<std::uint8_t>((v >> (i * 8U)) & 0xFFU));
    }
}

void putLe64(std::vector<std::uint8_t>& out, std::uint64_t v) {
    for (std::size_t i{0U}; i < 8U; ++i) {
        out.push_back(static_cast<std::uint8_t>((v >> (i * 8U)) & 0xFFU));
    }
}

void putBeDouble(std::vector<std::uint8_t>& out, double val) {
    std::uint64_t bits{0U};
    std::memcpy(&bits, &val, sizeof(bits));
    putBe64(out, bits);
}

void putBytes(std::vector<std::uint8_t>& dst, const std::vector<std::uint8_t>& src) {
    dst.insert(dst.end(), src.begin(), src.end());
}

void putFourCc(std::vector<std::uint8_t>& dst, const char cc[4]) {
    for (std::size_t i{0U}; i < 4U; ++i) {
        dst.push_back(static_cast<std::uint8_t>(cc[i]));
    }
}

std::vector<std::uint8_t> box(const char cc[4], const std::vector<std::uint8_t>& body) {
    std::vector<std::uint8_t> out{};
    putBe32(out, static_cast<std::uint32_t>(8U + body.size()));
    putFourCc(out, cc);
    putBytes(out, body);
    return out;
}

std::vector<std::uint8_t> ebml(std::uint64_t id, const std::vector<std::uint8_t>& body) {
    std::vector<std::uint8_t> out{};
    if (id <= 0xFFULL) {
        out.push_back(static_cast<std::uint8_t>(id));
    } else if (id <= 0xFFFFULL) {
        out.push_back(static_cast<std::uint8_t>((id >> 8U) & 0xFFU));
        out.push_back(static_cast<std::uint8_t>(id & 0xFFU));
    } else if (id <= 0xFFFFFFULL) {
        out.push_back(static_cast<std::uint8_t>((id >> 16U) & 0xFFU));
        out.push_back(static_cast<std::uint8_t>((id >> 8U) & 0xFFU));
        out.push_back(static_cast<std::uint8_t>(id & 0xFFU));
    } else {
        out.push_back(static_cast<std::uint8_t>((id >> 24U) & 0xFFU));
        out.push_back(static_cast<std::uint8_t>((id >> 16U) & 0xFFU));
        out.push_back(static_cast<std::uint8_t>((id >> 8U) & 0xFFU));
        out.push_back(static_cast<std::uint8_t>(id & 0xFFU));
    }
    const std::size_t sz{body.size()};
    if (sz < 127U) {
        out.push_back(static_cast<std::uint8_t>(0x80U | sz));
    } else {
        out.push_back(static_cast<std::uint8_t>(0x40U | ((sz >> 8U) & 0x3FU)));
        out.push_back(static_cast<std::uint8_t>(sz & 0xFFU));
    }
    putBytes(out, body);
    return out;
}

TEST(BuiltinProbeEdgeTests, ProbeIoErrorsAndDerivedBitrateAndAspect) {
    MockFileSystem fs{};
    BuiltinMediaProbe probe{};
    TechInfo info{};

    EXPECT_EQ(probe.probe(fs, "/missing.mp4", info), ProbeError::IoError);
    EXPECT_EQ(BuiltinMediaProbe::probeBytes(nullptr, 16U, info), ProbeError::UnsupportedFormat);
    const std::array<std::uint8_t, 4U> tiny{'f', 'L', 'a', 'C'};
    EXPECT_EQ(BuiltinMediaProbe::probeBytes(tiny.data(), tiny.size(), info),
              ProbeError::UnsupportedFormat);

    // Valid MP4 with duration and resolution triggers derived overallBitrateKbps and aspectRatio.
    std::vector<std::uint8_t> mvhdV1(32U, 0U);
    mvhdV1[0] = 1U;
    mvhdV1[22] = 0x03U;
    mvhdV1[23] = 0xE8U; // timescale = 1000
    mvhdV1[30] = 0x27U;
    mvhdV1[31] = 0x10U; // duration = 10000 (10s)
    std::vector<std::uint8_t> tkhdV1(96U, 0U);
    tkhdV1[0] = 1U;
    tkhdV1[88] = 0x05U;
    tkhdV1[89] = 0x00U; // width = 1280
    tkhdV1[92] = 0x02U;
    tkhdV1[93] = 0xD0U; // height = 720
    std::vector<std::uint8_t> moovBody{};
    putBytes(moovBody, box("mvhd", mvhdV1));
    putBytes(moovBody, box("trak", box("tkhd", tkhdV1)));
    std::vector<std::uint8_t> file{box("ftyp", {'i', 's', 'o', 'm'})};
    putBytes(file, box("moov", moovBody));

    ASSERT_EQ(fs.createDirs("/v"), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/v/clip.mp4", file), FileError::Ok);
    ASSERT_EQ(probe.probe(fs, "/v/clip.mp4", info), ProbeError::Ok);
    EXPECT_EQ(info.durationMs, 10000U);
    EXPECT_EQ(info.width, 1280U);
    EXPECT_EQ(info.height, 720U);
    EXPECT_NEAR(info.aspectRatio, 1280.0 / 720.0, 0.001);
}

TEST(BuiltinProbeEdgeTests, HelpersEndianHdrWordAndLangEdgeCases) {
    const std::array<std::uint8_t, 8U> buf{0x11U, 0x22U, 0x33U, 0x44U, 0x55U, 0x66U, 0x77U, 0x88U};
    EXPECT_EQ(tfm::media::readLe16(buf.data()), 0x2211U);
    EXPECT_EQ(tfm::media::readLe32(buf.data()), 0x44332211U);
    EXPECT_EQ(tfm::media::readLe64(buf.data()), 0x8877665544332211ULL);
    EXPECT_EQ(tfm::media::readBe16(buf.data()), 0x1122U);
    EXPECT_EQ(tfm::media::readBe32(buf.data()), 0x11223344U);
    EXPECT_EQ(tfm::media::readBe64(buf.data()), 0x1122334455667788ULL);

    const std::array<std::uint8_t, 4U> dirty{'A', 0x01U, 'B', 0x7FU};
    EXPECT_EQ(tfm::media::sanitizeFourCc(dirty.data()), "AB");

    EXPECT_EQ(tfm::media::mergeHdr(HdrFormat::Sdr, HdrFormat::Hlg), HdrFormat::Hlg);
    EXPECT_EQ(tfm::media::mergeHdr(HdrFormat::Hlg, HdrFormat::Hdr10), HdrFormat::Hdr10);
    EXPECT_EQ(tfm::media::mergeHdr(HdrFormat::Hdr10Plus, HdrFormat::Hdr10), HdrFormat::Hdr10Plus);
    EXPECT_EQ(tfm::media::mergeHdr(HdrFormat::Hdr10Plus, HdrFormat::DolbyVision),
              HdrFormat::DolbyVision);

    EXPECT_TRUE(tfm::media::containsWordAscii("TrueHD Atmos 7.1", "atmos"));
    EXPECT_FALSE(tfm::media::containsWordAscii("Atmosphere", "atmos"));
    EXPECT_FALSE(tfm::media::containsWordAscii("hi", ""));

    // "und" unpacks/normalizes to empty.
    constexpr std::uint16_t kUnd{static_cast<std::uint16_t>((21U << 10U) | (14U << 5U) | 4U)};
    EXPECT_TRUE(tfm::media::unpackMp4Lang(kUnd).empty());
    EXPECT_TRUE(tfm::media::unpackMp4Lang(0U).empty());
    const std::array<std::uint8_t, 4U> und{'u', 'n', 'd', 0U};
    EXPECT_TRUE(tfm::media::normalizeLangTag(und.data(), und.size()).empty());

    // readEbmlFloat: 8-byte valid, negative rejected, invalid length rejected.
    std::vector<std::uint8_t> d8{};
    putBeDouble(d8, 48000.0);
    double out{0.0};
    EXPECT_TRUE(tfm::media::readEbmlFloat(d8.data(), 8U, out));
    EXPECT_DOUBLE_EQ(out, 48000.0);
    d8.clear();
    putBeDouble(d8, -1.0);
    EXPECT_FALSE(tfm::media::readEbmlFloat(d8.data(), 8U, out));
    EXPECT_FALSE(tfm::media::readEbmlFloat(d8.data(), 3U, out));
    TechInfo tmp{};
    EXPECT_FALSE(tfm::media::tryParseMp4TailMoov({}, tmp));
}

TEST(BuiltinProbeEdgeTests, Mp4ExtendedSizeAv1VpccDac3HlgDvAndSubtitleKinds) {
    // Extended 64-bit ftyp box (size=1).
    std::vector<std::uint8_t> mp4{};
    putBe32(mp4, 1U);
    putFourCc(mp4, "ftyp");
    putBe64(mp4, 20ULL);
    putFourCc(mp4, "isom");

    // Truncated extended size box must return MalformedContainer.
    std::vector<std::uint8_t> badExt{mp4};
    putBe32(badExt, 1U);
    putFourCc(badExt, "moov");
    TechInfo bad{};
    EXPECT_EQ(BuiltinMediaProbe::probeBytes(badExt.data(), badExt.size(), bad),
              ProbeError::MalformedContainer);

    // Video: av1C (12-bit) + colr(nclx, HLG=18) + dvcC (DolbyVision overrides HLG).
    std::vector<std::uint8_t> av1c{0U, 0U, 0x60U, 0U}; // highBd + twelve => 12-bit
    std::vector<std::uint8_t> colr{'n', 'c', 'l', 'x', 0U, 9U, 0U, 18U, 0U, 9U};
    std::vector<std::uint8_t> dvcc(8U, 0U);
    std::vector<std::uint8_t> av01Body(78U, 0U);
    av01Body[24] = 0x07U;
    av01Body[25] = 0x80U; // 1920
    av01Body[26] = 0x04U;
    av01Body[27] = 0x38U; // 1080
    putBytes(av01Body, box("av1C", av1c));
    putBytes(av01Body, box("colr", colr));
    putBytes(av01Body, box("dvcC", dvcc));
    std::vector<std::uint8_t> vStsd{0U, 0U, 0U, 0U, 0U, 0U, 0U, 1U};
    putBytes(vStsd, box("av01", av01Body));
    std::vector<std::uint8_t> vHdlr(12U, 0U);
    std::memcpy(vHdlr.data() + 8U, "vide", 4U);
    std::vector<std::uint8_t> vMdia{};
    putBytes(vMdia, box("hdlr", vHdlr));
    putBytes(vMdia, box("minf", box("stbl", box("stsd", vStsd))));

    // Audio: ac-3 + dac3 (acmod=7 -> 5, lfe=1 => 6ch).
    std::vector<std::uint8_t> dac3{0U, static_cast<std::uint8_t>((7U << 3U) | (1U << 2U)), 0U};
    std::vector<std::uint8_t> ac3Body(28U, 0U);
    ac3Body[16] = 0U;
    ac3Body[17] = 2U;
    ac3Body[24] = 0xBBU;
    ac3Body[25] = 0x80U; // 48000 Hz
    putBytes(ac3Body, box("dac3", dac3));
    std::vector<std::uint8_t> aStsd{0U, 0U, 0U, 0U, 0U, 0U, 0U, 1U};
    putBytes(aStsd, box("ac-3", ac3Body));
    std::vector<std::uint8_t> aHdlr(12U, 0U);
    std::memcpy(aHdlr.data() + 8U, "soun", 4U);
    std::vector<std::uint8_t> aMdia{};
    putBytes(aMdia, box("hdlr", aHdlr));
    putBytes(aMdia, box("minf", box("stbl", box("stsd", aStsd))));

    // Subtitle with "sbtl" handler and mdhd v1.
    std::vector<std::uint8_t> mdhdV1(34U, 0U);
    mdhdV1[0] = 1U;
    mdhdV1[32] = 0x15U;
    mdhdV1[33] = 0x8CU; // "ell"
    std::vector<std::uint8_t> sStsd{0U, 0U, 0U, 0U, 0U, 0U, 0U, 1U};
    putBytes(sStsd, box("tx3g", {0U, 0U, 0U, 0U}));
    std::vector<std::uint8_t> sHdlr(12U, 0U);
    std::memcpy(sHdlr.data() + 8U, "sbtl", 4U);
    std::vector<std::uint8_t> sMdia{};
    putBytes(sMdia, box("mdhd", mdhdV1));
    putBytes(sMdia, box("hdlr", sHdlr));
    putBytes(sMdia, box("minf", box("stbl", box("stsd", sStsd))));

    std::vector<std::uint8_t> moovBody{};
    putBytes(moovBody, box("trak", box("mdia", vMdia)));
    putBytes(moovBody, box("trak", box("mdia", aMdia)));
    putBytes(moovBody, box("trak", box("mdia", sMdia)));
    putBytes(mp4, box("moov", moovBody));

    TechInfo info{};
    ASSERT_EQ(BuiltinMediaProbe::probeBytes(mp4.data(), mp4.size(), info), ProbeError::Ok);
    EXPECT_EQ(info.videoCodec, "av01");
    EXPECT_EQ(info.videoBitDepth, 12U);
    EXPECT_EQ(info.hdrFormat, HdrFormat::DolbyVision);
    ASSERT_EQ(info.audioStreams.size(), 1U);
    EXPECT_EQ(info.audioStreams[0].channels, 6U);
    EXPECT_EQ(info.audioStreams[0].sampleRateHz, 48000U);
    ASSERT_EQ(info.subtitleStreams.size(), 1U);
    EXPECT_EQ(info.subtitleStreams[0].language, "ell");
}

TEST(BuiltinProbeEdgeTests, MkvStereoModesTypeInferenceHlgAndErrors) {
    // Track without explicit TrackType infers video from "V_" prefix; StereoMode=1 (Sbs), HLG=18.
    std::vector<std::uint8_t> colour{ebml(0x55BAULL, {18U})};
    std::vector<std::uint8_t> video{};
    putBytes(video, ebml(0xB0ULL, {0x07U, 0x80U}));
    putBytes(video, ebml(0xBAULL, {0x04U, 0x38U}));
    putBytes(video, ebml(0x54B0ULL, {0x0FU, 0x00U})); // displayWidth 3840
    putBytes(video, ebml(0x54BAULL, {0x04U, 0x38U})); // displayHeight 1080
    putBytes(video, ebml(0x53B8ULL, {1U}));           // SBS
    putBytes(video, ebml(0x55B0ULL, colour));
    std::vector<std::uint8_t> vTrack{};
    putBytes(vTrack, ebml(0x86ULL, {'V', '_', 'V', 'P', '9'}));
    putBytes(vTrack, ebml(0x23E383ULL, {0x02U, 0x7CU, 0xAEU, 0xD3U})); // ~23.976 fps
    putBytes(vTrack, ebml(0xE0ULL, video));

    // Audio inferred from "A_" prefix; BCP47 overrides legacy language.
    std::vector<std::uint8_t> aTrack{};
    putBytes(aTrack, ebml(0x86ULL, {'A', '_', 'O', 'P', 'U', 'S'}));
    putBytes(aTrack, ebml(0x22B59CULL, {'f', 'r', 'a'}));
    putBytes(aTrack, ebml(0x22B59DULL, {'d', 'e'}));
    std::vector<std::uint8_t> badSr{};
    putBeDouble(badSr, 999999.0); // > 384000 Hz ignored
    putBytes(aTrack, ebml(0xE1ULL, ebml(0xB5ULL, badSr)));

    // Subtitle inferred from "S_" prefix with explicit FlagHearingImpaired.
    std::vector<std::uint8_t> sTrack{};
    putBytes(sTrack, ebml(0x86ULL, {'S', '_', 'A', 'S', 'S'}));
    putBytes(sTrack, ebml(0x55ABULL, {1U}));

    std::vector<std::uint8_t> tracks{};
    putBytes(tracks, ebml(0xAEULL, vTrack));
    putBytes(tracks, ebml(0xAEULL, aTrack));
    putBytes(tracks, ebml(0xAEULL, sTrack));
    std::vector<std::uint8_t> mkv{0x1AU, 0x45U, 0xDFU, 0xA3U, 0x80U,
                                  0x18U, 0x53U, 0x80U, 0x67U, 0xFFU};
    putBytes(mkv, ebml(0x1654AE6BULL, tracks));

    TechInfo info{};
    ASSERT_EQ(BuiltinMediaProbe::probeBytes(mkv.data(), mkv.size(), info), ProbeError::Ok);
    EXPECT_EQ(info.videoCodec, "V_VP9");
    EXPECT_EQ(info.hdrFormat, HdrFormat::Hlg);
    EXPECT_EQ(info.stereo3D, Stereo3DFormat::Sbs);
    EXPECT_NEAR(info.aspectRatio, 3840.0 / 1080.0, 0.001);
    EXPECT_GT(info.frameRateFps, 23.0);
    ASSERT_EQ(info.audioStreams.size(), 1U);
    EXPECT_EQ(info.audioStreams[0].language, "de");
    EXPECT_EQ(info.audioStreams[0].sampleRateHz, 0U);
    ASSERT_EQ(info.subtitleStreams.size(), 1U);
    EXPECT_TRUE(info.subtitleStreams[0].isHearingImpaired);

    // Unknown-size non-Segment element -> MalformedContainer.
    const std::vector<std::uint8_t> badUnknown{
        0x1AU, 0x45U, 0xDFU, 0xA3U, 0x80U, 0xAEU, 0xFFU, 0x00U};
    EXPECT_EQ(BuiltinMediaProbe::probeBytes(badUnknown.data(), badUnknown.size(), info),
              ProbeError::MalformedContainer);

    // Depth limit > kMaxBoxDepth -> DepthLimitExceeded.
    std::vector<std::uint8_t> deep{ebml(0xB0ULL, {1U})};
    for (std::size_t i{0U}; i < 18U; ++i) {
        deep = ebml(0xE0ULL, deep);
    }
    std::vector<std::uint8_t> deepMkv{0x1AU, 0x45U, 0xDFU, 0xA3U, 0x80U};
    putBytes(deepMkv, deep);
    EXPECT_EQ(BuiltinMediaProbe::probeBytes(deepMkv.data(), deepMkv.size(), info),
              ProbeError::DepthLimitExceeded);
}

TEST(BuiltinProbeEdgeTests, FlacMp3AviFlvAsfTsAndUdfEdgeCases) {
    TechInfo info{};

    // 1. FLAC wrong blockType.
    std::vector<std::uint8_t> badFlac(42U, 0U);
    std::memcpy(badFlac.data(), "fLaC", 4U);
    badFlac[4] = 0x01U;
    badFlac[7] = 34U;
    EXPECT_EQ(BuiltinMediaProbe::probeBytes(badFlac.data(), badFlac.size(), info),
              ProbeError::MalformedContainer);

    // 2. MP3 ID3v2 invalid synchsafe MSB, valid ID3v2 with no trailing frame, and reserved header.
    const std::vector<std::uint8_t> badId3{'I', 'D', '3', 3U, 0U, 0U, 0x80U, 0U, 0U, 0U};
    EXPECT_EQ(BuiltinMediaProbe::probeBytes(badId3.data(), badId3.size(), info),
              ProbeError::MalformedContainer);
    const std::vector<std::uint8_t> emptyId3{'I', 'D', '3', 3U, 0U, 0U, 0U, 0U, 0U, 0U};
    EXPECT_EQ(BuiltinMediaProbe::probeBytes(emptyId3.data(), emptyId3.size(), info),
              ProbeError::Ok);
    EXPECT_EQ(info.container, "mp3");
    const std::vector<std::uint8_t> badMp3{0xFFU, 0xE1U, 0xFCU, 0x00U, 0U, 0U, 0U, 0U};
    EXPECT_EQ(BuiltinMediaProbe::probeBytes(badMp3.data(), badMp3.size(), info),
              ProbeError::MalformedContainer);

    // 3. AVI with AC-3 audio tag (0x2000) and truncated LIST.
    std::vector<std::uint8_t> avi{};
    putFourCc(avi, "RIFF");
    putLe32(avi, 100U);
    putFourCc(avi, "AVI ");
    putFourCc(avi, "strh");
    putLe32(avi, 8U);
    putFourCc(avi, "auds");
    putFourCc(avi, "    ");
    putFourCc(avi, "strf");
    putLe32(avi, 14U);
    putLe16(avi, 0x2000U); // AC-3
    putLe16(avi, 6U);
    putLe32(avi, 48000U);
    putLe32(avi, 48000U);
    putLe16(avi, 0U);
    ASSERT_EQ(BuiltinMediaProbe::probeBytes(avi.data(), avi.size(), info), ProbeError::Ok);
    EXPECT_EQ(info.audioCodec, "ac3");
    EXPECT_EQ(info.audioChannels, 6U);

    // 4. FLV invalid dataOffset -> MalformedContainer.
    std::vector<std::uint8_t> badFlv{'F', 'L', 'V', 0x01U, 0x05U, 0U, 0U, 0U, 1U, 0U, 0U, 0U, 0U};
    EXPECT_EQ(BuiltinMediaProbe::probeBytes(badFlv.data(), badFlv.size(), info),
              ProbeError::MalformedContainer);

    // 5. ASF with video + audio Stream Properties Objects.
    static constexpr std::array<std::uint8_t, 16U> kAsfHdr{
        0x30U, 0x26U, 0xB2U, 0x75U, 0x8EU, 0x66U, 0xCFU, 0x11U,
        0xA6U, 0xD9U, 0x00U, 0xAAU, 0x00U, 0x62U, 0xCEU, 0x6CU};
    static constexpr std::array<std::uint8_t, 16U> kStreamProps{
        0x91U, 0x07U, 0xDCU, 0xB7U, 0xB7U, 0xA9U, 0xCFU, 0x11U,
        0x8EU, 0xE6U, 0x00U, 0xC0U, 0x0CU, 0x20U, 0x53U, 0x65U};
    static constexpr std::array<std::uint8_t, 16U> kVidGuid{
        0xC0U, 0xEFU, 0x19U, 0xBCU, 0x4DU, 0x5BU, 0xCFU, 0x11U,
        0xA8U, 0xFDU, 0x00U, 0x80U, 0x5FU, 0x5CU, 0x44U, 0x2BU};
    static constexpr std::array<std::uint8_t, 16U> kAudGuid{
        0x40U, 0x9EU, 0x69U, 0xF8U, 0x4DU, 0x5BU, 0xCFU, 0x11U,
        0xA8U, 0xFDU, 0x00U, 0x80U, 0x5FU, 0x5CU, 0x44U, 0x2BU};
    std::vector<std::uint8_t> asf(kAsfHdr.begin(), kAsfHdr.end());
    putLe64(asf, 30ULL + 109ULL + 92ULL);
    putLe32(asf, 2U);
    asf.push_back(1U);
    asf.push_back(2U);
    // Video stream object (78 + 31 = 109 bytes)
    const std::size_t vs{asf.size()};
    asf.insert(asf.end(), kStreamProps.begin(), kStreamProps.end());
    putLe64(asf, 109ULL);
    asf.insert(asf.end(), kVidGuid.begin(), kVidGuid.end());
    asf.resize(vs + 109U, 0U);
    const std::uint32_t tdLenV{31U};
    std::memcpy(asf.data() + vs + 40U, &tdLenV, sizeof(tdLenV));
    const std::uint32_t vw{640U};
    const std::uint32_t vh{480U};
    std::memcpy(asf.data() + vs + 78U, &vw, sizeof(vw));
    std::memcpy(asf.data() + vs + 82U, &vh, sizeof(vh));
    std::memcpy(asf.data() + vs + 78U + 27U, "WMV3", 4U);
    // Audio stream object (78 + 14 = 92 bytes)
    const std::size_t as{asf.size()};
    asf.insert(asf.end(), kStreamProps.begin(), kStreamProps.end());
    putLe64(asf, 92ULL);
    asf.insert(asf.end(), kAudGuid.begin(), kAudGuid.end());
    asf.resize(as + 92U, 0U);
    const std::uint32_t tdLenA{14U};
    std::memcpy(asf.data() + as + 40U, &tdLenA, sizeof(tdLenA));
    const std::uint16_t ach{2U};
    const std::uint32_t asr{44100U};
    std::memcpy(asf.data() + as + 80U, &ach, sizeof(ach));
    std::memcpy(asf.data() + as + 82U, &asr, sizeof(asr));
    ASSERT_EQ(BuiltinMediaProbe::probeBytes(asf.data(), asf.size(), info), ProbeError::Ok);
    EXPECT_EQ(info.width, 640U);
    EXPECT_EQ(info.height, 480U);
    EXPECT_EQ(info.videoCodec, "WMV3");
    ASSERT_EQ(info.audioStreams.size(), 1U);
    EXPECT_EQ(info.audioStreams[0].sampleRateHz, 44100U);

    // 6. 188-byte MPEG-TS with HEVC (0x24) + AC-3 (0x81) + DTS (0x82) + E-AC-3 (0x84) + AAC (0x0F).
    std::vector<std::uint8_t> ts(188U * 3U, 0xFFU);
    ts[0] = 0x47U; ts[1] = 0x40U; ts[2] = 0x00U; ts[3] = 0x10U; ts[4] = 0x00U;
    ts[5] = 0x00U; ts[6] = 0xB0U; ts[7] = 13U;
    ts[13] = 0x00U; ts[14] = 0x01U; ts[15] = 0xE1U; ts[16] = 0x00U;
    std::uint8_t* const p1{ts.data() + 188U};
    p1[0] = 0x47U; p1[1] = 0x41U; p1[2] = 0x00U; p1[3] = 0x10U; p1[4] = 0x00U;
    p1[5] = 0x02U; p1[6] = 0xB0U; p1[7] = static_cast<std::uint8_t>(9U + 25U + 4U);
    p1[15] = 0xF0U; p1[16] = 0x00U;
    const std::array<std::uint8_t, 5U> stypes{0x24U, 0x81U, 0x82U, 0x84U, 0x0FU};
    for (std::size_t i{0U}; i < stypes.size(); ++i) {
        p1[17U + (i * 5U)] = stypes[i];
        p1[17U + (i * 5U) + 3U] = 0xF0U;
        p1[17U + (i * 5U) + 4U] = 0x00U;
    }
    ts[188U * 2U] = 0x47U;
    ASSERT_EQ(BuiltinMediaProbe::probeBytes(ts.data(), ts.size(), info), ProbeError::Ok);
    EXPECT_EQ(info.container, "ts");
    EXPECT_EQ(info.videoCodec, "hvc1");
    ASSERT_EQ(info.audioStreams.size(), 4U);

    // 7. UDF signatures.
    for (const char* sig : {"BEA01", "NSR02", "NSR03"}) {
        std::vector<std::uint8_t> udf(0x8010U, 0U);
        std::memcpy(udf.data() + 0x8001U, sig, 5U);
        ASSERT_EQ(BuiltinMediaProbe::probeBytes(udf.data(), udf.size(), info), ProbeError::Ok);
        EXPECT_EQ(info.discFormat, DiscFormat::IsoImage);
    }
}

} // namespace
