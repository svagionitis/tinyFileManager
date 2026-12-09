/// @file NativeFfmpegDecoder.h
/// @brief Programmatic in-process FFmpeg (libav*) IMediaDecoder (enabled via TFM_ENABLE_FFMPEG).
#pragma once

#include <cstdint>

#include <string_view>
#include <vector>

#include "IMediaDecoder.h"

namespace tfm::file {
class CancelToken;
} // namespace tfm::file

namespace tfm::media {

/// @class NativeFfmpegDecoder
/// @brief Direct in-process libavformat/libavcodec/libswscale/libswresample decoder.
/// @details When TFM_HAS_FFMPEG is not defined, compiles cleanly as an unavailable stub.
class NativeFfmpegDecoder final : public IMediaDecoder {
public:
    /// @copydoc IMediaDecoder::isAvailable
    [[nodiscard]] bool isAvailable() const noexcept override;

    /// @copydoc IMediaDecoder::backendName
    [[nodiscard]] std::string_view backendName() const noexcept override;

    /// @copydoc IMediaDecoder::decodeVideoFrames
    [[nodiscard]] DecodeError decodeVideoFrames(
        std::string_view path,
        const std::vector<std::uint64_t>& timestampsMs,
        const tfm::file::CancelToken& cancel,
        std::vector<VideoFrame32>& outFrames) const override;

    /// @copydoc IMediaDecoder::decodeAudioPcm
    [[nodiscard]] DecodeError decodeAudioPcm(
        std::string_view path,
        std::uint32_t maxDurationSec,
        const tfm::file::CancelToken& cancel,
        AudioPcmBuffer& outPcm) const override;
};

} // namespace tfm::media
