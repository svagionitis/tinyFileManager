/// @file TestStillFrameGrabber.cpp
/// @brief Unit, edge-case, zero-heap, and security tests for 4-backend StillFrameGrabber.
#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "CancelToken.h"
#include "FileTypes.h"
#include "MockFileSystem.h"
#include "StillFrameGrabber.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::file::CancelSource;
using tfm::file::CancelToken;
using tfm::file::FileError;
using tfm::media::StillCollisionPolicy;
using tfm::media::StillFrameGrabber;
using tfm::media::StillGrabBackend;
using tfm::media::StillGrabError;
using tfm::media::StillGrabOpts;
using tfm::media::StillGrabResult;
using tfm::media::StillImageFormat;
using tfm::test::MockFileSystem;

TEST(TestStillFrameGrabber, ZeroHeapHelpersScaleSniffScoreAndValidatePaths) {
    std::uint32_t outW{0U};
    std::uint32_t outH{0U};
    bool okScale{false};
    bool okNoUpscale{false};
    std::uint32_t noUpW{0U};
    std::uint32_t noUpH{0U};

    const std::uint8_t jpgMagic[4]{0xFFU, 0xD8U, 0xFFU, 0xE0U};
    const std::uint8_t pngMagic[8]{0x89U, 0x50U, 0x4EU, 0x47U, 0x0DU, 0x0AU, 0x1AU, 0x0AU};
    StillImageFormat fJpg{StillImageFormat::Png};
    StillImageFormat fPng{StillImageFormat::Jpeg};
    bool okJpg{false};
    bool okPng{false};
    bool badSniff{true};

    const std::uint8_t gray[4]{0U, 200U, 0U, 200U};
    double mean{0.0};
    double sd{0.0};
    bool okScore{false};

    bool safeOk{false};
    bool safeTrav{true};
    StillGrabBackend parsedBk{StillGrabBackend::Auto};
    bool bkOk{false};
    std::string_view bkSlug{};

    {
        tfm::test::ZeroHeapGuard guard{};
        okScale = StillFrameGrabber::computeScaledDims(3840U, 2160U, 1280U, 720U, outW, outH);
        okNoUpscale = StillFrameGrabber::computeScaledDims(640U, 360U, 1280U, 720U, noUpW, noUpH);
        okJpg = StillFrameGrabber::sniffImageFormat(jpgMagic, sizeof(jpgMagic), fJpg);
        okPng = StillFrameGrabber::sniffImageFormat(pngMagic, sizeof(pngMagic), fPng);
        badSniff = StillFrameGrabber::sniffImageFormat(gray, sizeof(gray), fJpg);
        okScore = StillFrameGrabber::scoreFrameLuma(gray, 2U, 2U, mean, sd);
        safeOk = StillFrameGrabber::isSafeOutputPath("/media/Movie/fanart.jpg");
        safeTrav = StillFrameGrabber::isSafeOutputPath("/media/../etc/passwd.jpg");
        bkOk = StillFrameGrabber::parseStillBackend("gstreamer-cli", parsedBk);
        bkSlug = StillFrameGrabber::stillBackendName(StillGrabBackend::NativeFfmpeg);
        EXPECT_EQ(guard.allocCount(), 0U);
    }

    EXPECT_TRUE(okScale);
    EXPECT_EQ(outW, 1280U);
    EXPECT_EQ(outH, 720U);
    EXPECT_TRUE(okNoUpscale);
    EXPECT_EQ(noUpW, 640U);
    EXPECT_EQ(noUpH, 360U);
    EXPECT_TRUE(okJpg);
    EXPECT_EQ(fJpg, StillImageFormat::Jpeg);
    EXPECT_TRUE(okPng);
    EXPECT_EQ(fPng, StillImageFormat::Png);
    EXPECT_FALSE(badSniff);
    EXPECT_TRUE(okScore);
    EXPECT_NEAR(mean, 100.0, 1e-6);
    EXPECT_NEAR(sd, 100.0, 1e-6);
    EXPECT_TRUE(safeOk);
    EXPECT_FALSE(safeTrav);
    EXPECT_TRUE(bkOk);
    EXPECT_EQ(parsedBk, StillGrabBackend::ExternalGStreamer);
    EXPECT_EQ(bkSlug, "native-ffmpeg");

    // Boundary checks: zero dimensions & NUL path.
    EXPECT_FALSE(StillFrameGrabber::computeScaledDims(0U, 720U, 1280U, 720U, outW, outH));
    EXPECT_FALSE(StillFrameGrabber::scoreFrameLuma(nullptr, 2U, 2U, mean, sd));
    EXPECT_FALSE(StillFrameGrabber::isSafeOutputPath(""));
    const std::string nulPath{"/out/a\0b.jpg", 12U};
    EXPECT_FALSE(StillFrameGrabber::isSafeOutputPath(nulPath));
}

