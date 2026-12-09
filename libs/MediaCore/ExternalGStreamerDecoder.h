/// @file ExternalGStreamerDecoder.h
/// @brief Zero-build-dep IMediaDecoder invoking system gst-launch-1.0 via safe ProcessPipe.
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

/// @class ExternalGStreamerDecoder
/// @brief Subprocess pipe adapter invoking gst-launch-1.0 without a shell.
class ExternalGStreamerDecoder final : public IMediaDecoder {
public:
    /// @brief Construct an ExternalGStreamerDecoder with optional explicit binary path.
    /// @param[in] gstLaunchPath Explicit path to gst-launch-1.0 (empty = search PATH).
    /// @param[in] timeoutMs Per-invocation wall-clock timeout in milliseconds.
    explicit ExternalGStreamerDecoder(std::string_view gstLaunchPath = {},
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
