/// @file TestAspectRatioDetector.cpp
/// @brief Unit, edge-case, zero-heap, and MC/DC tests for 4-backend AspectRatioDetector.
#include <cstddef>
#include <cstdint>

#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "AspectRatioDetector.h"
#include "CancelToken.h"
#include "FileTypes.h"
#include "MediaEntities.h"
#include "MockFileSystem.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::file::CancelSource;
using tfm::file::CancelToken;
using tfm::file::FileError;
using tfm::media::AspectDetectBackend;
using tfm::media::AspectDetectError;
using tfm::media::AspectDetectMode;
using tfm::media::AspectDetectOpts;
using tfm::media::AspectRatioDetector;
using tfm::media::AspectRatioResult;
using tfm::media::CropRect;
using tfm::media::TechInfo;
using tfm::test::MockFileSystem;

TEST(TestAspectRatioDetector, ParsesFfmpegCropDetectLogAndIgnoresMalformedLines) {
    const std::string stderrLog{
        "[Parsed_cropdetect_0 @ 000001] x1:0 x2:1919 y1:138 y2:941 w:1920 h:800 x:0 y:140 pts:100 crop=1920:800:0:140\n"
        "[Parsed_cropdetect_0 @ 000001] x1:0 x2:1919 y1:140 y2:939 w:1920 h:800 x:0 y:140 pts:200 crop=1920:800:0:140\n"
        "[Parsed_cropdetect_0 @ 000001] dark frame crop=16:16:0:0\n"
        "garbage crop=abc:def:0:0\n"
        "truncated crop=1920:800\n"
        "zero crop=0:800:0:140\n"
        "negative crop=-10:800:0:140\n"};

    std::vector<CropRect> samples{};
    const std::size_t parsed{AspectRatioDetector::parseCropDetectLog(stderrLog, samples)};
    ASSERT_EQ(parsed, 3U);
    EXPECT_EQ(samples[0U].width, 1920U);
    EXPECT_EQ(samples[0U].height, 800U);
    EXPECT_EQ(samples[0U].x, 0U);
    EXPECT_EQ(samples[0U].y, 140U);

    // Aggregate rejects the 16x16 dark frame (< 10% area) and snaps 1920/800 = 2.40 -> 2.40:1.
    AspectRatioResult res{};
    ASSERT_EQ(AspectRatioDetector::aggregateSamples(samples, 1920U, 1080U, 1.0, 0.03, res),
              AspectDetectError::Ok);
    EXPECT_EQ(res.samplesCollected, 3U);
    EXPECT_EQ(res.validSamples, 2U);
    EXPECT_TRUE(res.hasLetterbox);
    EXPECT_FALSE(res.hasPillarbox);
    EXPECT_FALSE(res.isVariableAspect);
    EXPECT_NEAR(res.rawAspectRatio, 2.40, 0.001);
    EXPECT_DOUBLE_EQ(res.snappedAspectRatio, 2.40);
    EXPECT_EQ(res.aspectLabel, "2.40:1");

    // Empty and oversized logs rejected cleanly.
    std::vector<CropRect> emptyOut{};
    EXPECT_EQ(AspectRatioDetector::parseCropDetectLog("", emptyOut), 0U);
    const std::string huge(AspectRatioDetector::kMaxLogBytes + 16U, ' ');
    EXPECT_EQ(AspectRatioDetector::parseCropDetectLog(huge, emptyOut), 0U);
}

