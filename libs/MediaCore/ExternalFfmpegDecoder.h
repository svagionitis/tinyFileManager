/// @file ExternalFfmpegDecoder.h
/// @brief Zero-build-dep IMediaDecoder invoking system ffmpeg via safe ProcessPipe.
#pragma once

#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "IMediaDecoder.h"

namespace tfm::file {
class CancelToken;
} // namespace tfm::file

namespace tfm::media {

/// @class ExternalFfmpegDecoder
/// @brief Subprocess pipe adapter invoking ffmpeg without a shell.
class ExternalFfmpegDecoder final : public IMediaDecoder {
public:
    /// @brief Construct an ExternalFfmpegDecoder with optional explicit binary path.
    /// @param[in] ffmpegPath Explicit path to ffmpeg executable (empty = search PATH).
    /// @param[in] timeoutMs Per-invocation wall-clock timeout in milliseconds.
    explicit ExternalFfmpegDecoder(std::string_view ffmpegPath = {},
                                   std::uint32_t timeoutMs = 30000U);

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

private:
    std::string exePath_{};
    std::uint32_t timeoutMs_{30000U};
};

} // namespace tfm::media
