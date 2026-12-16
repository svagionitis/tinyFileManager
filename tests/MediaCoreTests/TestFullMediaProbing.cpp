/// @file TestFullMediaProbing.cpp
/// @brief Unit, edge-case, zero-heap, and parser tests for full container & disc probing.
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include <array>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "BuiltinMediaProbe.h"
#include "CompositeMediaProbe.h"
#include "DiscProbeHelper.h"
#include "ExternalFfmpegProbe.h"
#include "ExternalGStreamerProbe.h"
#include "IMediaProbe.h"
#include "MediaBadgeFormatter.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MockFileSystem.h"
#include "NativeFfmpegProbe.h"
#include "NativeGStreamerProbe.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::file::FileError;
using tfm::media::BuiltinMediaProbe;
using tfm::media::CompositeMediaProbe;
using tfm::media::CompositeProbeConfig;
using tfm::media::DiscFormat;
using tfm::media::DiscProbeHelper;
using tfm::media::DiscResolution;
using tfm::media::ExternalFfmpegProbe;
using tfm::media::ExternalGStreamerProbe;
using tfm::media::HdrFormat;
using tfm::media::MediaBadgeFormatter;
using tfm::media::MediaProbeBackend;
using tfm::media::NativeFfmpegProbe;
using tfm::media::NativeGStreamerProbe;
using tfm::media::ProbeError;
using tfm::media::Stereo3DFormat;
using tfm::media::TechInfo;
using tfm::test::MockFileSystem;

void pushLe16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
}

void pushLe32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (std::size_t i{0U}; i < 4U; ++i) {
        out.push_back(static_cast<std::uint8_t>((v >> (i * 8U)) & 0xFFU));
    }
}

void pushLe64(std::vector<std::uint8_t>& out, std::uint64_t v) {
    for (std::size_t i{0U}; i < 8U; ++i) {
        out.push_back(static_cast<std::uint8_t>((v >> (i * 8U)) & 0xFFU));
    }
}

void pushBe16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>(v & 0xFFU));
}

void pushBe32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int i{3}; i >= 0; --i) {
        out.push_back(static_cast<std::uint8_t>((v >> (static_cast<unsigned>(i) * 8U)) & 0xFFU));
    }
}

void pushBeDouble(std::vector<std::uint8_t>& out, double val) {
    std::uint64_t bits{0U};
    std::memcpy(&bits, &val, sizeof(bits));
    for (int i{7}; i >= 0; --i) {
        out.push_back(static_cast<std::uint8_t>((bits >> (static_cast<unsigned>(i) * 8U)) & 0xFFU));
    }
}

void pushStr(std::vector<std::uint8_t>& out, const char* s) {
    while (*s != '\0') {
        out.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(*s++)));
    }
}

std::vector<std::uint8_t> buildMinimalM2ts(bool withMvc3d) {
    // 3 packets x 192 bytes (4-byte BDAV prefix + 188-byte TS packet): PAT, PMT, dummy sync.
    std::vector<std::uint8_t> buf(192U * 3U, 0xFFU);
    // Packet 0: PAT (PID 0x0000) -> Program 1 -> PMT PID 0x0100.
    std::uint8_t* const p0{buf.data() + 4U};
    p0[0] = 0x47U;
    p0[1] = 0x40U;
    p0[2] = 0x00U;
    p0[3] = 0x10U;
    p0[4] = 0x00U; // pointer field
    p0[5] = 0x00U; // PAT table_id
    p0[6] = 0xB0U;
    p0[7] = 13U;   // section_length (5 hdr + 4 prog + 4 crc)
    p0[13] = 0x00U;
    p0[14] = 0x01U; // program 1
    p0[15] = 0xE1U;
    p0[16] = 0x00U; // PMT PID 0x0100

    // Packet 1: PMT (PID 0x0100) -> H.264 (0x1B) + optional MVC (0x20) + TrueHD (0x83).
    std::uint8_t* const p1{buf.data() + 192U + 4U};
    p1[0] = 0x47U;
    p1[1] = 0x41U;
    p1[2] = 0x00U;
    p1[3] = 0x10U;
    p1[4] = 0x00U;
    p1[5] = 0x02U; // PMT table_id
    const std::size_t esBytes{withMvc3d ? 15U : 10U};
    p1[6] = 0xB0U;
    p1[7] = static_cast<std::uint8_t>(9U + esBytes + 4U);
    p1[15] = 0xF0U;
    p1[16] = 0x00U; // program_info_length = 0
    std::size_t off{17U};
    p1[off] = 0x1BU;
    p1[off + 3U] = 0xF0U;
    p1[off + 4U] = 0x00U;
    off += 5U;
    if (withMvc3d) {
        p1[off] = 0x20U;
        p1[off + 3U] = 0xF0U;
        p1[off + 4U] = 0x00U;
        off += 5U;
    }
    p1[off] = 0x83U; // TrueHD
    p1[off + 3U] = 0xF0U;
    p1[off + 4U] = 0x00U;

    // Packet 2: sync marker.
    buf[(192U * 2U) + 4U] = 0x47U;
    return buf;
}

