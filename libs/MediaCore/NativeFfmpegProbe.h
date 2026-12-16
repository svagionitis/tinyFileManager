/// @file NativeFfmpegProbe.h
/// @brief Programmatic in-process FFmpeg (libavformat/libavcodec) IMediaProbe.
#pragma once

#include <string_view>

#include "IMediaProbe.h"
#include "MediaEntities.h"

namespace tfm::file {
class IFileSystem;
} // namespace tfm::file

namespace tfm::media {

/// @class NativeFfmpegProbe
/// @brief Direct in-process libavformat/libavcodec technical metadata probe.
/// @details Compiles cleanly as an unavailable stub when TFM_HAS_FFMPEG is not defined.
class NativeFfmpegProbe final : public IMediaProbe {
public:
    /// @brief Return true if compiled with libavformat/libavcodec support.
    [[nodiscard]] bool isAvailable() const noexcept;

    /// @brief Return canonical backend identifier ("native-ffmpeg").
    [[nodiscard]] std::string_view backendName() const noexcept;

    /// @copydoc IMediaProbe::probe
    [[nodiscard]] ProbeError probe(const tfm::file::IFileSystem& fs,
                                   std::string_view path,
                                   TechInfo& outInfo) const override;
};

} // namespace tfm::media