TEST(TestAspectRatioDetector, ScansLumaFramesAndGStreamerRawGrayStreamZeroHeap) {
    // 1. 160x90 frame with 2.39:1 letterbox bars (active rows [12..77] -> height 66, 160/66 = 2.424).
    std::vector<std::uint8_t> letterbox(160U * 90U, 16U); // luma 16 <= limit 24 (black bar)
    for (std::uint32_t y{12U}; y < 78U; ++y) {
        for (std::uint32_t x{0U}; x < 160U; ++x) {
            letterbox[(y * 160U) + x] = 180U;
        }
    }

    CropRect crop{};
    bool ok{false};
    {
        tfm::test::ZeroHeapGuard guard{};
        ok = AspectRatioDetector::scanLumaFrame(letterbox.data(), 160U, 90U, 24U, 2U, crop);
        EXPECT_EQ(guard.allocCount(), 0U);
    }
    ASSERT_TRUE(ok);
    EXPECT_EQ(crop.x, 0U);
    EXPECT_EQ(crop.y, 12U);
    EXPECT_EQ(crop.width, 160U);
    EXPECT_EQ(crop.height, 66U);

    // 2. All-black frame and nullptr/zero-dim return false.
    const std::vector<std::uint8_t> allBlack(160U * 90U, 10U);
    EXPECT_FALSE(AspectRatioDetector::scanLumaFrame(allBlack.data(), 160U, 90U, 24U, 2U, crop));
    EXPECT_FALSE(AspectRatioDetector::scanLumaFrame(nullptr, 160U, 90U, 24U, 2U, crop));
    EXPECT_FALSE(AspectRatioDetector::scanLumaFrame(letterbox.data(), 0U, 90U, 24U, 2U, crop));

    // 3. Multi-frame packed GRAY8 stream (as emitted by ExternalGStreamer gst-launch-1.0 fdsink)
    //    with 1 black frame + 2 letterboxed frames, scaled to 1920x1080.
    std::vector<std::uint8_t> packed{};
    packed.insert(packed.end(), allBlack.begin(), allBlack.end());
    packed.insert(packed.end(), letterbox.begin(), letterbox.end());
    packed.insert(packed.end(), letterbox.begin(), letterbox.end());

    std::vector<CropRect> gstSamples{};
    const std::size_t added{AspectRatioDetector::scanRawGrayFrames(
        packed.data(), packed.size(), 160U, 90U, 1920U, 1080U, 24U, 2U, gstSamples)};
    ASSERT_EQ(added, 2U);
    EXPECT_EQ(gstSamples[0U].width, 1920U);
    EXPECT_EQ(gstSamples[0U].height, 792U);
}