TEST(TestFullMediaProbing, BuiltinParsesAviFlvWmvM2tsAndIsoHeaders) {
    // 1. AVI header with avih + vids(XVID) + auds(mp3 2ch 48kHz).
    {
        std::vector<std::uint8_t> avi{};
        pushStr(avi, "RIFF");
        pushLe32(avi, 200U);
        pushStr(avi, "AVI ");
        pushStr(avi, "avih");
        pushLe32(avi, 56U);
        pushLe32(avi, 41708U);  // ~23.976 fps
        pushLe32(avi, 250000U); // 2000 kbps
        pushLe32(avi, 0U);
        pushLe32(avi, 0U);
        pushLe32(avi, 2400U);   // totalFrames -> ~100.099s
        pushLe32(avi, 0U);
        pushLe32(avi, 2U);
        pushLe32(avi, 0U);
        pushLe32(avi, 1280U);   // width
        pushLe32(avi, 720U);    // height
        for (int i{0}; i < 4; ++i) {
            pushLe32(avi, 0U);
        }
        pushStr(avi, "strh");
        pushLe32(avi, 8U);
        pushStr(avi, "vids");
        pushStr(avi, "XVID");
        pushStr(avi, "strh");
        pushLe32(avi, 8U);
        pushStr(avi, "auds");
        pushStr(avi, "    ");
        pushStr(avi, "strf");
        pushLe32(avi, 16U);
        pushLe16(avi, 0x0055U); // MP3
        pushLe16(avi, 2U);
        pushLe32(avi, 48000U);
        pushLe32(avi, 24000U);  // 192 kbps
        pushLe32(avi, 0U);

        TechInfo info{};
        ASSERT_EQ(BuiltinMediaProbe::probeBytes(avi.data(), avi.size(), info), ProbeError::Ok);
        EXPECT_EQ(info.container, "avi");
        EXPECT_EQ(info.width, 1280U);
        EXPECT_EQ(info.height, 720U);
        EXPECT_EQ(info.videoCodec, "XVID");
        EXPECT_NEAR(info.frameRateFps, 23.976, 0.01);
        EXPECT_EQ(info.overallBitrateKbps, 2000U);
        EXPECT_EQ(info.audioCodec, "mp3");
        EXPECT_EQ(info.audioChannels, 2U);
        EXPECT_EQ(info.sampleRateHz, 48000U);
    }

    // 2. FLV header with AMF0 onMetaData tag.
    {
        std::vector<std::uint8_t> body{};
        body.push_back(0x02U);
        pushBe16(body, 10U);
        pushStr(body, "onMetaData");
        body.push_back(0x08U);
        pushBe32(body, 5U);
        auto addNum = [&](const char* k, double v) {
            const std::uint16_t kl{static_cast<std::uint16_t>(std::strlen(k))};
            pushBe16(body, kl);
            pushStr(body, k);
            body.push_back(0x00U);
            pushBeDouble(body, v);
        };
        addNum("duration", 95.5);
        addNum("width", 1920.0);
        addNum("height", 1080.0);
        addNum("framerate", 29.97);
        addNum("videodatarate", 3500.0);
        addNum("audiodatarate", 192.0);
        addNum("videocodecid", 7.0);
        addNum("audiocodecid", 10.0);
        pushBe16(body, 0U);
        body.push_back(0x09U);

        std::vector<std::uint8_t> flv{};
        pushStr(flv, "FLV");
        flv.push_back(0x01U);
        flv.push_back(0x05U);
        pushBe32(flv, 9U);
        pushBe32(flv, 0U);
        flv.push_back(18U);
        const std::uint32_t sz{static_cast<std::uint32_t>(body.size())};
        flv.push_back(static_cast<std::uint8_t>((sz >> 16U) & 0xFFU));
        flv.push_back(static_cast<std::uint8_t>((sz >> 8U) & 0xFFU));
        flv.push_back(static_cast<std::uint8_t>(sz & 0xFFU));
        for (int i{0}; i < 7; ++i) {
            flv.push_back(0U);
        }
        flv.insert(flv.end(), body.begin(), body.end());

        TechInfo info{};
        ASSERT_EQ(BuiltinMediaProbe::probeBytes(flv.data(), flv.size(), info), ProbeError::Ok);
        EXPECT_EQ(info.container, "flv");
        EXPECT_EQ(info.durationMs, 95500U);
        EXPECT_EQ(info.width, 1920U);
        EXPECT_EQ(info.height, 1080U);
        EXPECT_NEAR(info.frameRateFps, 29.97, 0.01);
        EXPECT_EQ(info.overallBitrateKbps, 3692U);
        EXPECT_EQ(info.videoCodec, "avc1");
        EXPECT_EQ(info.audioCodec, "aac");
    }

    // 3. WMV / ASF Header Object + File Properties Object.
    {
        static constexpr std::array<std::uint8_t, 16U> kAsfHdr{
            0x30U, 0x26U, 0xB2U, 0x75U, 0x8EU, 0x66U, 0xCFU, 0x11U,
            0xA6U, 0xD9U, 0x00U, 0xAAU, 0x00U, 0x62U, 0xCEU, 0x6CU};
        static constexpr std::array<std::uint8_t, 16U> kFileProps{
            0xA1U, 0xDCU, 0xABU, 0x8CU, 0x47U, 0xA9U, 0xCFU, 0x11U,
            0x8EU, 0xE4U, 0x00U, 0xC0U, 0x0CU, 0x20U, 0x53U, 0x65U};
        std::vector<std::uint8_t> wmv(kAsfHdr.begin(), kAsfHdr.end());
        pushLe64(wmv, 134ULL);
        pushLe32(wmv, 1U);
        wmv.push_back(1U);
        wmv.push_back(2U);
        const std::size_t fpStart{wmv.size()};
        wmv.insert(wmv.end(), kFileProps.begin(), kFileProps.end());
        pushLe64(wmv, 104ULL);
        wmv.resize(fpStart + 104U, 0U);
        const std::uint64_t dur100ns{600000000ULL}; // 60s
        std::memcpy(wmv.data() + fpStart + 64U, &dur100ns, sizeof(dur100ns));
        const std::uint32_t maxBr{1500000U}; // 1500 kbps
        std::memcpy(wmv.data() + fpStart + 100U, &maxBr, sizeof(maxBr));

        TechInfo info{};
        ASSERT_EQ(BuiltinMediaProbe::probeBytes(wmv.data(), wmv.size(), info), ProbeError::Ok);
        EXPECT_EQ(info.container, "wmv");
        EXPECT_EQ(info.durationMs, 60000U);
        EXPECT_EQ(info.overallBitrateKbps, 1500U);
    }

    // 4. BDAV M2TS (192-byte stride) with H.264 + MVC 3D + TrueHD.
    {
        const std::vector<std::uint8_t> m2ts{buildMinimalM2ts(true)};
        TechInfo info{};
        ASSERT_EQ(BuiltinMediaProbe::probeBytes(m2ts.data(), m2ts.size(), info), ProbeError::Ok);
        EXPECT_EQ(info.container, "m2ts");
        EXPECT_EQ(info.videoCodec, "avc1");
        EXPECT_EQ(info.stereo3D, Stereo3DFormat::Mvc);
        EXPECT_EQ(info.audioCodec, "truehd");
    }

    // 5. ISO 9660 signature at offset 0x8001.
    {
        std::vector<std::uint8_t> iso(0x8010U, 0U);
        std::memcpy(iso.data() + 0x8001U, "CD001", 5U);
        TechInfo info{};
        ASSERT_EQ(BuiltinMediaProbe::probeBytes(iso.data(), iso.size(), info), ProbeError::Ok);
        EXPECT_EQ(info.container, "iso");
        EXPECT_EQ(info.discFormat, DiscFormat::IsoImage);
    }
}

