/// @file ExternalGStreamerDecoder.cpp
/// @brief Implementation of ExternalGStreamerDecoder using safe ProcessPipe.
#include "ExternalGStreamerDecoder.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "CancelToken.h"
#include "IMediaDecoder.h"
#include "PerceptualHash.h"
#include "ProcessPipe.h"

namespace tfm::media {

namespace {

void unpackLeS16(const std::vector<std::uint8_t>& raw, std::vector<std::int16_t>& outSamples) {
    const std::size_t sampleCount{raw.size() / 2U};
    outSamples.resize(sampleCount);
    for (std::size_t i{0U}; i < sampleCount; ++i) {
        const std::uint16_t u16{static_cast<std::uint16_t>(
            static_cast<std::uint16_t>(raw[i * 2U]) |
            (static_cast<std::uint16_t>(raw[(i * 2U) + 1U]) << 8U))};
        std::int16_t s16{0};
        std::memcpy(&s16, &u16, sizeof(s16));
        outSamples[i] = s16;
    }
}

} // namespace

ExternalGStreamerDecoder::ExternalGStreamerDecoder(std::string_view gstLaunchPath,
                                                   std::uint32_t timeoutMs)
    : timeoutMs_{timeoutMs} {
    const std::string_view target{
        gstLaunchPath.empty() ? std::string_view{"gst-launch-1.0"} : gstLaunchPath};
    (void)findExecutableInPath(target, exePath_);
}

bool ExternalGStreamerDecoder::isAvailable() const noexcept {
    return !exePath_.empty();
}

std::string_view ExternalGStreamerDecoder::backendName() const noexcept {
    return "gstreamer-cli";
}

DecodeError ExternalGStreamerDecoder::decodeVideoFrames(
    std::string_view path,
    const std::vector<std::uint64_t>& timestampsMs,
    const tfm::file::CancelToken& cancel,
    std::vector<VideoFrame32>& outFrames) const {
    outFrames.clear();
    if (!isAvailable()) {
        return DecodeError::Unavailable;
    }
    if (path.empty() || (path.find('\0') != std::string_view::npos)) {
        return DecodeError::IoError;
    }
    if (timestampsMs.empty()) {
        return DecodeError::Ok;
    }
    if (cancel.isCanceled()) {
        return DecodeError::Canceled;
    }

    const std::size_t targetCount{std::min<std::size_t>(timestampsMs.size(), kMaxVideoFpFrames)};
    std::uint64_t stepSec{1U};
    if (timestampsMs.size() >= 2U) {
        const std::uint64_t spanMs{timestampsMs.back() - timestampsMs.front()};
        const std::uint64_t avgMs{spanMs / static_cast<std::uint64_t>(timestampsMs.size() - 1U)};
        stepSec = std::max<std::uint64_t>(1U, avgMs / 1000U);
    }

    const std::string caps{
        "video/x-raw,format=GRAY8,width=32,height=32,framerate=1/" + std::to_string(stepSec)};
    const std::vector<std::string> argv{
        exePath_,
        "-q",
        "filesrc", "location=" + std::string{path},
        "!", "decodebin",
        "!", "videorate",
        "!", "videoconvert",
        "!", "videoscale",
        "!", caps,
        "!", "fdsink", "fd=1"};

    ProcessPipeOpts pipeOpts{};
    pipeOpts.timeoutMs = timeoutMs_;
    pipeOpts.maxStdoutBytes = targetCount * kVideoHashPixels;
    pipeOpts.stopOnCap = true;

    std::vector<std::uint8_t> raw{};
    const DecodeError err{runProcessPipe(argv, pipeOpts, cancel, raw)};
    if (err != DecodeError::Ok) {
        return err;
    }

    const std::size_t gotFrames{raw.size() / kVideoHashPixels};
    if (gotFrames == 0U) {
        return DecodeError::MalformedStream;
    }
    outFrames.reserve(gotFrames);
    for (std::size_t i{0U}; i < gotFrames; ++i) {
        VideoFrame32 frame{};
        frame.timestampMs = (i < timestampsMs.size()) ? timestampsMs[i] : (i * stepSec * 1000U);
        std::memcpy(frame.gray.data(), raw.data() + (i * kVideoHashPixels), kVideoHashPixels);
        outFrames.push_back(frame);
    }
    return DecodeError::Ok;
}

DecodeError ExternalGStreamerDecoder::decodeAudioPcm(
    std::string_view path,
    std::uint32_t maxDurationSec,
    const tfm::file::CancelToken& cancel,
    AudioPcmBuffer& outPcm) const {
    outPcm = AudioPcmBuffer{};
    if (!isAvailable()) {
        return DecodeError::Unavailable;
    }
    if (path.empty() || (path.find('\0') != std::string_view::npos)) {
        return DecodeError::IoError;
    }
    if (cancel.isCanceled()) {
        return DecodeError::Canceled;
    }

    const std::uint32_t maxSec{(maxDurationSec > 0U) ? maxDurationSec : 120U};
    const std::size_t maxBytes{
        static_cast<std::size_t>(maxSec) * static_cast<std::size_t>(kAudioSampleRateHz) * 2U};

    const std::string caps{
        "audio/x-raw,format=S16LE,channels=1,rate=" + std::to_string(kAudioSampleRateHz)};
    const std::vector<std::string> argv{
        exePath_,
        "-q",
        "filesrc", "location=" + std::string{path},
        "!", "decodebin",
        "!", "audioconvert",
        "!", "audioresample",
        "!", caps,
        "!", "fdsink", "fd=1"};

    ProcessPipeOpts pipeOpts{};
    pipeOpts.timeoutMs = timeoutMs_;
    pipeOpts.maxStdoutBytes = maxBytes;
    pipeOpts.stopOnCap = true;

    std::vector<std::uint8_t> raw{};
    const DecodeError err{runProcessPipe(argv, pipeOpts, cancel, raw)};
    if (err != DecodeError::Ok) {
        return err;
    }
    if (raw.size() < 2U) {
        return DecodeError::MalformedStream;
    }

    unpackLeS16(raw, outPcm.samples);
    outPcm.sampleRateHz = kAudioSampleRateHz;
    outPcm.durationMs = (static_cast<std::uint64_t>(outPcm.samples.size()) * 1000U) /
                        static_cast<std::uint64_t>(kAudioSampleRateHz);
    return DecodeError::Ok;
}

} // namespace tfm::media
