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
#include "MediaValueObjects.h"
#include "MockFileSystem.h"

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
    ASSERT_EQ(info.audioStreams.size(), 1U);
}

std::vector<std::uint8_t> makeEbmlElem(std::uint64_t id, const std::vector<std::uint8_t>& body) {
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
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

void appendBytes(std::vector<std::uint8_t>& dst, const std::vector<std::uint8_t>& src) {
    dst.insert(dst.end(), src.begin(), src.end());
}

TEST(BuiltinMediaProbeTests, ParsesMkvMultiTrackHdrAudioSubtitlesAndStreamCap) {
    // Video track: 4K HEVC, 10-bit, PQ (HDR10) + DolbyVision BlockAdditionMapping.
    std::vector<std::uint8_t> colourBody{};
    appendBytes(colourBody, makeEbmlElem(0x55B2ULL, {10U})); // BitsPerChannel = 10
    appendBytes(colourBody, makeEbmlElem(0x55BAULL, {16U})); // Transfer = PQ (HDR10)
    std::vector<std::uint8_t> videoBody{};
    appendBytes(videoBody, makeEbmlElem(0xB0ULL, {0x0FU, 0x00U})); // 3840
    appendBytes(videoBody, makeEbmlElem(0xBAULL, {0x08U, 0x70U})); // 2160
    appendBytes(videoBody, makeEbmlElem(0x55B0ULL, colourBody));
    const std::vector<std::uint8_t> dvMap{
        makeEbmlElem(0x41E4ULL, makeEbmlElem(0x41E7ULL, {0x64U, 0x76U, 0x63U, 0x43U}))};

    std::vector<std::uint8_t> vTrack{};
    appendBytes(vTrack, makeEbmlElem(0x83ULL, {1U}));
    appendBytes(vTrack, makeEbmlElem(0x86ULL, {'V', '_', 'M', 'P', 'E', 'G', 'H', '/', 'I', 'S', 'O', '/', 'H', 'E', 'V', 'C'}));
    appendBytes(vTrack, makeEbmlElem(0xE0ULL, videoBody));
    appendBytes(vTrack, dvMap);

    // Audio 1: TrueHD 7.1 eng (default) with "Atmos" title, 48000 Hz.
    const float sr48k{48000.0F};
    std::uint32_t srBits{0U};
    std::memcpy(&srBits, &sr48k, sizeof(srBits));
    std::vector<std::uint8_t> a1Audio{};
    appendBytes(a1Audio, makeEbmlElem(0x9FULL, {8U}));
    appendBytes(a1Audio, makeEbmlElem(0xB5ULL, {
        static_cast<std::uint8_t>((srBits >> 24U) & 0xFFU),
        static_cast<std::uint8_t>((srBits >> 16U) & 0xFFU),
        static_cast<std::uint8_t>((srBits >> 8U) & 0xFFU),
        static_cast<std::uint8_t>(srBits & 0xFFU)}));
    std::vector<std::uint8_t> a1Track{};
    appendBytes(a1Track, makeEbmlElem(0x83ULL, {2U}));
    appendBytes(a1Track, makeEbmlElem(0x86ULL, {'A', '_', 'T', 'R', 'U', 'E', 'H', 'D'}));
    appendBytes(a1Track, makeEbmlElem(0x536EULL, {'E', 'n', 'g', 'l', 'i', 's', 'h', ' ', 'A', 't', 'm', 'o', 's'}));
    appendBytes(a1Track, makeEbmlElem(0xE1ULL, a1Audio));

    // Audio 2: EAC3 5.1 ell (non-default).
    std::vector<std::uint8_t> a2Track{};
    appendBytes(a2Track, makeEbmlElem(0x83ULL, {2U}));
    appendBytes(a2Track, makeEbmlElem(0x86ULL, {'A', '_', 'E', 'A', 'C', '3'}));
    appendBytes(a2Track, makeEbmlElem(0x22B59CULL, {'e', 'l', 'l'}));
    appendBytes(a2Track, makeEbmlElem(0x88ULL, {0U}));
    appendBytes(a2Track, makeEbmlElem(0xE1ULL, makeEbmlElem(0x9FULL, {6U})));

    // Subtitle 1: PGS eng SDH; Subtitle 2: SRT ell forced.
    std::vector<std::uint8_t> s1Track{};
    appendBytes(s1Track, makeEbmlElem(0x83ULL, {17U}));
    appendBytes(s1Track, makeEbmlElem(0x86ULL, {'S', '_', 'H', 'D', 'M', 'V', '/', 'P', 'G', 'S'}));
    appendBytes(s1Track, makeEbmlElem(0x536EULL, {'E', 'n', 'g', 'l', 'i', 's', 'h', ' ', 'S', 'D', 'H'}));
    std::vector<std::uint8_t> s2Track{};
    appendBytes(s2Track, makeEbmlElem(0x83ULL, {17U}));
    appendBytes(s2Track, makeEbmlElem(0x86ULL, {'S', '_', 'T', 'E', 'X', 'T', '/', 'U', 'T', 'F', '8'}));
    appendBytes(s2Track, makeEbmlElem(0x22B59DULL, {'e', 'l'}));
    appendBytes(s2Track, makeEbmlElem(0x55AAULL, {1U}));

    std::vector<std::uint8_t> tracksBody{};
    appendBytes(tracksBody, makeEbmlElem(0xAEULL, vTrack));
    appendBytes(tracksBody, makeEbmlElem(0xAEULL, a1Track));
    appendBytes(tracksBody, makeEbmlElem(0xAEULL, a2Track));
    appendBytes(tracksBody, makeEbmlElem(0xAEULL, s1Track));
    appendBytes(tracksBody, makeEbmlElem(0xAEULL, s2Track));

    // Use unknown-size Segment (0xFF) as real streaming MKV muxers do.
    std::vector<std::uint8_t> mkv{0x1AU, 0x45U, 0xDFU, 0xA3U, 0x80U,
                                  0x18U, 0x53U, 0x80U, 0x67U, 0xFFU};
    appendBytes(mkv, makeEbmlElem(0x1654AE6BULL, tracksBody));

    tfm::media::TechInfo info{};
    ASSERT_EQ(tfm::media::BuiltinMediaProbe::probeBytes(mkv.data(), mkv.size(), info),
              tfm::media::ProbeError::Ok);
    EXPECT_EQ(info.width, 3840U);
    EXPECT_EQ(info.height, 2160U);
    EXPECT_EQ(info.videoBitDepth, 10U);
    EXPECT_EQ(info.hdrFormat, tfm::media::HdrFormat::DolbyVision);
    EXPECT_EQ(info.audioCodec, "A_TRUEHD");
    EXPECT_EQ(info.audioChannels, 8U);
    EXPECT_EQ(info.sampleRateHz, 48000U);
    ASSERT_EQ(info.audioStreams.size(), 2U);
    EXPECT_EQ(info.audioStreams[0].language, "eng");
    EXPECT_TRUE(info.audioStreams[0].hasAtmos);
    EXPECT_EQ(info.audioStreams[1].language, "ell");
    EXPECT_EQ(info.audioStreams[1].channels, 6U);
    EXPECT_FALSE(info.audioStreams[1].isDefault);
    ASSERT_EQ(info.subtitleStreams.size(), 2U);
    EXPECT_TRUE(info.subtitleStreams[0].isHearingImpaired);
    EXPECT_EQ(info.subtitleStreams[1].language, "el");
    EXPECT_TRUE(info.subtitleStreams[1].isForced);

    // Track-bomb cap: > kMaxStreamsPerKind (64) audio tracks must be capped at 64.
    std::vector<std::uint8_t> manyTracks{};
    for (std::size_t i{0U}; i < 70U; ++i) {
        appendBytes(manyTracks, makeEbmlElem(0xAEULL, a2Track));
    }
    std::vector<std::uint8_t> bomb{0x1AU, 0x45U, 0xDFU, 0xA3U, 0x80U,
                                   0x18U, 0x53U, 0x80U, 0x67U, 0xFFU};
    appendBytes(bomb, makeEbmlElem(0x1654AE6BULL, manyTracks));
    tfm::media::TechInfo capped{};
    ASSERT_EQ(tfm::media::BuiltinMediaProbe::probeBytes(bomb.data(), bomb.size(), capped),
              tfm::media::ProbeError::Ok);
    EXPECT_EQ(capped.audioStreams.size(), tfm::media::BuiltinMediaProbe::kMaxStreamsPerKind);
}

TEST(BuiltinMediaProbeTests, ParsesMp4MultiTrackHdrAndNonFaststartTailMoov) {
    // Pack ISO-639-2 language: 'e'=5, 'l'=12, 'l'=12 -> (5<<10)|(12<<5)|12 = 0x158C.
    std::vector<std::uint8_t> mdhdBody(24U, 0U);
    mdhdBody[20] = 0x15U;
    mdhdBody[21] = 0x8CU;

    // Video trak: hvc1 + hvcC(10-bit) + colr(nclx, PQ=16).
    std::vector<std::uint8_t> hvccBody(23U, 0U);
    hvccBody[17] = 0x02U; // bitDepthLumaMinus8 = 2 -> 10-bit
    std::vector<std::uint8_t> colrBody{'n', 'c', 'l', 'x', 0x00U, 0x09U, 0x00U, 0x10U, 0x00U, 0x09U};
    std::vector<std::uint8_t> hvc1Body(78U, 0U); // 86 - 8 header
    hvc1Body[24] = 0x0FU;
    hvc1Body[25] = 0x00U; // width 3840
    hvc1Body[26] = 0x08U;
    hvc1Body[27] = 0x70U; // height 2160
    appendBytes(hvc1Body, makeMp4Box("hvcC", hvccBody));
    appendBytes(hvc1Body, makeMp4Box("colr", colrBody));
    std::vector<std::uint8_t> vStsdBody{0U, 0U, 0U, 0U, 0U, 0U, 0U, 1U};
    appendBytes(vStsdBody, makeMp4Box("hvc1", hvc1Body));
    std::vector<std::uint8_t> vHdlrBody(12U, 0U);
    vHdlrBody[8] = 'v'; vHdlrBody[9] = 'i'; vHdlrBody[10] = 'd'; vHdlrBody[11] = 'e';
    std::vector<std::uint8_t> vMdiaBody{};
    appendBytes(vMdiaBody, makeMp4Box("hdlr", vHdlrBody));
    appendBytes(vMdiaBody, makeMp4Box("minf", makeMp4Box("stbl", makeMp4Box("stsd", vStsdBody))));
    const std::vector<std::uint8_t> vTrak{makeMp4Box("trak", makeMp4Box("mdia", vMdiaBody))};

    // Audio trak: ec-3 + dec3(acmod=7 -> 5 + lfe=1 -> 6ch, atmos JOC bit) + mdhd(ell).
    std::vector<std::uint8_t> dec3Body{0U, 0U, 0U, static_cast<std::uint8_t>((7U << 1U) | 1U), 0U, 1U, 0U};
    std::vector<std::uint8_t> ec3Body(28U, 0U); // 36 - 8 header
    ec3Body[16] = 0U; ec3Body[17] = 2U; // header says 2, dec3 refines to 6
    ec3Body[24] = 0xBBU; ec3Body[25] = 0x80U; // 48000 Hz
    appendBytes(ec3Body, makeMp4Box("dec3", dec3Body));
    std::vector<std::uint8_t> aStsdBody{0U, 0U, 0U, 0U, 0U, 0U, 0U, 1U};
    appendBytes(aStsdBody, makeMp4Box("ec-3", ec3Body));
    std::vector<std::uint8_t> aHdlrBody(12U, 0U);
    aHdlrBody[8] = 's'; aHdlrBody[9] = 'o'; aHdlrBody[10] = 'u'; aHdlrBody[11] = 'n';
    std::vector<std::uint8_t> aMdiaBody{};
    appendBytes(aMdiaBody, makeMp4Box("mdhd", mdhdBody));
    appendBytes(aMdiaBody, makeMp4Box("hdlr", aHdlrBody));
    appendBytes(aMdiaBody, makeMp4Box("minf", makeMp4Box("stbl", makeMp4Box("stsd", aStsdBody))));
    const std::vector<std::uint8_t> aTrak{makeMp4Box("trak", makeMp4Box("mdia", aMdiaBody))};

    // Subtitle trak: tx3g + mdhd(ell).
    std::vector<std::uint8_t> sStsdBody{0U, 0U, 0U, 0U, 0U, 0U, 0U, 1U};
    appendBytes(sStsdBody, makeMp4Box("tx3g", {0U, 0U, 0U, 0U}));
    std::vector<std::uint8_t> sHdlrBody(12U, 0U);
    sHdlrBody[8] = 's'; sHdlrBody[9] = 'u'; sHdlrBody[10] = 'b'; sHdlrBody[11] = 't';
    std::vector<std::uint8_t> sMdiaBody{};
    appendBytes(sMdiaBody, makeMp4Box("mdhd", mdhdBody));
    appendBytes(sMdiaBody, makeMp4Box("hdlr", sHdlrBody));
    appendBytes(sMdiaBody, makeMp4Box("minf", makeMp4Box("stbl", makeMp4Box("stsd", sStsdBody))));
    const std::vector<std::uint8_t> sTrak{makeMp4Box("trak", makeMp4Box("mdia", sMdiaBody))};

    std::vector<std::uint8_t> moovBody{};
    appendBytes(moovBody, vTrak);
    appendBytes(moovBody, aTrak);
    appendBytes(moovBody, sTrak);
    const std::vector<std::uint8_t> moov{makeMp4Box("moov", moovBody)};

    // Build non-faststart MP4 > 256 KiB: ftyp + 300 KiB mdat + tail moov.
    std::vector<std::uint8_t> nonFaststart{makeMp4Box("ftyp", {'i', 's', 'o', 'm'})};
    const std::vector<std::uint8_t> mdatBody(300U * 1024U, 0U);
    appendBytes(nonFaststart, makeMp4Box("mdat", mdatBody));
    appendBytes(nonFaststart, moov);

    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/movies"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/movies/demo.mp4", nonFaststart), tfm::file::FileError::Ok);

    tfm::media::BuiltinMediaProbe probe{};
    tfm::media::TechInfo info{};
    ASSERT_EQ(probe.probe(fs, "/movies/demo.mp4", info), tfm::media::ProbeError::Ok);
    EXPECT_EQ(info.container, "mp4");
    EXPECT_EQ(info.width, 3840U);
    EXPECT_EQ(info.height, 2160U);
    EXPECT_EQ(info.videoCodec, "hvc1");
    EXPECT_EQ(info.videoBitDepth, 10U);
    EXPECT_EQ(info.hdrFormat, tfm::media::HdrFormat::Hdr10);
    ASSERT_EQ(info.audioStreams.size(), 1U);
    EXPECT_EQ(info.audioStreams[0].codec, "ec-3");
    EXPECT_EQ(info.audioStreams[0].channels, 6U);
    EXPECT_EQ(info.audioStreams[0].sampleRateHz, 48000U);
    EXPECT_EQ(info.audioStreams[0].language, "ell");
    EXPECT_TRUE(info.audioStreams[0].hasAtmos);
    ASSERT_EQ(info.subtitleStreams.size(), 1U);
    EXPECT_EQ(info.subtitleStreams[0].codec, "tx3g");
    EXPECT_EQ(info.subtitleStreams[0].language, "ell");
}

} // namespace
