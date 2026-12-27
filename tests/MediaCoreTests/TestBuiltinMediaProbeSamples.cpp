/// @file TestBuiltinMediaProbeSamples.cpp
/// @brief Integration tests probing real ffmpeg-generated sample videos via LocalFileSystem.

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include "BuiltinMediaProbe.h"
#include "IMediaProbe.h"
#include "LocalFileSystem.h"
#include "MediaEntities.h"

namespace {

#ifndef TFM_SAMPLE_VIDEOS_DIR
#error "TFM_SAMPLE_VIDEOS_DIR must be defined by CMakeLists.txt"
#endif

using tfm::media::BuiltinMediaProbe;
using tfm::media::ProbeError;
using tfm::media::TechInfo;

std::string samplePath(std::string_view fileName) {
    std::string path{TFM_SAMPLE_VIDEOS_DIR};
    path.push_back('/');
    path.append(fileName);
    return path;
}

TEST(BuiltinProbeSamples, ProbesFaststartAndTailMoovMp4Consistently) {
    tfm::file::LocalFileSystem fs{};
    BuiltinMediaProbe probe{};

    TechInfo fast{};
    TechInfo tail{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s.mp4"), fast), ProbeError::Ok);
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s_nofaststart.mp4"), tail), ProbeError::Ok);

    for (const TechInfo* info : {&fast, &tail}) {
        EXPECT_EQ(info->container, "mp4");
        EXPECT_EQ(info->width, 320U);
        EXPECT_EQ(info->height, 240U);
        EXPECT_GE(info->durationMs, 9500U);
        EXPECT_LE(info->durationMs, 10500U);
        EXPECT_EQ(info->videoCodec, "avc1");
        EXPECT_EQ(info->audioCodec, "mp4a");
        EXPECT_EQ(info->audioChannels, 2U);
        EXPECT_EQ(info->sampleRateHz, 48000U);
        EXPECT_NEAR(info->aspectRatio, 320.0 / 240.0, 0.01);
        ASSERT_EQ(info->audioStreams.size(), 1U);
        EXPECT_EQ(info->audioStreams[0U].language, "eng");
    }

    EXPECT_EQ(fast.durationMs, tail.durationMs);
    EXPECT_EQ(fast.width, tail.width);
    EXPECT_EQ(fast.height, tail.height);
}

TEST(BuiltinProbeSamples, ProbesRealHevcAc3Mkv) {
    tfm::file::LocalFileSystem fs{};
    BuiltinMediaProbe probe{};
    TechInfo info{};

    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s.mkv"), info), ProbeError::Ok);
    EXPECT_EQ(info.container, "mkv");
    EXPECT_EQ(info.width, 320U);
    EXPECT_EQ(info.height, 240U);
    EXPECT_GE(info.durationMs, 9500U);
    EXPECT_LE(info.durationMs, 10500U);
    EXPECT_EQ(info.videoCodec, "V_MPEGH/ISO/HEVC");
    EXPECT_EQ(info.audioCodec, "A_AC3");
    EXPECT_EQ(info.audioChannels, 2U);
    EXPECT_EQ(info.sampleRateHz, 48000U);
    EXPECT_NEAR(info.aspectRatio, 320.0 / 240.0, 0.01);
    ASSERT_EQ(info.audioStreams.size(), 1U);
    EXPECT_EQ(info.audioStreams[0U].language, "eng");
}

TEST(BuiltinProbeSamples, ProbesRealXvidMp3Avi) {
    tfm::file::LocalFileSystem fs{};
    BuiltinMediaProbe probe{};
    TechInfo info{};

    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s.avi"), info), ProbeError::Ok);
    EXPECT_EQ(info.container, "avi");
    EXPECT_EQ(info.width, 320U);
    EXPECT_EQ(info.height, 240U);
    EXPECT_GE(info.durationMs, 9500U);
    EXPECT_LE(info.durationMs, 10500U);
    EXPECT_EQ(info.videoCodec, "XVID");
    EXPECT_EQ(info.audioCodec, "mp3");
    EXPECT_EQ(info.audioChannels, 2U);
    EXPECT_EQ(info.sampleRateHz, 44100U);
    EXPECT_NEAR(info.frameRateFps, 10.0, 0.1);
}

TEST(BuiltinProbeSamples, ProbesRealMpegTsPatPmt) {
    tfm::file::LocalFileSystem fs{};
    BuiltinMediaProbe probe{};
    TechInfo info{};

    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s.ts"), info), ProbeError::Ok);
    EXPECT_EQ(info.container, "ts");
    EXPECT_EQ(info.videoCodec, "avc1");
    EXPECT_EQ(info.audioCodec, "aac");
    ASSERT_EQ(info.audioStreams.size(), 1U);
    EXPECT_EQ(info.audioStreams[0U].codec, "aac");
}

TEST(BuiltinProbeSamples, MissingFixtureFileReturnsIoError) {
    tfm::file::LocalFileSystem fs{};
    BuiltinMediaProbe probe{};
    TechInfo info{};

    EXPECT_EQ(probe.probe(fs, samplePath("does_not_exist.mp4"), info), ProbeError::IoError);
}

} // namespace