TEST(TestAspectRatioDetector, SnapsCinemaRatiosDetectsPillarboxSarAndImaxVariableAspect) {
    // 1. Zero-heap cinema ratio snapping & backend slug round-trips.
    std::string_view lbl1{};
    std::string_view lbl2{};
    std::string_view lblNone{};
    double snap1{0.0};
    double snap2{0.0};
    double snapNone{0.0};
    double snapNan{0.0};
    AspectDetectBackend parsedBk{AspectDetectBackend::Auto};
    bool bkOk{false};
    std::string_view bkName{};
    {
        tfm::test::ZeroHeapGuard guard{};
        snap1 = AspectRatioDetector::snapAspectRatio(2.38, 0.03, lbl1);
        snap2 = AspectRatioDetector::snapAspectRatio(1.7777, 0.03, lbl2);
        snapNone = AspectRatioDetector::snapAspectRatio(1.50, 0.03, lblNone);
        snapNan = AspectRatioDetector::snapAspectRatio(
            std::numeric_limits<double>::quiet_NaN(), 0.03, lblNone);
        bkOk = AspectRatioDetector::parseAspectBackend("gstreamer-cli", parsedBk);
        bkName = AspectRatioDetector::aspectBackendName(AspectDetectBackend::NativeGStreamer);
        EXPECT_EQ(guard.allocCount(), 0U);
    }
    EXPECT_DOUBLE_EQ(snap1, 2.39);
    EXPECT_EQ(lbl1, "2.39:1");
    EXPECT_DOUBLE_EQ(snap2, 1.78);
    EXPECT_EQ(lbl2, "1.78:1");
    EXPECT_DOUBLE_EQ(snapNone, 1.50);
    EXPECT_TRUE(lblNone.empty());
    EXPECT_DOUBLE_EQ(snapNan, 0.0);
    EXPECT_TRUE(bkOk);
    EXPECT_EQ(parsedBk, AspectDetectBackend::ExternalGStreamer);
    EXPECT_EQ(bkName, "native-gstreamer");

    // 2. Pillarbox 4:3 inside 1920x1080.
    const std::vector<CropRect> pillar{
        CropRect{240U, 0U, 1440U, 1080U},
        CropRect{240U, 0U, 1440U, 1080U}};
    AspectRatioResult pilRes{};
    ASSERT_EQ(AspectRatioDetector::aggregateSamples(pillar, 1920U, 1080U, 1.0, 0.03, pilRes),
              AspectDetectError::Ok);
    EXPECT_TRUE(pilRes.hasPillarbox);
    EXPECT_FALSE(pilRes.hasLetterbox);
    EXPECT_DOUBLE_EQ(pilRes.snappedAspectRatio, 1.33);
    EXPECT_EQ(pilRes.aspectLabel, "1.33:1");

    // 3. Anamorphic DVD 720x480 with SAR 32/27 -> 16:9 (1.78:1).
    const std::vector<CropRect> dvd{CropRect{0U, 0U, 720U, 480U}};
    AspectRatioResult dvdRes{};
    ASSERT_EQ(AspectRatioDetector::aggregateSamples(dvd, 720U, 480U, 32.0 / 27.0, 0.03, dvdRes),
              AspectDetectError::Ok);
    EXPECT_DOUBLE_EQ(dvdRes.snappedAspectRatio, 1.78);
    EXPECT_EQ(dvdRes.aspectLabel, "1.78:1");

    // 4. IMAX variable aspect ratio (3 scope frames + 3 full-frame 16:9 frames).
    const std::vector<CropRect> imax{
        CropRect{0U, 140U, 1920U, 800U},
        CropRect{0U, 140U, 1920U, 800U},
        CropRect{0U, 140U, 1920U, 800U},
        CropRect{0U, 0U, 1920U, 1080U},
        CropRect{0U, 0U, 1920U, 1080U},
        CropRect{0U, 0U, 1920U, 1080U}};
    AspectRatioResult imaxRes{};
    ASSERT_EQ(AspectRatioDetector::aggregateSamples(imax, 1920U, 1080U, 1.0, 0.03, imaxRes),
              AspectDetectError::Ok);
    EXPECT_TRUE(imaxRes.isVariableAspect);

    // 5. Timestamp planner density & short-duration edge case.
    EXPECT_EQ(AspectRatioDetector::planTimestamps(100000ULL, AspectDetectMode::Fast).size(), 3U);
    EXPECT_EQ(AspectRatioDetector::planTimestamps(100000ULL, AspectDetectMode::Balanced).size(), 5U);
    EXPECT_EQ(AspectRatioDetector::planTimestamps(100000ULL, AspectDetectMode::Thorough).size(), 9U);
    EXPECT_EQ(AspectRatioDetector::planTimestamps(500ULL, AspectDetectMode::Balanced).size(), 1U);

    // 6. Cancellation, missing file, and unavailable binary guards.
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/vid"), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/vid/movie.mkv", {1U, 2U, 3U}), FileError::Ok);
    TechInfo ti{};
    ti.durationMs = 120000ULL;
    ti.width = 1920U;
    ti.height = 1080U;

    CancelSource cs{};
    cs.cancel();
    AspectDetectOpts opts{};
    AspectRatioResult res{};
    EXPECT_EQ(AspectRatioDetector::detect(fs, "/vid/movie.mkv", ti, opts, cs.token(), res),
              AspectDetectError::Canceled);

    CancelToken live{};
    EXPECT_EQ(AspectRatioDetector::detect(fs, "/vid/missing.mkv", ti, opts, live, res),
              AspectDetectError::IoError);

    opts.backend = AspectDetectBackend::ExternalFfmpeg;
    opts.ffmpegBinary = "tfm_nonexistent_ffmpeg_bin_xyz";
    EXPECT_EQ(AspectRatioDetector::detect(fs, "/vid/movie.mkv", ti, opts, live, res),
              AspectDetectError::Unavailable);

    opts.backend = AspectDetectBackend::ExternalGStreamer;
    opts.gstLaunchBinary = "tfm_nonexistent_gst_bin_xyz";
    EXPECT_EQ(AspectRatioDetector::detect(fs, "/vid/movie.mkv", ti, opts, live, res),
              AspectDetectError::Unavailable);
}

} // namespace
