/// @file IMediaDecoder.h
/// @brief Abstract media decoder seam for extracting perceptual video frames and mono PCM audio.
#pragma once

#include <cstdint>

#include <array>
#include <string_view>
#include <vector>

#include "PerceptualHash.h"

namespace tfm::file {
class CancelToken;
} // namespace tfm::file

namespace tfm::media {

/// @enum MediaDecoderBackend
/// @brief Selectable decoding backend policy for perceptual media fingerprinting.
enum class MediaDecoderBackend : std::uint8_t {
    Auto = 0U,      ///< Native FFmpeg -> Native GStreamer -> FFmpeg CLI -> GStreamer CLI -> Builtin.
    Ffmpeg,         ///< Prefer Native FFmpeg (libav*), fall back to ffmpeg CLI.
    GStreamer,      ///< Prefer Native GStreamer (appsink), fall back to gst-launch-1.0 CLI.
    FfmpegCli,      ///< Force external ffmpeg CLI subprocess pipe.
    GStreamerCli,   ///< Force external gst-launch-1.0 CLI subprocess pipe.
    BuiltinOnly     ///< Built-in WAV decoder + metadata matching only (zero external decoders).
};

/// @enum DecodeError
/// @brief Status codes returned by IMediaDecoder and MediaFingerprinter operations.
enum class DecodeError : std::uint8_t {
    Ok = 0U,             ///< Decoding completed successfully.
    Unavailable,         ///< Decoder backend is not compiled in or binary not found.
    UnsupportedFormat,   ///< Container, codec, or sample format is unsupported.
    IoError,             ///< File open/read or subprocess I/O failure.
    MalformedStream,     ///< Truncated, overflowing, or corrupted media stream.
    Timeout,             ///< Decoding exceeded wall-clock timeout bound.
    Canceled,            ///< Cooperative cancellation was requested.
    OutputLimitExceeded  ///< Output exceeded configured safety byte bound.
};

/// @enum MediaFpKind
/// @brief Perceptual fingerprint kind identifier (aligned with SQLite schema v3 fp_kind).
enum class MediaFpKind : std::uint8_t {
    VideoPhash = 2U,     ///< Temporal 64-bit video DCT pHash sequence.
    AudioSubband = 3U,   ///< 32-bit Haitsma-Kalker audio sub-band sequence.
    VideoDhash = 4U      ///< Temporal 64-bit video gradient dHash sequence.
};

/// @struct VideoFrame32
/// @brief Decoded 32x32 8-bit grayscale video frame sampled at a specific timestamp.
struct VideoFrame32 final {
    std::uint64_t timestampMs{0U};                      ///< Target timestamp in milliseconds.
    std::array<std::uint8_t, kVideoHashPixels> gray{};  ///< Row-major 32x32 8-bit luma pixels.
};

/// @struct AudioPcmBuffer
/// @brief Decoded mono 16-bit signed PCM audio buffer resampled to 11,025 Hz.
struct AudioPcmBuffer final {
    std::uint32_t sampleRateHz{kAudioSampleRateHz};     ///< Sample rate in Hz (11,025 Hz).
    std::uint64_t durationMs{0U};                       ///< Estimated duration in milliseconds.
    std::vector<std::int16_t> samples{};                ///< Mono signed 16-bit PCM samples.
};

/// @class IMediaDecoder
/// @brief Pure C++17 seam isolating compressed media decoding from perceptual hashing.
class IMediaDecoder {
public:
    /// @brief Virtual destructor for polymorphic ownership.
    virtual ~IMediaDecoder() = default;

    /// @brief Check whether this decoder backend is available for use on the current host.
    /// @return True if ready to decode; false if unavailable.
    [[nodiscard]] virtual bool isAvailable() const noexcept = 0;

    /// @brief Return a static ASCII identifier describing this decoder backend.
    /// @return Non-owning ASCII backend name (e.g. "ffmpeg-native", "gstreamer-cli").
    [[nodiscard]] virtual std::string_view backendName() const noexcept = 0;

