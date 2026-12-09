/// @file ExternalFfmpegDecoder.cpp
/// @brief Implementation of ExternalFfmpegDecoder using safe ProcessPipe.
#include "ExternalFfmpegDecoder.h"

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

std::string formatSeekSeconds(std::uint64_t ms) {
    const std::uint64_t secs{ms / 1000U};
    const std::uint64_t remMs{ms % 1000U};
    std::string msStr{std::to_string(remMs)};
    while (msStr.size() < 3U) {
        msStr.insert(msStr.begin(), '0');
    }
    return std::to_string(secs) + "." + msStr;
}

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

ExternalFfmpegDecoder::ExternalFfmpegDecoder(std::string_view ffmpegPath,
                                             std::uint32_t timeoutMs)
    : timeoutMs_{timeoutMs} {
    const std::string_view target{ffmpegPath.empty() ? std::string_view{"ffmpeg"} : ffmpegPath};
    (void)findExecutableInPath(target, exePath_);
}

bool ExternalFfmpegDecoder::isAvailable() const noexcept {
    return !exePath_.empty();
}

std::string_view ExternalFfmpegDecoder::backendName() const noexcept {
    return "ffmpeg-cli";
}

DecodeError ExternalFfmpegDecoder::decodeVideoFrames(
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

    const std::size_t cap{std::min<std::size_t>(timestampsMs.size(), kMaxVideoFpFrames)};
    outFrames.reserve(cap);

    ProcessPipeOpts pipeOpts{};
    pipeOpts.timeoutMs = timeoutMs_;
    pipeOpts.maxStdoutBytes = kVideoHashPixels * 4U;
    pipeOpts.stopOnCap = false;

    std::vector<std::uint8_t> raw{};
    for (std::size_t i{0U}; i < cap; ++i) {
        if (cancel.isCanceled()) {
            outFrames.clear();
            return DecodeError::Canceled;
        }
        const std::vector<std::string> argv{
            exePath_,
            "-nostdin",
            "-v", "error",
            "-ss", formatSeekSeconds(timestampsMs[i]),
            "-i", std::string{path},
            "-frames:v", "1",
            "-vf", "scale=32:32:flags=bilinear,format=gray",
            "-f", "rawvideo",
            "pipe:1"};

        const DecodeError err{runProcessPipe(argv, pipeOpts, cancel, raw)};
        if (err != DecodeError::Ok) {
            if ((err == DecodeError::Canceled) || (err == DecodeError::Timeout)) {
                outFrames.clear();
                return err;
            }
            continue;
        }
        if (raw.size() >= kVideoHashPixels) {
            VideoFrame32 frame{};
            frame.timestampMs = timestampsMs[i];
            std::memcpy(frame.gray.data(), raw.data(), kVideoHashPixels);
            outFrames.push_back(frame);
        }
    }

    return outFrames.empty() ? DecodeError::MalformedStream : DecodeError::Ok;
}

DecodeError ExternalFfmpegDecoder::decodeAudioPcm(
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

    const std::vector<std::string> argv{
        exePath_,
        "-nostdin",
        "-v", "error",
        "-i", std::string{path},
        "-t", std::to_string(maxSec),
        "-vn",
        "-ac", "1",
        "-ar", std::to_string(kAudioSampleRateHz),
        "-f", "s16le",
        "pipe:1"};

    ProcessPipeOpts pipeOpts{};
    pipeOpts.timeoutMs = timeoutMs_;
    pipeOpts.maxStdoutBytes = maxBytes + 4096U;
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