TEST(TestStillFrameGrabber, ExtractsFirstCompleteJpegAndPngFromMultiFrameStream) {
    // 1. Concatenated 2-frame JPEG stream (as emitted by gst-launch-1.0 jpegenc ! fdsink).
    const std::vector<std::uint8_t> twoJpegs{
        0xFFU, 0xD8U, 0xFFU, 0xE0U, 0x11U, 0x22U, 0xFFU, 0xD9U,
        0xFFU, 0xD8U, 0xFFU, 0xE0U, 0x33U, 0x44U, 0xFFU, 0xD9U};
    std::vector<std::uint8_t> firstJpg{};
    ASSERT_TRUE(StillFrameGrabber::extractFirstImage(
        twoJpegs.data(), twoJpegs.size(), StillImageFormat::Jpeg, firstJpg));
    ASSERT_EQ(firstJpg.size(), 8U);
    EXPECT_EQ(firstJpg[6U], 0xFFU);
    EXPECT_EQ(firstJpg[7U], 0xD9U);

    // Truncated JPEG (missing EOI FF D9) fails cleanly.
    const std::vector<std::uint8_t> truncJpg{0xFFU, 0xD8U, 0xFFU, 0xE0U, 0x11U, 0x22U};
    EXPECT_FALSE(StillFrameGrabber::extractFirstImage(
        truncJpg.data(), truncJpg.size(), StillImageFormat::Jpeg, firstJpg));

    // 2. Concatenated PNG with IEND + trailing second frame bytes.
    const std::vector<std::uint8_t> pngStream{
        0x89U, 0x50U, 0x4EU, 0x47U, 0x0DU, 0x0AU, 0x1AU, 0x0AU,
        0x00U, 0x00U, 0x00U, 0x02U, 'I', 'H', 'D', 'R', 0xAAU, 0xBBU, 0x01U, 0x02U, 0x03U, 0x04U,
        0x00U, 0x00U, 0x00U, 0x00U, 'I', 'E', 'N', 'D', 0xAEU, 0x42U, 0x60U, 0x82U,
        0x89U, 0x50U, 0x4EU, 0x47U};
    std::vector<std::uint8_t> firstPng{};
    ASSERT_TRUE(StillFrameGrabber::extractFirstImage(
        pngStream.data(), pngStream.size(), StillImageFormat::Png, firstPng));
    EXPECT_EQ(firstPng.size(), 34U);

    // Truncated PNG (missing IEND) fails cleanly.
    EXPECT_FALSE(StillFrameGrabber::extractFirstImage(
        pngStream.data(), 24U, StillImageFormat::Png, firstPng));
}

TEST(TestStillFrameGrabber, EnforcesTimestampClampingCollisionTraversalCancellationAndBackends) {
    // Timestamp clamping: count=0 -> 1 (midpoint), count=3 -> [15%, 50%, 85%], count=100 -> 20.
    const auto ts1{StillFrameGrabber::planStillTimestamps(100000ULL, 0U)};
    ASSERT_EQ(ts1.size(), 1U);
    EXPECT_EQ(ts1[0U], 50000ULL);

    const auto ts3{StillFrameGrabber::planStillTimestamps(100000ULL, 3U)};
    ASSERT_EQ(ts3.size(), 3U);
    EXPECT_EQ(ts3[0U], 15000ULL);
    EXPECT_EQ(ts3[1U], 50000ULL);
    EXPECT_EQ(ts3[2U], 85000ULL);

    EXPECT_EQ(StillFrameGrabber::planStillTimestamps(100000ULL, 100U).size(),
              StillFrameGrabber::kMaxBatchCount);
    EXPECT_EQ(StillFrameGrabber::planStillTimestamps(500ULL, 2U)[0U], 0ULL);

    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/vid"), FileError::Ok);
    ASSERT_EQ(fs.createDirs("/out"), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/vid/ep01.mkv", {1U, 2U, 3U}), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/out/existing.jpg", {0xFFU, 0xD8U, 0xFFU}), FileError::Ok);

    StillGrabOpts opts{};
    StillGrabResult res{};
    CancelToken live{};

    // Path traversal rejected before touching filesystem.
    EXPECT_EQ(StillFrameGrabber::grabStill(fs, "/vid/ep01.mkv", 1000U, "/out/../evil.jpg", opts, live, res),
              StillGrabError::InvalidPath);

    // Batch traversal stem rejected cleanly.
    std::vector<StillGrabResult> batchRes{};
    EXPECT_EQ(StillFrameGrabber::grabBatch(fs, "/vid/ep01.mkv", 100000U, 2U, "/out", "../bad", opts, live, batchRes),
              StillGrabError::InvalidPath);

    // SkipExisting preserves existing image without invoking any backend.
    opts.collision = StillCollisionPolicy::SkipExisting;
    EXPECT_EQ(StillFrameGrabber::grabStill(fs, "/vid/ep01.mkv", 1000U, "/out/existing.jpg", opts, live, res),
              StillGrabError::SkippedExisting);

    // Pre-canceled token aborts immediately.
    CancelSource cs{};
    cs.cancel();
    opts.collision = StillCollisionPolicy::Overwrite;
    EXPECT_EQ(StillFrameGrabber::grabStill(fs, "/vid/ep01.mkv", 1000U, "/out/new.jpg", opts, cs.token(), res),
              StillGrabError::Canceled);

    // Missing source video returns IoError.
    EXPECT_EQ(StillFrameGrabber::grabStill(fs, "/vid/missing.mkv", 1000U, "/out/new.jpg", opts, live, res),
              StillGrabError::IoError);

    // Unavailable explicit CLI binaries return Unavailable deterministically.
    opts.backend = StillGrabBackend::ExternalFfmpeg;
    opts.ffmpegBinary = "tfm_nonexistent_ffmpeg_still_xyz";
    EXPECT_EQ(StillFrameGrabber::grabStill(fs, "/vid/ep01.mkv", 1000U, "/out/new.jpg", opts, live, res),
              StillGrabError::Unavailable);

    opts.backend = StillGrabBackend::ExternalGStreamer;
    opts.gstLaunchBinary = "tfm_nonexistent_gst_still_xyz";
    EXPECT_EQ(StillFrameGrabber::grabStill(fs, "/vid/ep01.mkv", 1000U, "/out/new.jpg", opts, live, res),
              StillGrabError::Unavailable);
}

} // namespace