    /// @brief Decode 32x32 grayscale video frames at the requested timestamps.
    /// @param[in] path OS file path to the video file.
    /// @param[in] timestampsMs Target timestamps in milliseconds.
    /// @param[in] cancel Cooperative cancellation token.
    /// @param[out] outFrames Cleared and populated with decoded 32x32 grayscale frames.
    /// @return DecodeError::Ok on success, or a deterministic error status.
    [[nodiscard]] virtual DecodeError decodeVideoFrames(
        std::string_view path,
        const std::vector<std::uint64_t>& timestampsMs,
        const tfm::file::CancelToken& cancel,
        std::vector<VideoFrame32>& outFrames) const = 0;

    /// @brief Decode up to maxDurationSec seconds of audio as 11,025 Hz mono s16le PCM.
    /// @param[in] path OS file path to the audio or video file.
    /// @param[in] maxDurationSec Maximum audio duration to decode in seconds.
    /// @param[in] cancel Cooperative cancellation token.
    /// @param[out] outPcm Cleared and populated with 11,025 Hz mono PCM samples.
    /// @return DecodeError::Ok on success, or a deterministic error status.
    [[nodiscard]] virtual DecodeError decodeAudioPcm(
        std::string_view path,
        std::uint32_t maxDurationSec,
        const tfm::file::CancelToken& cancel,
        AudioPcmBuffer& outPcm) const = 0;

    /// @brief Decode mono s16le PCM audio at a target sample rate (e.g. 16,000 Hz for Whisper ASR).
    /// @details Defaults to decoding via decodeAudioPcm() and linearly resampling so existing
    ///          decoders and mocks stay source-compatible.
    [[nodiscard]] virtual DecodeError decodeAudioAtRate(
        std::string_view path,
        std::uint32_t targetSampleRateHz,
        std::uint32_t maxDurationSec,
        const tfm::file::CancelToken& cancel,
        AudioPcmBuffer& outPcm) const {
        outPcm = AudioPcmBuffer{};
        if (targetSampleRateHz == 0U) {
            return DecodeError::UnsupportedFormat;
        }
        AudioPcmBuffer src{};
        const DecodeError err{decodeAudioPcm(path, maxDurationSec, cancel, src)};
        if (err != DecodeError::Ok) {
            return err;
        }
        if (src.sampleRateHz == 0U || src.samples.empty() ||
            src.sampleRateHz == targetSampleRateHz) {
            outPcm = std::move(src);
            outPcm.sampleRateHz = targetSampleRateHz;
            return DecodeError::Ok;
        }

        const double ratio{
            static_cast<double>(src.sampleRateHz) / static_cast<double>(targetSampleRateHz)};
        const std::size_t outCount{
            static_cast<std::size_t>(static_cast<double>(src.samples.size()) / ratio)};
        outPcm.sampleRateHz = targetSampleRateHz;
        outPcm.durationMs = src.durationMs;
        outPcm.samples.resize(outCount);
        for (std::size_t i{0U}; i < outCount; ++i) {
            const double pos{static_cast<double>(i) * ratio};
            const std::size_t idx0{static_cast<std::size_t>(pos)};
            const std::size_t idx1{(idx0 + 1U < src.samples.size()) ? (idx0 + 1U) : idx0};
            const double frac{pos - static_cast<double>(idx0)};
            const double val{(static_cast<double>(src.samples[idx0]) * (1.0 - frac)) +
                             (static_cast<double>(src.samples[idx1]) * frac)};
            outPcm.samples[i] = static_cast<std::int16_t>(val);
        }
        return DecodeError::Ok;
    }
};

/// @brief Convert a MediaDecoderBackend enumerator to its canonical ASCII slug.
/// @param[in] backend Backend policy to format.
/// @return Non-owning ASCII view ("auto", "ffmpeg", "gstreamer", "ffmpeg-cli", "gstreamer-cli", "none").
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] std::string_view decoderBackendName(MediaDecoderBackend backend) noexcept;

/// @brief Parse an ASCII backend slug case-insensitively.
/// @param[in] text Input backend slug.
/// @param[out] outBackend Populated when parsing succeeds.
/// @return True if text matched a known backend; false otherwise.
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] bool parseDecoderBackend(std::string_view text,
                                       MediaDecoderBackend& outBackend) noexcept;

} // namespace tfm::media
