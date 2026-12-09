/// @file MediaFingerprinter.cpp
/// @brief Implementation of MediaFingerprinter and MediaDecoderBackend string helpers.
#include "MediaFingerprinter.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <memory>
#include <string_view>
#include <vector>

#include "AsciiUtils.h"
#include "BuiltinWavDecoder.h"
#include "CancelToken.h"
#include "ExternalFfmpegDecoder.h"
#include "ExternalGStreamerDecoder.h"
#include "IFileSystem.h"
#include "IMediaDecoder.h"
#include "NativeFfmpegDecoder.h"
#include "NativeGStreamerDecoder.h"
#include "PerceptualHash.h"

namespace tfm::media {

std::string_view decoderBackendName(MediaDecoderBackend backend) noexcept {
    switch (backend) {
        case MediaDecoderBackend::Auto:
            return "auto";
        case MediaDecoderBackend::Ffmpeg:
            return "ffmpeg";
        case MediaDecoderBackend::GStreamer:
            return "gstreamer";
        case MediaDecoderBackend::FfmpegCli:
            return "ffmpeg-cli";
        case MediaDecoderBackend::GStreamerCli:
            return "gstreamer-cli";
        case MediaDecoderBackend::BuiltinOnly:
            return "none";
    }
    return "auto";
}

bool parseDecoderBackend(std::string_view text, MediaDecoderBackend& outBackend) noexcept {
    if (tfm::file::equalsIgnoreCase(text, "auto")) {
        outBackend = MediaDecoderBackend::Auto;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "ffmpeg")) {
        outBackend = MediaDecoderBackend::Ffmpeg;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "gstreamer")) {
        outBackend = MediaDecoderBackend::GStreamer;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "ffmpeg-cli")) {
        outBackend = MediaDecoderBackend::FfmpegCli;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "gstreamer-cli")) {
        outBackend = MediaDecoderBackend::GStreamerCli;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "none") ||
        tfm::file::equalsIgnoreCase(text, "builtin")) {
        outBackend = MediaDecoderBackend::BuiltinOnly;
        return true;
    }
    return false;
}

std::vector<std::uint64_t> MediaFingerprinter::sampleTimestamps(
    std::uint64_t durationMs,
    std::size_t sampleCount) {
    const std::size_t clamped{
        std::min<std::size_t>(std::max<std::size_t>(sampleCount, 1U), kMaxVideoFpFrames)};
    std::vector<std::uint64_t> out{};
    out.reserve(clamped);

    if (durationMs < 2000U) {
        // Unknown or very short video: sample every 1 second starting at 0.
        for (std::size_t i{0U}; i < clamped; ++i) {
            out.push_back(static_cast<std::uint64_t>(i) * 1000U);
        }
        return out;
    }

    // Span 10% .. 85% of duration to skip studio intros and end credits.
    const std::uint64_t startMs{(durationMs * 10U) / 100U};
    const std::uint64_t endMs{(durationMs * 85U) / 100U};
    if (clamped == 1U) {
        out.push_back((startMs + endMs) / 2U);
        return out;
    }

    const std::uint64_t spanMs{(endMs > startMs) ? (endMs - startMs) : 0U};
    for (std::size_t i{0U}; i < clamped; ++i) {
        const std::uint64_t offset{
            (spanMs * static_cast<std::uint64_t>(i)) / static_cast<std::uint64_t>(clamped - 1U)};
        out.push_back(startMs + offset);
    }
    return out;
}

