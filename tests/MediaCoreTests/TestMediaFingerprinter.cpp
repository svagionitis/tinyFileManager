/// @file TestMediaFingerprinter.cpp
/// @brief Unit, malformed-WAV, mock fault-injection, and live FFmpeg/GStreamer decoder tests.

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include <array>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "BuiltinWavDecoder.h"
#include "CancelToken.h"
#include "ExternalFfmpegDecoder.h"
#include "ExternalGStreamerDecoder.h"
#include "FileTypes.h"
#include "IMediaDecoder.h"
#include "LocalFileSystem.h"
#include "MediaFingerprinter.h"
#include "MockFileSystem.h"
#include "NativeFfmpegDecoder.h"
#include "NativeGStreamerDecoder.h"
#include "PerceptualHash.h"
#include "ProcessPipe.h"

namespace {

constexpr double kTwoPi{6.28318530717958647692};

void pushLe16(std::vector<std::uint8_t>& buf, std::uint16_t val) {
    buf.push_back(static_cast<std::uint8_t>(val & 0xFFU));
    buf.push_back(static_cast<std::uint8_t>((val >> 8U) & 0xFFU));
}

void pushLe32(std::vector<std::uint8_t>& buf, std::uint32_t val) {
    buf.push_back(static_cast<std::uint8_t>(val & 0xFFU));
    buf.push_back(static_cast<std::uint8_t>((val >> 8U) & 0xFFU));
    buf.push_back(static_cast<std::uint8_t>((val >> 16U) & 0xFFU));
    buf.push_back(static_cast<std::uint8_t>((val >> 24U) & 0xFFU));
}

void pushFourCc(std::vector<std::uint8_t>& buf, const char (&tag)[5]) {
    for (std::size_t i{0U}; i < 4U; ++i) {
        buf.push_back(static_cast<std::uint8_t>(tag[i]));
    }
}

std::vector<std::uint8_t> buildSynthWav(std::uint32_t sampleRateHz,
                                        std::uint16_t channels,
                                        double durationSec,
                                        double gain,
                                        double leadingSilenceSec) {
    const std::size_t silenceFrames{
        static_cast<std::size_t>(std::lround(leadingSilenceSec * static_cast<double>(sampleRateHz)))};
    const std::size_t activeFrames{
        static_cast<std::size_t>(std::lround(durationSec * static_cast<double>(sampleRateHz)))};
    const std::size_t totalFrames{silenceFrames + activeFrames};
    const std::uint32_t dataBytes{
        static_cast<std::uint32_t>(totalFrames * static_cast<std::size_t>(channels) * 2U)};

    std::vector<std::uint8_t> wav{};
    wav.reserve(44U + dataBytes);
    pushFourCc(wav, "RIFF");
    pushLe32(wav, 36U + dataBytes);
    pushFourCc(wav, "WAVE");
    pushFourCc(wav, "fmt ");
    pushLe32(wav, 16U);
    pushLe16(wav, 1U); // PCM
    pushLe16(wav, channels);
    pushLe32(wav, sampleRateHz);
    pushLe32(wav, sampleRateHz * static_cast<std::uint32_t>(channels) * 2U);
    pushLe16(wav, static_cast<std::uint16_t>(channels * 2U));
    pushLe16(wav, 16U);
    pushFourCc(wav, "data");
    pushLe32(wav, dataBytes);

    constexpr std::array<double, 8U> kNotes{
        330.0, 440.0, 523.25, 659.25, 587.33, 493.88, 392.0, 783.99};

    for (std::size_t f{0U}; f < totalFrames; ++f) {
        std::int16_t sample{0};
        if (f >= silenceFrames) {
            const std::size_t i{f - silenceFrames};
            const double t{static_cast<double>(i) / static_cast<double>(sampleRateHz)};
            const std::size_t noteIdx{static_cast<std::size_t>(t * 2.0) % kNotes.size()};
            const double f0{kNotes[noteIdx]};
            const double env{0.55 + (0.45 * std::sin(kTwoPi * 2.1 * t))};
            double wave{0.0};
            for (int h{1}; h <= 7; ++h) {
                const double w{1.0 / static_cast<double>(h)};
                wave += w * std::sin((kTwoPi * f0 * static_cast<double>(h) * 0.5 * t) +
                                     (static_cast<double>(h) * 0.37));
            }
            const int v{static_cast<int>(std::lround(wave * 0.42 * env * gain * 22000.0))};
            sample = static_cast<std::int16_t>((v > 32767) ? 32767 : ((v < -32768) ? -32768 : v));
        }
        std::uint16_t u16{0U};
        std::memcpy(&u16, &sample, sizeof(u16));
        for (std::uint16_t ch{0U}; ch < channels; ++ch) {
            pushLe16(wav, u16);
        }
    }
    return wav;
}

class MockMediaDecoder final : public tfm::media::IMediaDecoder {
public:
    bool available{true};
    tfm::media::DecodeError videoErr{tfm::media::DecodeError::Ok};
    tfm::media::DecodeError audioErr{tfm::media::DecodeError::Ok};

