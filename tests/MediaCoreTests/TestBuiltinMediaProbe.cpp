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

} // namespace