std::unique_ptr<IMediaDecoder> MediaFingerprinter::createDecoder(
    MediaDecoderBackend backend,
    std::string_view ffmpegPath,
    std::string_view gstPath) {
    if (backend == MediaDecoderBackend::BuiltinOnly) {
        return nullptr;
    }

    if ((backend == MediaDecoderBackend::Auto) || (backend == MediaDecoderBackend::Ffmpeg)) {
        auto nativeFf{std::make_unique<NativeFfmpegDecoder>()};
        if (nativeFf->isAvailable()) {
            return nativeFf;
        }
        if (backend == MediaDecoderBackend::Ffmpeg) {
            auto cliFf{std::make_unique<ExternalFfmpegDecoder>(ffmpegPath)};
            return cliFf->isAvailable() ? std::move(cliFf) : nullptr;
        }
    }

    if ((backend == MediaDecoderBackend::Auto) || (backend == MediaDecoderBackend::GStreamer)) {
        auto nativeGst{std::make_unique<NativeGStreamerDecoder>()};
        if (nativeGst->isAvailable()) {
            return nativeGst;
        }
        if (backend == MediaDecoderBackend::GStreamer) {
            auto cliGst{std::make_unique<ExternalGStreamerDecoder>(gstPath)};
            return cliGst->isAvailable() ? std::move(cliGst) : nullptr;
        }
    }

    if ((backend == MediaDecoderBackend::Auto) || (backend == MediaDecoderBackend::FfmpegCli)) {
        auto cliFf{std::make_unique<ExternalFfmpegDecoder>(ffmpegPath)};
        if (cliFf->isAvailable()) {
            return cliFf;
        }
        if (backend == MediaDecoderBackend::FfmpegCli) {
            return nullptr;
        }
    }

    if ((backend == MediaDecoderBackend::Auto) || (backend == MediaDecoderBackend::GStreamerCli)) {
        auto cliGst{std::make_unique<ExternalGStreamerDecoder>(gstPath)};
        if (cliGst->isAvailable()) {
            return cliGst;
        }
    }

    return nullptr;
}

DecodeError MediaFingerprinter::fingerprintVideo(
    const IMediaDecoder& decoder,
    std::string_view path,
    std::uint64_t durationMs,
    const tfm::file::CancelToken& cancel,
    MediaFingerprint& outFp,
    std::size_t sampleCount) {
    outFp = MediaFingerprint{};
    outFp.kind = MediaFpKind::VideoPhash;
    outFp.algoVersion = kPerceptualAlgoVersion;
    outFp.durationMs = durationMs;

    if (!decoder.isAvailable()) {
        return DecodeError::Unavailable;
    }
    if (cancel.isCanceled()) {
        return DecodeError::Canceled;
    }

    const std::vector<std::uint64_t> timestamps{sampleTimestamps(durationMs, sampleCount)};
    std::vector<VideoFrame32> frames{};
    const DecodeError err{decoder.decodeVideoFrames(path, timestamps, cancel, frames)};
    if (err != DecodeError::Ok) {
        return err;
    }
    if (frames.empty()) {
        return DecodeError::MalformedStream;
    }

    outFp.videoPhashes.reserve(frames.size());
    outFp.videoDhashes.reserve(frames.size());
    for (const VideoFrame32& frame : frames) {
        outFp.videoPhashes.push_back(computeVideoPhash(frame.gray));
        outFp.videoDhashes.push_back(computeVideoDhash(frame.gray));
    }
    return DecodeError::Ok;
}

DecodeError MediaFingerprinter::fingerprintAudio(
    const tfm::file::IFileSystem& fs,
    const IMediaDecoder* extDecoder,
    std::string_view path,
    std::uint64_t durationMs,
    const tfm::file::CancelToken& cancel,
    MediaFingerprint& outFp,
    std::uint32_t maxDurationSec) {
    outFp = MediaFingerprint{};
    outFp.kind = MediaFpKind::AudioSubband;
    outFp.algoVersion = kPerceptualAlgoVersion;

    if (cancel.isCanceled()) {
        return DecodeError::Canceled;
    }

    AudioPcmBuffer pcm{};
    DecodeError decErr{DecodeError::Unavailable};
    if (BuiltinWavDecoder::probeWav(fs, path)) {
        decErr = BuiltinWavDecoder::decodeAudioPcm(fs, path, maxDurationSec, cancel, pcm);
    } else if ((extDecoder != nullptr) && extDecoder->isAvailable()) {
        decErr = extDecoder->decodeAudioPcm(path, maxDurationSec, cancel, pcm);
    } else {
        return DecodeError::Unavailable;
    }

    if (decErr != DecodeError::Ok) {
        return decErr;
    }

    outFp.durationMs = (durationMs > 0U) ? durationMs : pcm.durationMs;
    outFp.audioSubHashes.resize(kMaxAudioFpFrames);
    const std::size_t count{computeAudioFp(
        pcm.samples.data(), pcm.samples.size(),
        outFp.audioSubHashes.data(), outFp.audioSubHashes.size())};
    outFp.audioSubHashes.resize(count);
    return (count > 0U) ? DecodeError::Ok : DecodeError::MalformedStream;
}

} // namespace tfm::media
