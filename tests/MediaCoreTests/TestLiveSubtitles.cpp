/// @file TestLiveSubtitles.cpp
/// @brief Edge-case, zero-heap, streaming, and cancellation tests for SrtCodec & ISubtitleGenerator.

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "CancelToken.h"
#include "ExternalWhisperGenerator.h"
#include "IMediaDecoder.h"
#include "ISubtitleGenerator.h"
#include "MockFileSystem.h"
#include "NativeWhisperGenerator.h"
#include "SrtCodec.h"
#include "ZeroHeapGuard.h"

namespace {

class Mock11kDecoder final : public tfm::media::IMediaDecoder {
public:
    [[nodiscard]] bool isAvailable() const noexcept override { return true; }
    [[nodiscard]] std::string_view backendName() const noexcept override { return "mock11k"; }

    [[nodiscard]] tfm::media::DecodeError decodeVideoFrames(
        std::string_view,
        const std::vector<std::uint64_t>&,
        const tfm::file::CancelToken&,
        std::vector<tfm::media::VideoFrame32>&) const override {
        return tfm::media::DecodeError::UnsupportedFormat;
    }

    [[nodiscard]] tfm::media::DecodeError decodeAudioPcm(
        std::string_view,
        std::uint32_t,
        const tfm::file::CancelToken&,
        tfm::media::AudioPcmBuffer& outPcm) const override {
        outPcm.sampleRateHz = 11025U;
        outPcm.durationMs = 1000U;
        outPcm.samples.assign(11025U, 1000);
        return tfm::media::DecodeError::Ok;
    }
};

class MockStreamingAsr final : public tfm::media::ISubtitleGenerator {
public:
    tfm::file::CancelSource* cancelAfterFirstCue{nullptr};

    [[nodiscard]] bool isAvailable() const noexcept override { return true; }
    [[nodiscard]] std::string_view backendName() const noexcept override { return "mock-asr"; }