    [[nodiscard]] bool isAvailable() const noexcept override { return available; }
    [[nodiscard]] std::string_view backendName() const noexcept override { return "mock"; }

    [[nodiscard]] tfm::media::DecodeError decodeVideoFrames(
        std::string_view /*path*/,
        const std::vector<std::uint64_t>& timestampsMs,
        const tfm::file::CancelToken& cancel,
        std::vector<tfm::media::VideoFrame32>& outFrames) const override {
        outFrames.clear();
        if (cancel.isCanceled()) {
            return tfm::media::DecodeError::Canceled;
        }
        if (videoErr != tfm::media::DecodeError::Ok) {
            return videoErr;
        }
        for (std::size_t idx{0U}; idx < timestampsMs.size(); ++idx) {
            tfm::media::VideoFrame32 frame{};
            frame.timestampMs = timestampsMs[idx];
            for (std::size_t p{0U}; p < tfm::media::kVideoHashPixels; ++p) {
                frame.gray[p] = static_cast<std::uint8_t>(((p * 3U) + (idx * 19U)) & 0xFFU);
            }
            outFrames.push_back(frame);
        }
        return tfm::media::DecodeError::Ok;
    }

    [[nodiscard]] tfm::media::DecodeError decodeAudioPcm(
        std::string_view /*path*/,
        std::uint32_t /*maxDurationSec*/,
        const tfm::file::CancelToken& cancel,
        tfm::media::AudioPcmBuffer& outPcm) const override {
        outPcm = tfm::media::AudioPcmBuffer{};
        if (cancel.isCanceled()) {
            return tfm::media::DecodeError::Canceled;
        }
        return audioErr;
    }
};

TEST(MediaFingerprinterTests, BuiltinWavDecoderResamplesStereo44kAndMatchesMono11k) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/music"), tfm::file::FileError::Ok);

    const std::vector<std::uint8_t> wav44kStereo{buildSynthWav(44100U, 2U, 4.0, 1.0, 0.0)};
    const std::vector<std::uint8_t> wav11kMono{buildSynthWav(11025U, 1U, 4.0, 0.6, 0.3)};
    ASSERT_EQ(fs.writeAtomic("/music/hi.wav", wav44kStereo), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/music/lo.wav", wav11kMono), tfm::file::FileError::Ok);

    EXPECT_TRUE(tfm::media::BuiltinWavDecoder::probeWav(fs, "/music/hi.wav"));
    EXPECT_FALSE(tfm::media::BuiltinWavDecoder::probeWav(fs, "/music/missing.wav"));

    const tfm::file::CancelSource cancel{};
    tfm::media::MediaFingerprint fpHi{};
    tfm::media::MediaFingerprint fpLo{};

    ASSERT_EQ(tfm::media::MediaFingerprinter::fingerprintAudio(
                  fs, nullptr, "/music/hi.wav", 0U, cancel.token(), fpHi, 30U),
              tfm::media::DecodeError::Ok);
    ASSERT_EQ(tfm::media::MediaFingerprinter::fingerprintAudio(
                  fs, nullptr, "/music/lo.wav", 0U, cancel.token(), fpLo, 30U),
              tfm::media::DecodeError::Ok);

    EXPECT_EQ(fpHi.kind, tfm::media::MediaFpKind::AudioSubband);
    EXPECT_GE(fpHi.audioSubHashes.size(), 30U);
    EXPECT_GE(fpLo.audioSubHashes.size(), 30U);

    const tfm::media::AudioFpMatchResult match{tfm::media::compareAudioFp(
        fpHi.audioSubHashes.data(), fpHi.audioSubHashes.size(), fpHi.durationMs,
        fpLo.audioSubHashes.data(), fpLo.audioSubHashes.size(), fpLo.durationMs)};
    EXPECT_TRUE(match.durationCompatible);
    EXPECT_LE(match.bestBer, 0.20f);
    EXPECT_GE(match.similarity, 0.60f);
}

TEST(MediaFingerprinterTests, BuiltinWavDecoderRejectsMalformedTruncatedAndOverflowChunks) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/bad"), tfm::file::FileError::Ok);
    const tfm::file::CancelSource cancel{};
    tfm::media::AudioPcmBuffer pcm{};

    // Truncated (< 44 bytes).
    ASSERT_EQ(fs.writeAtomic("/bad/short.wav", {0x52U, 0x49U, 0x46U, 0x46U}),
              tfm::file::FileError::Ok);
    EXPECT_EQ(tfm::media::BuiltinWavDecoder::decodeAudioPcm(fs, "/bad/short.wav", 10U, cancel.token(), pcm),
              tfm::media::DecodeError::MalformedStream);

