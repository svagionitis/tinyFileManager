/// @file TestPerceptualHashZeroHeap.cpp
/// @brief Zero-heap (CERT ERR55-CPP), synthetic media, and MC/DC tests for PerceptualHash.

#include <cmath>
#include <cstddef>
#include <cstdint>

#include <array>
#include <vector>

#include <gtest/gtest.h>

#include "PerceptualHash.h"
#include "ZeroHeapGuard.h"

namespace {

constexpr double kTwoPi{6.28318530717958647692};

std::vector<std::uint8_t> makeSceneFrame(std::uint32_t width,
                                         std::uint32_t height,
                                         int variant,
                                         int brightnessOffset,
                                         int quantStep) {
    std::vector<std::uint8_t> img(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0U);
    for (std::uint32_t y{0U}; y < height; ++y) {
        const double ny{static_cast<double>(y) / static_cast<double>(height)};
        for (std::uint32_t x{0U}; x < width; ++x) {
            const double nx{static_cast<double>(x) / static_cast<double>(width)};
            double v{0.0};
            if (variant == 0) {
                // Smooth landscape-like low-frequency scene (horizon + sun + diagonal slope).
                v = 110.0 + (60.0 * std::sin(nx * 3.1)) + (45.0 * std::cos(ny * 4.2)) +
                    (30.0 * std::sin((nx + ny) * 5.0));
                if ((nx > 0.65) && (ny < 0.35)) {
                    v += 55.0;
                }
            } else {
                // Distinct inverted checkerboard/vertical-bars scene.
                v = 128.0 - (70.0 * std::cos(nx * 8.5)) + (55.0 * std::sin(ny * 7.3));
                if ((nx < 0.40) && (ny > 0.55)) {
                    v -= 60.0;
                }
            }

            int px{static_cast<int>(std::lround(v)) + brightnessOffset};
            if (quantStep > 1) {
                px = (px / quantStep) * quantStep;
            }
            if (px < 0) {
                px = 0;
            }
            if (px > 255) {
                px = 255;
            }
            img[(static_cast<std::size_t>(y) * width) + x] = static_cast<std::uint8_t>(px);
        }
    }
    return img;
}

std::vector<std::int16_t> makeSynthTrack(std::size_t sampleCount,
                                         int melodyId,
                                         double gain,
                                         std::size_t leadingSilenceSamples,
                                         int quantStep) {
    std::vector<std::int16_t> pcm(leadingSilenceSamples + sampleCount, 0);
    constexpr std::array<double, 8U> kNotesA{330.0, 440.0, 523.25, 659.25, 587.33, 493.88, 392.0, 783.99};
    constexpr std::array<double, 8U> kNotesB{740.0, 370.0, 622.25, 415.30, 880.0, 349.23, 554.37, 466.16};
    const auto& notes{(melodyId == 0) ? kNotesA : kNotesB};

    for (std::size_t i{0U}; i < sampleCount; ++i) {
        const double t{static_cast<double>(i) / static_cast<double>(tfm::media::kAudioSampleRateHz)};
        const std::size_t noteIdx{(i / 5512U) % notes.size()};
        const double f0{notes[noteIdx]};
        const double env{0.55 + (0.45 * std::sin(kTwoPi * 2.1 * t))};
        double wave{0.0};
        // Rich harmonic series spanning 300..2000 Hz (realistic musical spectrum).
        for (int h{1}; h <= 7; ++h) {
            const double weight{1.0 / static_cast<double>(h)};
            const double phase{static_cast<double>(h) * 0.37};
            wave += weight * std::sin((kTwoPi * f0 * static_cast<double>(h) * 0.5 * t) + phase);
        }
        wave *= 0.42;
        int val{static_cast<int>(std::lround(wave * env * gain * 22000.0))};
        if (quantStep > 1) {
            val = (val / quantStep) * quantStep;
        }
        if (val > 32767) {
            val = 32767;
        }
        if (val < -32768) {
            val = -32768;
        }
        pcm[leadingSilenceSamples + i] = static_cast<std::int16_t>(val);
    }
    return pcm;
}

TEST(PerceptualHashTests, PopcountAndHammingVectorsAreZeroHeap) {
    const tfm::test::ZeroHeapGuard guard{};

    EXPECT_EQ(tfm::media::popcount32(0U), 0U);
    EXPECT_EQ(tfm::media::popcount32(0xFFFFFFFFU), 32U);
    EXPECT_EQ(tfm::media::popcount32(0xAAAAAAAAU), 16U);
    EXPECT_EQ(tfm::media::popcount64(0U), 0U);
    EXPECT_EQ(tfm::media::popcount64(0xFFFFFFFFFFFFFFFFULL), 64U);
    EXPECT_EQ(tfm::media::popcount64(0x5555555555555555ULL), 32U);
    EXPECT_EQ(tfm::media::hamming32(0x00FF00FFU, 0x00FF00FEU), 1U);
    EXPECT_EQ(tfm::media::hamming64(0xF0F0F0F0F0F0F0F0ULL, 0x0F0F0F0F0F0F0F0FULL), 64U);

    if (tfm::test::ZeroHeapGuard::isSupported()) {
        EXPECT_EQ(guard.allocCount(), 0U);
    }
}

TEST(PerceptualHashTests, VideoPhashAndDhashMatchResizedReencodedFrames) {
    // Simulate 720p vs 1080p aspect-matched frames + brightness shift + quantization noise.
    const std::vector<std::uint8_t> frame720{makeSceneFrame(160U, 90U, 0, 0, 1)};
    const std::vector<std::uint8_t> frame1080{makeSceneFrame(240U, 135U, 0, 8, 6)};
    const std::vector<std::uint8_t> frameOther{makeSceneFrame(240U, 135U, 1, 0, 1)};

    std::array<std::uint8_t, tfm::media::kVideoHashPixels> gray720{};
    std::array<std::uint8_t, tfm::media::kVideoHashPixels> gray1080{};
    std::array<std::uint8_t, tfm::media::kVideoHashPixels> grayOther{};

    std::uint64_t p720{0U};
    std::uint64_t p1080{0U};
    std::uint64_t pOther{0U};
    std::uint64_t d720{0U};
    std::uint64_t d1080{0U};

    {
        const tfm::test::ZeroHeapGuard guard{};
        ASSERT_TRUE(tfm::media::resizeGray32x32(frame720.data(), 160U, 90U, gray720));
        ASSERT_TRUE(tfm::media::resizeGray32x32(frame1080.data(), 240U, 135U, gray1080));
        ASSERT_TRUE(tfm::media::resizeGray32x32(frameOther.data(), 240U, 135U, grayOther));

        p720 = tfm::media::computeVideoPhash(gray720);
        p1080 = tfm::media::computeVideoPhash(gray1080);
        pOther = tfm::media::computeVideoPhash(grayOther);
        d720 = tfm::media::computeVideoDhash(gray720);
        d1080 = tfm::media::computeVideoDhash(gray1080);

        // Guard rejection on invalid resize inputs.
        EXPECT_FALSE(tfm::media::resizeGray32x32(nullptr, 160U, 90U, gray720));
        EXPECT_FALSE(tfm::media::resizeGray32x32(frame720.data(), 0U, 90U, gray720));
        EXPECT_FALSE(tfm::media::resizeGray32x32(frame720.data(), 160U, 0U, gray720));

        if (tfm::test::ZeroHeapGuard::isSupported()) {
            EXPECT_EQ(guard.allocCount(), 0U);
        }
    }

    EXPECT_LE(tfm::media::hamming64(p720, p1080), 6U);
    EXPECT_LE(tfm::media::hamming64(d720, d1080), 6U);
    EXPECT_GE(tfm::media::hamming64(p720, pOther), 18U);
}

TEST(PerceptualHashTests, VideoFpCompareHandlesTemporalShiftAndDurationMcdc) {
    const std::array<std::uint64_t, 5U> fpA{
        0x1111111111111111ULL,
        0x2222222222222222ULL,
        0x3333333333333333ULL,
        0x4444444444444444ULL,
        0x5555555555555555ULL};
    // Shifted by +1 frame with 1-bit jitter on each frame.
    const std::array<std::uint64_t, 5U> fpShifted{
        0xAAAAAAAAAAAAAAAAULL,
        0x1111111111111110ULL,
        0x2222222222222223ULL,
        0x3333333333333332ULL,
        0x4444444444444445ULL};

    const tfm::test::ZeroHeapGuard guard{};

    const tfm::media::VideoFpMatchResult match{
        tfm::media::compareVideoFp(fpA.data(), fpA.size(), 7200000U,
                                   fpShifted.data(), fpShifted.size(), 7215000U)};
    EXPECT_TRUE(match.durationCompatible);
    EXPECT_EQ(match.bestShift, 1);
    EXPECT_EQ(match.matchedFrames, 4U);
    EXPECT_EQ(match.comparedFrames, 4U);
    EXPECT_FLOAT_EQ(match.similarity, 1.0f);

    // Incompatible duration fails pre-filter.
    const tfm::media::VideoFpMatchResult badDur{
        tfm::media::compareVideoFp(fpA.data(), fpA.size(), 7200000U,
                                   fpA.data(), fpA.size(), 3600000U)};
    EXPECT_FALSE(badDur.durationCompatible);
    EXPECT_FLOAT_EQ(badDur.similarity, 0.0f);

    // Null / empty inputs return zero result safely.
    const tfm::media::VideoFpMatchResult nullRes{
        tfm::media::compareVideoFp(nullptr, 5U, 1000U, fpA.data(), 5U, 1000U)};
    EXPECT_FLOAT_EQ(nullRes.similarity, 0.0f);

    if (tfm::test::ZeroHeapGuard::isSupported()) {
        EXPECT_EQ(guard.allocCount(), 0U);
    }
}

TEST(PerceptualHashTests, AudioFpMatchesGainNoiseAndTimeShiftedSignals) {
    // 5 seconds of 11,025 Hz mono PCM -> ~50 sub-fingerprint frames.
    const std::vector<std::int16_t> trackFlac{makeSynthTrack(55125U, 0, 1.0, 0U, 1)};
    const std::vector<std::int16_t> trackMp3{makeSynthTrack(55125U, 0, 0.6, 5512U, 64)};
    const std::vector<std::int16_t> trackOther{makeSynthTrack(55125U, 1, 1.0, 0U, 1)};

    std::array<std::uint32_t, 128U> fpFlac{};
    std::array<std::uint32_t, 128U> fpMp3{};
    std::array<std::uint32_t, 128U> fpOther{};

    std::size_t nFlac{0U};
    std::size_t nMp3{0U};
    std::size_t nOther{0U};
    tfm::media::AudioFpMatchResult sameRes{};
    tfm::media::AudioFpMatchResult diffRes{};

    {
        const tfm::test::ZeroHeapGuard guard{};
        nFlac = tfm::media::computeAudioFp(
            trackFlac.data(), trackFlac.size(), fpFlac.data(), fpFlac.size());
        nMp3 = tfm::media::computeAudioFp(
            trackMp3.data(), trackMp3.size(), fpMp3.data(), fpMp3.size());
        nOther = tfm::media::computeAudioFp(
            trackOther.data(), trackOther.size(), fpOther.data(), fpOther.size());

        sameRes = tfm::media::compareAudioFp(
            fpFlac.data(), nFlac, 5000U, fpMp3.data(), nMp3, 5500U);
        diffRes = tfm::media::compareAudioFp(
            fpFlac.data(), nFlac, 5000U, fpOther.data(), nOther, 5000U);

        if (tfm::test::ZeroHeapGuard::isSupported()) {
            EXPECT_EQ(guard.allocCount(), 0U);
        }
    }

    EXPECT_GE(nFlac, 40U);
    EXPECT_GE(nMp3, 40U);
    EXPECT_TRUE(sameRes.durationCompatible);
    EXPECT_LE(sameRes.bestBer, 0.20f);
    EXPECT_GE(sameRes.similarity, 0.60f);

    EXPECT_TRUE(diffRes.durationCompatible);
    EXPECT_GE(diffRes.bestBer, 0.35f);
    EXPECT_LT(diffRes.similarity, sameRes.similarity);
}

TEST(PerceptualHashTests, AudioFpRejectsShortNullAndIncompatibleDuration) {
    const std::array<std::int16_t, 4096U> silence{};
    std::array<std::uint32_t, 16U> out{};

    EXPECT_EQ(tfm::media::computeAudioFp(nullptr, 4096U, out.data(), out.size()), 0U);
    EXPECT_EQ(tfm::media::computeAudioFp(silence.data(), 4096U, nullptr, out.size()), 0U);
    EXPECT_EQ(tfm::media::computeAudioFp(silence.data(), 4096U, out.data(), 0U), 0U);
    EXPECT_EQ(tfm::media::computeAudioFp(silence.data(), silence.size(), out.data(), out.size()), 0U);

    const std::array<std::uint32_t, 4U> shortFp{1U, 2U, 3U, 4U};
    const tfm::media::AudioFpMatchResult tooShort{
        tfm::media::compareAudioFp(shortFp.data(), shortFp.size(), 5000U,
                                   shortFp.data(), shortFp.size(), 5000U)};
    EXPECT_EQ(tooShort.overlapFrames, 0U);
    EXPECT_FLOAT_EQ(tooShort.similarity, 0.0f);

    const tfm::media::AudioFpMatchResult badDur{
        tfm::media::compareAudioFp(shortFp.data(), shortFp.size(), 180000U,
                                   shortFp.data(), shortFp.size(), 60000U)};
    EXPECT_FALSE(badDur.durationCompatible);
    EXPECT_FLOAT_EQ(badDur.similarity, 0.0f);
}

TEST(PerceptualHashTests, SerializationRoundTripsAndRejectsTruncatedBlobs) {
    const std::vector<std::uint64_t> vidIn{0x0123456789ABCDEFULL, 0xFEDCBA9876543210ULL};
    std::vector<std::uint8_t> vidBlob{};
    tfm::media::serializeVideoFp(vidIn, vidBlob);
    ASSERT_EQ(vidBlob.size(), 16U);

    std::vector<std::uint64_t> vidOut{};
    ASSERT_TRUE(tfm::media::deserializeVideoFp(vidBlob.data(), vidBlob.size(), vidOut));
    EXPECT_EQ(vidOut, vidIn);

    EXPECT_FALSE(tfm::media::deserializeVideoFp(nullptr, 8U, vidOut));
    EXPECT_FALSE(tfm::media::deserializeVideoFp(vidBlob.data(), 7U, vidOut));
    EXPECT_FALSE(tfm::media::deserializeVideoFp(
        vidBlob.data(), (tfm::media::kMaxVideoFpFrames + 1U) * 8U, vidOut));

    const std::vector<std::uint32_t> audIn{0x11223344U, 0xAABBCCDDU, 0x00000001U};
    std::vector<std::uint8_t> audBlob{};
    tfm::media::serializeAudioFp(audIn, audBlob);
    ASSERT_EQ(audBlob.size(), 12U);

    std::vector<std::uint32_t> audOut{};
    ASSERT_TRUE(tfm::media::deserializeAudioFp(audBlob.data(), audBlob.size(), audOut));
    EXPECT_EQ(audOut, audIn);

    EXPECT_FALSE(tfm::media::deserializeAudioFp(nullptr, 4U, audOut));
    EXPECT_FALSE(tfm::media::deserializeAudioFp(audBlob.data(), 5U, audOut));
    EXPECT_FALSE(tfm::media::deserializeAudioFp(
        audBlob.data(), (tfm::media::kMaxAudioFpFrames + 1U) * 4U, audOut));
}

} // namespace