TEST(TestFullMediaProbing, ResolvesBdmvSsifAndVideoTsAndProbesThroughComposite) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/disc/Movie3D/BDMV/STREAM/SSIF"), FileError::Ok);
    const std::vector<std::uint8_t> smallM2ts(192U * 3U, 0U);
    const std::vector<std::uint8_t> mainM2ts{buildMinimalM2ts(false)};
    ASSERT_EQ(fs.writeAtomic("/disc/Movie3D/BDMV/STREAM/00001.m2ts", smallM2ts), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/disc/Movie3D/BDMV/STREAM/00002.m2ts",
                             std::vector<std::uint8_t>(mainM2ts.begin(), mainM2ts.end())),
              FileError::Ok);
    // Make 00002.m2ts larger than 00001.m2ts so resolver picks it as main stream.
    std::vector<std::uint8_t> largerM2ts{mainM2ts};
    largerM2ts.resize(192U * 4U, 0U);
    ASSERT_EQ(fs.writeAtomic("/disc/Movie3D/BDMV/STREAM/00002.m2ts", largerM2ts), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/disc/Movie3D/BDMV/STREAM/SSIF/00002.ssif", {1U, 2U}), FileError::Ok);

    DiscResolution res{};
    ASSERT_TRUE(DiscProbeHelper::resolve(fs, "/disc/Movie3D", res));
    EXPECT_EQ(res.format, DiscFormat::Bdmv);
    EXPECT_EQ(res.mainStreamPath, "/disc/Movie3D/BDMV/STREAM/00002.m2ts");
    EXPECT_TRUE(res.hasBluRay3DSsif);

    CompositeProbeConfig cfg{};
    cfg.backend = MediaProbeBackend::BuiltinOnly;
    CompositeMediaProbe probe{cfg};
    TechInfo info{};
    ASSERT_EQ(probe.probe(fs, "/disc/Movie3D", info), ProbeError::Ok);
    EXPECT_EQ(info.discFormat, DiscFormat::Bdmv);
    EXPECT_EQ(info.stereo3D, Stereo3DFormat::Mvc);
    EXPECT_EQ(info.container, "m2ts");
    EXPECT_EQ(info.audioCodec, "truehd");

    // VIDEO_TS skips menu VOBs (VIDEO_TS.VOB and VTS_01_0.VOB).
    ASSERT_EQ(fs.createDirs("/disc/DvdFilm/VIDEO_TS"), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/disc/DvdFilm/VIDEO_TS/VIDEO_TS.VOB", std::vector<std::uint8_t>(900U, 0U)),
              FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/disc/DvdFilm/VIDEO_TS/VTS_01_0.VOB", std::vector<std::uint8_t>(800U, 0U)),
              FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/disc/DvdFilm/VIDEO_TS/VTS_01_1.VOB", std::vector<std::uint8_t>(500U, 0U)),
              FileError::Ok);
    DiscResolution dvdRes{};
    ASSERT_TRUE(DiscProbeHelper::resolve(fs, "/disc/DvdFilm", dvdRes));
    EXPECT_EQ(dvdRes.format, DiscFormat::VideoTs);
    EXPECT_EQ(dvdRes.mainStreamPath, "/disc/DvdFilm/VIDEO_TS/VTS_01_1.VOB");
}