    [[nodiscard]] tfm::media::AsrError generate(const tfm::file::IFileSystem& fs,
                                                const tfm::media::IMediaDecoder*,
                                                std::string_view,
                                                const tfm::media::AsrOptions& opts,
                                                const tfm::file::CancelToken& cancel,
                                                std::vector<tfm::media::SubtitleCue>& outCues,
                                                tfm::media::CueStreamFn onCue = {}) const override {
        outCues.clear();
        if (opts.modelPath.empty() || !fs.exists(opts.modelPath)) {
            return tfm::media::AsrError::ModelNotFound;
        }
        const std::vector<tfm::media::SubtitleCue> script{
            {0U, 2000U, "First live line"},
            {2500U, 4800U, "Second live line"}};
        for (const tfm::media::SubtitleCue& cue : script) {
            if (cancel.isCanceled()) {
                return tfm::media::AsrError::Canceled;
            }
            outCues.push_back(cue);
            if (onCue) {
                onCue(cue);
            }
            if (cancelAfterFirstCue != nullptr) {
                cancelAfterFirstCue->cancel();
            }
        }
        return tfm::media::AsrError::Ok;
    }
};

TEST(LiveSubtitlesTests, SrtCodecFormatParseWhisperLinesAndTimestampZeroHeap) {
    // Zero-heap timestamp format/parse + backend slug MC/DC (CERT ERR55-CPP).
    char tsBuf[tfm::media::SrtCodec::kTimestampLen]{};
    std::uint64_t parsedMs{0U};
    bool okComma{false};
    bool okDot{false};
    bool badMin{true};
    bool badLen{true};
    tfm::media::AsrBackend parsedBackend{tfm::media::AsrBackend::None};
    bool okBackend{false};
    bool badBackend{true};

    {
        tfm::test::ZeroHeapGuard guard{};
        tfm::media::SrtCodec::formatTimestamp(3723456ULL, tsBuf); // 01:02:03,456
        okComma = tfm::media::SrtCodec::parseTimestamp("01:02:03,456", parsedMs);
        std::uint64_t dotMs{0U};
        okDot = tfm::media::SrtCodec::parseTimestamp("00:00:05.250", dotMs);
        badMin = tfm::media::SrtCodec::parseTimestamp("00:60:00,000", dotMs);
        badLen = tfm::media::SrtCodec::parseTimestamp("00:00:00", dotMs);
        okBackend = tfm::media::parseAsrBackend("whisper-cli", parsedBackend);
        badBackend = tfm::media::parseAsrBackend("bogus", parsedBackend);
        EXPECT_EQ(guard.allocCount(), 0U);
    }

    EXPECT_EQ(std::string_view(tsBuf, 12U), "01:02:03,456");
    EXPECT_TRUE(okComma);
    EXPECT_EQ(parsedMs, 3723456ULL);
    EXPECT_TRUE(okDot);
    EXPECT_FALSE(badMin);
    EXPECT_FALSE(badLen);
    EXPECT_TRUE(okBackend);
    EXPECT_FALSE(badBackend);
    EXPECT_EQ(parsedBackend, tfm::media::AsrBackend::WhisperCli);
    EXPECT_EQ(tfm::media::asrBackendName(tfm::media::AsrBackend::WhisperNative), "whisper");

    // Hours clamp at 99:59:59,999+ cleanly without overflow.
    tfm::media::SrtCodec::formatTimestamp(500ULL * 3600000ULL, tsBuf);
    EXPECT_EQ(std::string_view(tsBuf, 2U), "99");

    // Round-trip SRT formatting & parsing with UTF-8 BOM, CRLF, empty-cue skip, inverted endMs.
    const std::vector<tfm::media::SubtitleCue> inCues{
        {1000U, 3000U, "Hello world"},
        {4000U, 5000U, "   "}, // empty -> skipped
        {6000U, 5000U, "Inverted end clamped"}};
    const std::string srt{tfm::media::SrtCodec::formatSrt(inCues)};
    const std::string withBomAndCrlf{"\xEF\xBB\xBF" + srt};

    std::vector<tfm::media::SubtitleCue> outCues{};
    ASSERT_TRUE(tfm::media::SrtCodec::parseSrt(withBomAndCrlf, outCues));
    ASSERT_EQ(outCues.size(), 2U);
    EXPECT_EQ(outCues[0U].startMs, 1000U);
    EXPECT_EQ(outCues[0U].endMs, 3000U);
    EXPECT_EQ(outCues[0U].text, "Hello world");
    EXPECT_EQ(outCues[1U].startMs, 6000U);
    EXPECT_EQ(outCues[1U].endMs, 6000U);

    // NUL byte in SRT must be rejected.
    EXPECT_FALSE(tfm::media::SrtCodec::parseSrt(std::string{"1\n00:00:00,000 --> 00:00:01,000\na\0b", 34U},
                                                outCues));

    // Whisper stdout timestamp parser with rolling-chunk offsetMs.
    const std::string whisperOut{
        "[00:00:00.500 --> 00:00:02.750]   Kalimera kosme\n"
        "noise line ignored\n"
        "[00:00:03.000 --> 00:00:05.000]   Second sentence\n"};
    ASSERT_TRUE(tfm::media::SrtCodec::parseWhisperLines(whisperOut, 15000U, outCues));
    ASSERT_EQ(outCues.size(), 2U);
    EXPECT_EQ(outCues[0U].startMs, 15500U);
    EXPECT_EQ(outCues[0U].endMs, 17750U);
    EXPECT_EQ(outCues[0U].text, "Kalimera kosme");
    EXPECT_EQ(outCues[1U].startMs, 18000U);
}

TEST(LiveSubtitlesTests, DecodeAudioAtRateResamples16kAndEncodesValidWav) {
    Mock11kDecoder dec{};
    tfm::file::CancelToken cancel{};
    tfm::media::AudioPcmBuffer pcm16k{};
    ASSERT_EQ(dec.decodeAudioAtRate("/dummy.mkv", 16000U, 10U, cancel, pcm16k),
              tfm::media::DecodeError::Ok);
    EXPECT_EQ(pcm16k.sampleRateHz, 16000U);
    EXPECT_NEAR(static_cast<double>(pcm16k.samples.size()), 16000.0, 20.0);

    // Rate 0 rejected cleanly.
    EXPECT_EQ(dec.decodeAudioAtRate("/dummy.mkv", 0U, 10U, cancel, pcm16k),
              tfm::media::DecodeError::UnsupportedFormat);

    // RIFF/WAVE mono 16 kHz encoding check.
    std::vector<std::uint8_t> wav{};
    ASSERT_TRUE(tfm::media::SrtCodec::encodeWavMono({0, 1000, -1000, 32767}, 16000U, wav));
    ASSERT_EQ(wav.size(), 44U + 8U);
    EXPECT_EQ(wav[0U], 'R');
    EXPECT_EQ(wav[1U], 'I');
    EXPECT_EQ(wav[8U], 'W');
    EXPECT_EQ(wav[9U], 'A');
    EXPECT_FALSE(tfm::media::SrtCodec::encodeWavMono({0}, 0U, wav));
}

TEST(LiveSubtitlesTests, StreamingGeneratorBackendsCancelAndMissingModelEdgeCases) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/models"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/models/ggml-base.bin", {1U, 2U, 3U}), tfm::file::FileError::Ok);

    MockStreamingAsr asr{};
    tfm::media::AsrOptions opts{};
    opts.modelPath = "/models/missing.bin";
    tfm::file::CancelToken cancel{};
    std::vector<tfm::media::SubtitleCue> cues{};

    EXPECT_EQ(asr.generate(fs, nullptr, "/v.mkv", opts, cancel, cues),
              tfm::media::AsrError::ModelNotFound);

    // Full streaming callback fires for every cue.
    opts.modelPath = "/models/ggml-base.bin";
    std::vector<std::string> streamed{};
    ASSERT_EQ(asr.generate(
                  fs, nullptr, "/v.mkv", opts, cancel, cues,
                  [&streamed](const tfm::media::SubtitleCue& c) { streamed.push_back(c.text); }),
              tfm::media::AsrError::Ok);
    ASSERT_EQ(streamed.size(), 2U);
    EXPECT_EQ(streamed[0U], "First live line");
    EXPECT_EQ(streamed[1U], "Second live line");

    // Mid-stream cancellation aborts cleanly.
    tfm::file::CancelSource midCancel{};
    asr.cancelAfterFirstCue = &midCancel;
    EXPECT_EQ(asr.generate(fs, nullptr, "/v.mkv", opts, midCancel.token(), cues),
              tfm::media::AsrError::Canceled);

    // Unavailable explicit binary + AsrBackend::None factory checks.
    tfm::media::ExternalWhisperGenerator missingCli{"nonexistent_whisper_binary_xyz"};
    EXPECT_FALSE(missingCli.isAvailable());
    EXPECT_EQ(missingCli.generate(fs, nullptr, "/v.mkv", opts, cancel, cues),
              tfm::media::AsrError::Unavailable);
    EXPECT_EQ(tfm::media::createSubGenerator(tfm::media::AsrBackend::None), nullptr);

    tfm::media::NativeWhisperGenerator nativeGen{};
#if !defined(TFM_HAS_WHISPER)
    EXPECT_FALSE(nativeGen.isAvailable());
    EXPECT_EQ(nativeGen.generate(fs, nullptr, "/v.mkv", opts, cancel, cues),
              tfm::media::AsrError::Unavailable);
#endif
}

} // namespace
