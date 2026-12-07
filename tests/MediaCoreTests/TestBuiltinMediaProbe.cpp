/// @file TestBuiltinMediaProbe.cpp
/// @brief Unit and malformed-input tests for MP4 (ISO BMFF) and MKV (EBML) BuiltinMediaProbe.

#include <cstddef>
#include <cstdint>
#include <cstring>

#include <vector>

#include <gtest/gtest.h>

#include "BuiltinMediaProbe.h"
#include "IMediaProbe.h"
#include "MediaEntities.h"

namespace {

void appendBe32(std::vector<std::uint8_t>& out, std::uint32_t val) {
    out.push_back(static_cast<std::uint8_t>((val >> 24U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((val >> 16U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((val >> 8U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>(val & 0xFFU));
}

std::vector<std::uint8_t> makeMp4Box(const char fourCc[4], const std::vector<std::uint8_t>& body) {
    std::vector<std::uint8_t> box{};
    appendBe32(box, static_cast<std::uint32_t>(8U + body.size()));
    for (std::size_t i{0U}; i < 4U; ++i) {
        box.push_back(static_cast<std::uint8_t>(fourCc[i]));
    }
    box.insert(box.end(), body.begin(), body.end());
    return box;
}

TEST(BuiltinMediaProbeTests, ParsesValidMp4DurationAndResolution) {
    // ftyp box
    const std::vector<std::uint8_t> ftyp{makeMp4Box("ftyp", {'i', 's', 'o', 'm'})};

    // mvhd v0: timescale = 1000, duration = 90000 (90s)
    std::vector<std::uint8_t> mvhdBody(20U, 0U);
    mvhdBody[14] = 0x03U;
    mvhdBody[15] = 0xE8U; // 1000
    mvhdBody[17] = 0x01U;
    mvhdBody[18] = 0x5FU;
    mvhdBody[19] = 0x90U; // 90000
    const std::vector<std::uint8_t> mvhd{makeMp4Box("mvhd", mvhdBody)};

    // tkhd v0: width = 1920 (0x0780 << 16), height = 1080 (0x0438 << 16)
    std::vector<std::uint8_t> tkhdBody(84U, 0U);
    tkhdBody[76] = 0x07U;
    tkhdBody[77] = 0x80U;
    tkhdBody[80] = 0x04U;
    tkhdBody[81] = 0x38U;
    const std::vector<std::uint8_t> tkhd{makeMp4Box("tkhd", tkhdBody)};
    const std::vector<std::uint8_t> trak{makeMp4Box("trak", tkhd)};

    std::vector<std::uint8_t> moovBody{};
    moovBody.insert(moovBody.end(), mvhd.begin(), mvhd.end());
    moovBody.insert(moovBody.end(), trak.begin(), trak.end());
    const std::vector<std::uint8_t> moov{makeMp4Box("moov", moovBody)};

    std::vector<std::uint8_t> file{};
    file.insert(file.end(), ftyp.begin(), ftyp.end());
    file.insert(file.end(), moov.begin(), moov.end());

    tfm::media::TechInfo info{};
    ASSERT_EQ(tfm::media::BuiltinMediaProbe::probeBytes(file.data(), file.size(), info),
              tfm::media::ProbeError::Ok);
    EXPECT_EQ(info.container, "mp4");
    EXPECT_EQ(info.durationMs, 90000U);
    EXPECT_EQ(info.width, 1920U);
    EXPECT_EQ(info.height, 1080U);
}

TEST(BuiltinMediaProbeTests, ParsesValidMkvEbmlHeaderAndVideoTrack) {
    // Minimal EBML header + Segment(Tracks(TrackEntry(CodecID, Video(Width, Height))))
    std::vector<std::uint8_t> mkv{
        0x1AU, 0x45U, 0xDFU, 0xA3U, 0x80U, // EBML header (size 0)
        0x18U, 0x53U, 0x80U, 0x67U, 0x9CU, // Segment (size 28)
        0x16U, 0x54U, 0xAEU, 0x6BU, 0x97U, // Tracks (size 23)
        0xAEU, 0x95U,                      // TrackEntry (size 21)
        0x86U, 0x89U,                      // CodecID (len 9: "V_MPEGH/2")
        'V', '_', 'M', 'P', 'E', 'G', 'H', '/', '2',
        0xE0U, 0x88U,                      // Video (size 8)
        0xB0U, 0x82U, 0x0FU, 0x00U,        // PixelWidth = 3840
        0xBAU, 0x82U, 0x08U, 0x70U         // PixelHeight = 2160
    };

    tfm::media::TechInfo info{};
    ASSERT_EQ(tfm::media::BuiltinMediaProbe::probeBytes(mkv.data(), mkv.size(), info),
              tfm::media::ProbeError::Ok);
    EXPECT_EQ(info.container, "mkv");
    EXPECT_EQ(info.width, 3840U);
    EXPECT_EQ(info.height, 2160U);
    EXPECT_EQ(info.videoCodec, "V_MPEGH/2");
}

TEST(BuiltinMediaProbeTests, RejectsZeroSizeBoxAndTruncatedPayloads) {
    // MP4 with invalid box size 0 (infinite-loop trap if unchecked).
    const std::vector<std::uint8_t> badMp4{
        0x00U, 0x00U, 0x00U, 0x0CU, 'f', 't', 'y', 'p', 'i', 's', 'o', 'm',
        0x00U, 0x00U, 0x00U, 0x00U, 'm', 'o', 'o', 'v'
    };
    tfm::media::TechInfo info{};
    EXPECT_EQ(tfm::media::BuiltinMediaProbe::probeBytes(badMp4.data(), badMp4.size(), info),
              tfm::media::ProbeError::MalformedContainer);

    const std::vector<std::uint8_t> unknown{0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x06U, 0x07U, 0x08U};
    EXPECT_EQ(tfm::media::BuiltinMediaProbe::probeBytes(unknown.data(), unknown.size(), info),
              tfm::media::ProbeError::UnsupportedFormat);
}

TEST(BuiltinMediaProbeTests, HandlesMp4DepthLimitExtendedSizeMkvDurationAndAudioEdges) {
    // 1. MP4 nesting depth > kMaxBoxDepth (16) -> DepthLimitExceeded.
    std::vector<std::uint8_t> nested{'x', 'y', 'z', 'w'};
    for (std::size_t i{0U}; i < 18U; ++i) {
        nested = makeMp4Box("moov", nested);
    }
    std::vector<std::uint8_t> deepMp4{makeMp4Box("ftyp", {'i', 's', 'o', 'm'})};
    deepMp4.insert(deepMp4.end(), nested.begin(), nested.end());
    tfm::media::TechInfo info{};
    EXPECT_EQ(tfm::media::BuiltinMediaProbe::probeBytes(deepMp4.data(), deepMp4.size(), info),
              tfm::media::ProbeError::DepthLimitExceeded);

    // 2. MKV with Info -> TimestampScale (1000000 ns) + float32 Duration (12500.0 -> 12500 ms).
    const float durF{12500.0F};
    std::uint32_t durBits{0U};
    std::memcpy(&durBits, &durF, sizeof(durBits));
    std::vector<std::uint8_t> mkvDur{
        0x1AU, 0x45U, 0xDFU, 0xA3U, 0x80U, // EBML header
        0x18U, 0x53U, 0x80U, 0x67U, 0x93U, // Segment (19 bytes)
        0x15U, 0x49U, 0xA9U, 0x66U, 0x8EU, // Info (14 bytes)
        0x2AU, 0xD7U, 0xB1U, 0x83U, 0x0FU, 0x42U, 0x40U, // TimestampScale = 1,000,000
        0x44U, 0x89U, 0x84U,
        static_cast<std::uint8_t>((durBits >> 24U) & 0xFFU),
        static_cast<std::uint8_t>((durBits >> 16U) & 0xFFU),
        static_cast<std::uint8_t>((durBits >> 8U) & 0xFFU),
        static_cast<std::uint8_t>(durBits & 0xFFU)
    };
    ASSERT_EQ(tfm::media::BuiltinMediaProbe::probeBytes(mkvDur.data(), mkvDur.size(), info),
              tfm::media::ProbeError::Ok);
    EXPECT_EQ(info.durationMs, 12500U);

    // 3. Truncated FLAC (< 42 bytes) and FLAC with sampleRate == 0 -> MalformedContainer.
    const std::vector<std::uint8_t> shortFlac{'f', 'L', 'a', 'C', 0x80U, 0U, 0U, 34U};
    EXPECT_EQ(tfm::media::BuiltinMediaProbe::probeBytes(shortFlac.data(), shortFlac.size(), info),
              tfm::media::ProbeError::MalformedContainer);

    std::vector<std::uint8_t> zeroSrFlac(42U, 0U);
    zeroSrFlac[0] = 'f';
    zeroSrFlac[1] = 'L';
    zeroSrFlac[2] = 'a';
    zeroSrFlac[3] = 'C';
    zeroSrFlac[7] = 34U;
    EXPECT_EQ(tfm::media::BuiltinMediaProbe::probeBytes(zeroSrFlac.data(), zeroSrFlac.size(), info),
              tfm::media::ProbeError::MalformedContainer);

    // 4. Raw MP3 sync frame without ID3v2 header (128 kbps = 0x9, 48000 Hz = 0x1, mono = 0xC0).
    const std::vector<std::uint8_t> rawMp3{
        0xFFU, 0xFBU, 0x94U, 0xC0U, 0x00U, 0x00U, 0x00U, 0x00U
    };
    ASSERT_EQ(tfm::media::BuiltinMediaProbe::probeBytes(rawMp3.data(), rawMp3.size(), info),
              tfm::media::ProbeError::Ok);
    EXPECT_EQ(info.container, "mp3");
    EXPECT_EQ(info.bitrateKbps, 128U);
    EXPECT_EQ(info.sampleRateHz, 48000U);
    EXPECT_EQ(info.audioChannels, 1U);
}

} // namespace