TEST(TestFullMediaProbing, ParsesFfprobeJsonAndGStreamerDiscovererFixturesAndRejectsCorrupt) {
    const std::string ffJson{
        "{"
        "\"format\":{\"format_name\":\"matroska,webm\",\"duration\":\"7200.5\",\"bit_rate\":\"18500000\"},"
        "\"streams\":["
        "  {\"codec_type\":\"video\",\"codec_name\":\"hevc\",\"width\":3840,\"height\":1608,"
        "   \"avg_frame_rate\":\"24000/1001\",\"display_aspect_ratio\":\"160:67\","
        "   \"pix_fmt\":\"yuv420p10le\",\"color_transfer\":\"smpte2084\","
        "   \"side_data_list\":[{\"side_data_type\":\"DOVI configuration record\"},"
        "                       {\"side_data_type\":\"Stereo 3D\",\"type\":\"side by side\"}]},"
        "  {\"codec_type\":\"audio\",\"codec_name\":\"truehd\",\"channels\":8,\"sample_rate\":\"48000\","
        "   \"bit_rate\":\"4200000\",\"tags\":{\"language\":\"eng\",\"title\":\"TrueHD Atmos 7.1\"},"
        "   \"disposition\":{\"default\":1,\"forced\":0}},"
        "  {\"codec_type\":\"subtitle\",\"codec_name\":\"subrip\","
        "   \"tags\":{\"language\":\"ell\",\"title\":\"Greek SDH\"},\"disposition\":{\"default\":0,\"hearing_impaired\":1}}"
        "]}"};

    TechInfo ffInfo{};
    ASSERT_TRUE(ExternalFfmpegProbe::parseFfprobeJson(ffJson, ffInfo));
    EXPECT_EQ(ffInfo.container, "matroska");
    EXPECT_EQ(ffInfo.durationMs, 7200500U);
    EXPECT_EQ(ffInfo.overallBitrateKbps, 18500U);
    EXPECT_EQ(ffInfo.videoCodec, "hevc");
    EXPECT_EQ(ffInfo.width, 3840U);
    EXPECT_EQ(ffInfo.height, 1608U);
    EXPECT_EQ(ffInfo.videoBitDepth, 10U);
    EXPECT_NEAR(ffInfo.frameRateFps, 23.976, 0.01);
    EXPECT_NEAR(ffInfo.aspectRatio, 160.0 / 67.0, 0.01);
    EXPECT_EQ(ffInfo.hdrFormat, HdrFormat::DolbyVision);
    EXPECT_EQ(ffInfo.stereo3D, Stereo3DFormat::Sbs);
    ASSERT_EQ(ffInfo.audioStreams.size(), 1U);
    EXPECT_TRUE(ffInfo.audioStreams[0].hasAtmos);
    EXPECT_EQ(ffInfo.audioStreams[0].channels, 8U);
    ASSERT_EQ(ffInfo.subtitleStreams.size(), 1U);
    EXPECT_TRUE(ffInfo.subtitleStreams[0].isHearingImpaired);

    // Corrupt / empty / oversized ffprobe JSON rejected.
    TechInfo badInfo{};
    EXPECT_FALSE(ExternalFfmpegProbe::parseFfprobeJson("", badInfo));
    EXPECT_FALSE(ExternalFfmpegProbe::parseFfprobeJson("{bad", badInfo));

    // GStreamer gst-discoverer-1.0 -v fixture.
    const std::string gstOut{
        "Topology:\n"
        "  container: video/x-matroska\n"
        "    video: video/x-h265, multiview-mode=(string)top-bottom\n"
        "      Width: 1920\n"
        "      Height: 1080\n"
        "      Depth: 10\n"
        "      Frame rate: 24000/1001\n"
        "      Pixel aspect ratio: 1/1\n"
        "      Bitrate: 12000000\n"
        "    audio: audio/x-eac3\n"
        "      Channels: 6\n"
        "      Sample rate: 48000\n"
        "      Bitrate: 640000\n"
        "      Language code: eng\n"
        "    subtitles: application/x-subtitle\n"
        "      Language code: ell\n"
        "Properties:\n"
        "  Duration: 1:30:05.250000000\n"};

    TechInfo gstInfo{};
    ASSERT_TRUE(ExternalGStreamerProbe::parseDiscovererOutput(gstOut, gstInfo));
    EXPECT_EQ(gstInfo.container, "matroska");
    EXPECT_EQ(gstInfo.durationMs, 5405250U);
    EXPECT_EQ(gstInfo.videoCodec, "h265");
    EXPECT_EQ(gstInfo.width, 1920U);
    EXPECT_EQ(gstInfo.height, 1080U);
    EXPECT_EQ(gstInfo.videoBitDepth, 10U);
    EXPECT_NEAR(gstInfo.frameRateFps, 23.976, 0.01);
    EXPECT_NEAR(gstInfo.aspectRatio, 16.0 / 9.0, 0.01);
    EXPECT_EQ(gstInfo.overallBitrateKbps, 12000U);
    EXPECT_EQ(gstInfo.stereo3D, Stereo3DFormat::Tab);
    ASSERT_EQ(gstInfo.audioStreams.size(), 1U);
    EXPECT_EQ(gstInfo.audioStreams[0].channels, 6U);
    EXPECT_EQ(gstInfo.audioStreams[0].language, "eng");
    ASSERT_EQ(gstInfo.subtitleStreams.size(), 1U);
    EXPECT_EQ(gstInfo.subtitleStreams[0].language, "ell");
    EXPECT_FALSE(ExternalGStreamerProbe::parseDiscovererOutput("", badInfo));

    // Zero-heap checks on backend slugs and 3D/disc badge labels.
    MediaProbeBackend parsed{MediaProbeBackend::Auto};
    bool ok{false};
    std::string_view s3dLbl{};
    std::string_view discLbl{};
    {
        tfm::test::ZeroHeapGuard guard{};
        ok = CompositeMediaProbe::parseProbeBackend("native-gstreamer", parsed);
        s3dLbl = MediaBadgeFormatter::stereo3DLabel(Stereo3DFormat::Mvc);
        discLbl = MediaBadgeFormatter::discLabel(DiscFormat::Bdmv);
        EXPECT_EQ(guard.allocCount(), 0U);
    }
    EXPECT_TRUE(ok);
    EXPECT_EQ(parsed, MediaProbeBackend::NativeGStreamer);
    EXPECT_EQ(s3dLbl, "3D MVC");
    EXPECT_EQ(discLbl, "BDMV");

    // Native probe stubs report backend names deterministically.
    const NativeFfmpegProbe nff{};
    const NativeGStreamerProbe ngs{};
    EXPECT_EQ(nff.backendName(), "native-ffmpeg");
    EXPECT_EQ(ngs.backendName(), "native-gstreamer");
}

} // namespace
