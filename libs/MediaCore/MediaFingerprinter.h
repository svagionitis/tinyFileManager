/// @file MediaFingerprinter.h
/// @brief High-level perceptual video and audio fingerprinting orchestrator for MediaCore.
#pragma once

#include <cstddef>
#include <cstdint>

#include <memory>
#include <string_view>
#include <vector>

#include "IMediaDecoder.h"
#include "PerceptualHash.h"

namespace tfm::file {
class CancelToken;
class IFileSystem;
} // namespace tfm::file

namespace tfm::media {

/// @struct MediaFingerprint
/// @brief Compact perceptual fingerprint produced by MediaFingerprinter.
struct MediaFingerprint final {
    MediaFpKind kind{MediaFpKind::VideoPhash};          ///< Fingerprint type (video or audio).
    std::uint32_t algoVersion{kPerceptualAlgoVersion};  ///< Algorithm version for cache safety.
    std::uint64_t durationMs{0U};                       ///< Media duration in milliseconds.
    std::vector<std::uint64_t> videoPhashes{};          ///< Temporal 64-bit 2D DCT pHashes.
    std::vector<std::uint64_t> videoDhashes{};          ///< Temporal 64-bit gradient dHashes.
    std::vector<std::uint32_t> audioSubHashes{};        ///< 32-bit Haitsma-Kalker audio frames.
};

/// @class MediaFingerprinter
/// @brief Combines IMediaDecoder (native C-API, CLI pipe, or BuiltinWav) with PerceptualHash.
class MediaFingerprinter final {
public:
    static constexpr std::size_t kDefaultVideoSamples{16U};
    static constexpr std::uint32_t kDefaultAudioMaxSec{120U};

    /// @brief Generate normalized video sampling timestamps across 10%..85% of duration.
    /// @param[in] durationMs Total video duration in milliseconds (0 -> fallback short offsets).
    /// @param[in] sampleCount Desired number of sample frames (clamped to [1, kMaxVideoFpFrames]).
    /// @return Sorted timestamps in milliseconds.
    [[nodiscard]] static std::vector<std::uint64_t> sampleTimestamps(
        std::uint64_t durationMs,
        std::size_t sampleCount = kDefaultVideoSamples);

    /// @brief Instantiate an IMediaDecoder according to the requested backend policy.
    /// @param[in] backend Backend preference (Auto, Ffmpeg, GStreamer, FfmpegCli, GStreamerCli, BuiltinOnly).
    /// @param[in] ffmpegPath Optional explicit ffmpeg executable path for CLI fallback.
    /// @param[in] gstPath Optional explicit gst-launch-1.0 executable path for CLI fallback.
    /// @return Ready IMediaDecoder instance, or nullptr if BuiltinOnly or no backend is available.
    [[nodiscard]] static std::unique_ptr<IMediaDecoder> createDecoder(
        MediaDecoderBackend backend,
        std::string_view ffmpegPath = {},
        std::string_view gstPath = {});

    /// @brief Extract a temporal video pHash + dHash fingerprint using the supplied IMediaDecoder.
    /// @param[in] decoder Active IMediaDecoder backend.
    /// @param[in] path OS path to the video file.
    /// @param[in] durationMs Known video duration in milliseconds (0 if unknown).
    /// @param[in] cancel Cooperative cancellation token.
    /// @param[out] outFp Populated with videoPhashes, videoDhashes, and durationMs on Ok.
    /// @param[in] sampleCount Number of frames to sample across the video body.
    /// @return DecodeError::Ok on success, or an error status.
    [[nodiscard]] static DecodeError fingerprintVideo(
        const IMediaDecoder& decoder,
        std::string_view path,
        std::uint64_t durationMs,
        const tfm::file::CancelToken& cancel,
        MediaFingerprint& outFp,
        std::size_t sampleCount = kDefaultVideoSamples);

    /// @brief Extract an audio acoustic sub-fingerprint using BuiltinWavDecoder or extDecoder.
    /// @details Automatically uses zero-dependency BuiltinWavDecoder for RIFF/WAVE files via fs,
    ///          falling back to extDecoder for compressed formats (MP3, FLAC, AAC, Opus, etc.).
    /// @param[in] fs Filesystem seam used for WAV probing/decoding.
    /// @param[in] extDecoder Optional external/native IMediaDecoder (may be nullptr).
    /// @param[in] path File path to fingerprint.
    /// @param[in] durationMs Optional known duration in milliseconds (0 = derive from decoded PCM).
    /// @param[in] cancel Cooperative cancellation token.
    /// @param[out] outFp Populated with audioSubHashes and durationMs on Ok.
    /// @param[in] maxDurationSec Maximum audio duration to decode in seconds.
    /// @return DecodeError::Ok on success, or an error status.
    [[nodiscard]] static DecodeError fingerprintAudio(
        const tfm::file::IFileSystem& fs,
        const IMediaDecoder* extDecoder,
        std::string_view path,
        std::uint64_t durationMs,
        const tfm::file::CancelToken& cancel,
        MediaFingerprint& outFp,
        std::uint32_t maxDurationSec = kDefaultAudioMaxSec);
};

} // namespace tfm::media