    // Non-RIFF file.
    ASSERT_EQ(fs.writeAtomic("/bad/notwav.bin", std::vector<std::uint8_t>(64U, 0x41U)),
              tfm::file::FileError::Ok);
    EXPECT_EQ(tfm::media::BuiltinWavDecoder::decodeAudioPcm(fs, "/bad/notwav.bin", 10U, cancel.token(), pcm),
              tfm::media::DecodeError::UnsupportedFormat);

    // Overflowing chunk size (0xFFFFFFFF).
    std::vector<std::uint8_t> overflow{buildSynthWav(11025U, 1U, 0.1, 1.0, 0.0)};
    overflow[16U] = 0xFFU;
    overflow[17U] = 0xFFU;
    overflow[18U] = 0xFFU;
    overflow[19U] = 0xFFU;
    ASSERT_EQ(fs.writeAtomic("/bad/overflow.wav", overflow), tfm::file::FileError::Ok);
    EXPECT_EQ(tfm::media::BuiltinWavDecoder::decodeAudioPcm(fs, "/bad/overflow.wav", 10U, cancel.token(), pcm),
              tfm::media::DecodeError::MalformedStream);

    // Unsupported format tag (3 = IEEE float).
    std::vector<std::uint8_t> ieeeFloat{buildSynthWav(11025U, 1U, 0.1, 1.0, 0.0)};
    ieeeFloat[20U] = 3U;
    ASSERT_EQ(fs.writeAtomic("/bad/float.wav", ieeeFloat), tfm::file::FileError::Ok);
    EXPECT_EQ(tfm::media::BuiltinWavDecoder::decodeAudioPcm(fs, "/bad/float.wav", 10U, cancel.token(), pcm),
              tfm::media::DecodeError::UnsupportedFormat);

    // Zero channels.
    std::vector<std::uint8_t> zeroCh{buildSynthWav(11025U, 1U, 0.1, 1.0, 0.0)};
    zeroCh[22U] = 0U;
    zeroCh[23U] = 0U;
    ASSERT_EQ(fs.writeAtomic("/bad/zeroch.wav", zeroCh), tfm::file::FileError::Ok);
    EXPECT_EQ(tfm::media::BuiltinWavDecoder::decodeAudioPcm(fs, "/bad/zeroch.wav", 10U, cancel.token(), pcm),
              tfm::media::DecodeError::MalformedStream);
}

TEST(MediaFingerprinterTests, MediaFingerprinterVideoAndAudioMockFaultInjection) {
    // Backend slug round-trip MC/DC.
    tfm::media::MediaDecoderBackend parsed{tfm::media::MediaDecoderBackend::Auto};
    for (const tfm::media::MediaDecoderBackend b : {
             tfm::media::MediaDecoderBackend::Auto,
             tfm::media::MediaDecoderBackend::Ffmpeg,
             tfm::media::MediaDecoderBackend::GStreamer,
             tfm::media::MediaDecoderBackend::FfmpegCli,
             tfm::media::MediaDecoderBackend::GStreamerCli,
             tfm::media::MediaDecoderBackend::BuiltinOnly}) {
        EXPECT_TRUE(tfm::media::parseDecoderBackend(tfm::media::decoderBackendName(b), parsed));
        EXPECT_EQ(parsed, b);
    }
    EXPECT_FALSE(tfm::media::parseDecoderBackend("bogus", parsed));
    EXPECT_EQ(tfm::media::MediaFingerprinter::createDecoder(
                  tfm::media::MediaDecoderBackend::BuiltinOnly),
              nullptr);

    // Normalized timestamp sampling (10% .. 85% of 100s = 10s .. 85s).
    const std::vector<std::uint64_t> ts{
        tfm::media::MediaFingerprinter::sampleTimestamps(100000U, 4U)};
    ASSERT_EQ(ts.size(), 4U);
    EXPECT_EQ(ts.front(), 10000U);
    EXPECT_EQ(ts.back(), 85000U);

    // Mock video fingerprinting + fault injection.
    MockMediaDecoder mock{};
    const tfm::file::CancelSource active{};
    tfm::media::MediaFingerprint fp{};
    ASSERT_EQ(tfm::media::MediaFingerprinter::fingerprintVideo(
                  mock, "/vid/movie.mkv", 100000U, active.token(), fp, 4U),
              tfm::media::DecodeError::Ok);
    EXPECT_EQ(fp.videoPhashes.size(), 4U);
    EXPECT_EQ(fp.videoDhashes.size(), 4U);

    mock.videoErr = tfm::media::DecodeError::Timeout;
    EXPECT_EQ(tfm::media::MediaFingerprinter::fingerprintVideo(
                  mock, "/vid/movie.mkv", 100000U, active.token(), fp, 4U),
              tfm::media::DecodeError::Timeout);

    mock.videoErr = tfm::media::DecodeError::Ok;
    mock.available = false;
    EXPECT_EQ(tfm::media::MediaFingerprinter::fingerprintVideo(
                  mock, "/vid/movie.mkv", 100000U, active.token(), fp, 4U),
              tfm::media::DecodeError::Unavailable);

    tfm::file::CancelSource canceled{};
    canceled.cancel();
    mock.available = true;
    EXPECT_EQ(tfm::media::MediaFingerprinter::fingerprintVideo(
                  mock, "/vid/movie.mkv", 100000U, canceled.token(), fp, 4U),
              tfm::media::DecodeError::Canceled);
}

TEST(MediaFingerprinterTests, ProcessPipeRejectsNulArgsAndUnavailableBinary) {
    const tfm::file::CancelSource cancel{};
    std::vector<std::uint8_t> out{};

    EXPECT_EQ(tfm::media::runProcessPipe({}, {}, cancel.token(), out),
              tfm::media::DecodeError::IoError);

    const std::string nulArg{"a\0b", 3U};
    EXPECT_EQ(tfm::media::runProcessPipe({nulArg}, {}, cancel.token(), out),
              tfm::media::DecodeError::IoError);

    EXPECT_EQ(tfm::media::runProcessPipe({"tfm_nonexistent_binary_xyz_123"}, {}, cancel.token(), out),
              tfm::media::DecodeError::Unavailable);
}

TEST(MediaFingerprinterTests, LiveCliAndNativeDecodersMatchWavReference) {
    namespace fs = std::filesystem;
    const auto stamp{std::chrono::steady_clock::now().time_since_epoch().count()};
    const fs::path tmpDir{fs::temp_directory_path() / ("tfm_fp_live_" + std::to_string(stamp))};
    std::error_code ec{};
    fs::create_directories(tmpDir, ec);
    ASSERT_FALSE(ec);

    struct CleanupGuard final {
        fs::path dir{};
        ~CleanupGuard() {
            std::error_code rmEc{};
            fs::remove_all(dir, rmEc);
        }
    } cleanup{tmpDir};

    const std::string wavPath{(tmpDir / "song.wav").u8string()};
    tfm::file::LocalFileSystem lfs{};
    const std::vector<std::uint8_t> wavBytes{buildSynthWav(44100U, 2U, 4.0, 1.0, 0.0)};
    ASSERT_EQ(lfs.writeAtomic(wavPath, wavBytes), tfm::file::FileError::Ok);

    const tfm::file::CancelSource cancel{};
    tfm::media::MediaFingerprint refFp{};
    ASSERT_EQ(tfm::media::MediaFingerprinter::fingerprintAudio(
                  lfs, nullptr, wavPath, 4000U, cancel.token(), refFp, 10U),
              tfm::media::DecodeError::Ok);
    ASSERT_GE(refFp.audioSubHashes.size(), 30U);

    auto verifyDecoder = [&](const tfm::media::IMediaDecoder& dec) {
        if (!dec.isAvailable()) {
            return;
        }
        tfm::media::AudioPcmBuffer pcm{};
        ASSERT_EQ(dec.decodeAudioPcm(wavPath, 10U, cancel.token(), pcm),
                  tfm::media::DecodeError::Ok)
            << "Backend failed: " << dec.backendName();
        ASSERT_GT(pcm.samples.size(), 20000U) << "Backend: " << dec.backendName();

        std::vector<std::uint32_t> fp(tfm::media::kMaxAudioFpFrames, 0U);
        const std::size_t count{tfm::media::computeAudioFp(
            pcm.samples.data(), pcm.samples.size(), fp.data(), fp.size())};
        ASSERT_GE(count, 30U) << "Backend: " << dec.backendName();

        const tfm::media::AudioFpMatchResult res{tfm::media::compareAudioFp(
            refFp.audioSubHashes.data(), refFp.audioSubHashes.size(), refFp.durationMs,
            fp.data(), count, pcm.durationMs)};
        EXPECT_LE(res.bestBer, 0.15f) << "Backend: " << dec.backendName();
    };

    const tfm::media::ExternalFfmpegDecoder cliFf{};
    const tfm::media::ExternalGStreamerDecoder cliGst{};
    const tfm::media::NativeFfmpegDecoder natFf{};
    const tfm::media::NativeGStreamerDecoder natGst{};

    verifyDecoder(cliFf);
    verifyDecoder(cliGst);
    verifyDecoder(natFf);
    verifyDecoder(natGst);
}

} // namespace
