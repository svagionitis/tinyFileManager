/// @file CompositeMediaProbe.h
/// @brief Multi-backend IMediaProbe orchestrating DiscProbeHelper, FFmpeg, GStreamer, and Builtin.
#pragma once

#include <string>
#include <string_view>

#include "BuiltinMediaProbe.h"
#include "ExternalFfmpegProbe.h"
#include "ExternalGStreamerProbe.h"
#include "IMediaProbe.h"
#include "MediaEntities.h"
#include "NativeFfmpegProbe.h"
#include "NativeGStreamerProbe.h"

namespace tfm::file {
class IFileSystem;
} // namespace tfm::file

namespace tfm::media {

/// @struct CompositeProbeConfig
/// @brief Backend selection policy and optional explicit CLI binary paths.
struct CompositeProbeConfig final {
    MediaProbeBackend backend{MediaProbeBackend::Auto};
    std::string ffprobePath{};
    std::string gstDiscovererPath{};
};

/// @class CompositeMediaProbe
/// @brief Unified IMediaProbe resolving BDMV/VIDEO_TS/ISO discs and cascading across 5 backends.
class CompositeMediaProbe final : public IMediaProbe {
public:
    /// @brief Construct composite probe with selected backend policy and optional CLI paths.
    /// @param[in] config Backend policy and executable overrides.
    explicit CompositeMediaProbe(CompositeProbeConfig config = {});

    /// @copydoc IMediaProbe::probe
    [[nodiscard]] ProbeError probe(const tfm::file::IFileSystem& fs,
                                   std::string_view path,
                                   TechInfo& outInfo) const override;

    /// @brief Convert MediaProbeBackend to its canonical ASCII config/CLI slug (zero-heap).
    /// @param[in] backend Backend enumerator.
    /// @return Static ASCII slug ("auto", "native-ffmpeg", "native-gstreamer", "ffprobe", "gst-discoverer", "builtin").
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static std::string_view probeBackendName(MediaProbeBackend backend) noexcept;

    /// @brief Parse MediaProbeBackend from an ASCII slug case-insensitively (zero-heap).
    /// @param[in] text Input slug.
    /// @param[out] outBackend Populated on success.
    /// @return True if matched; false otherwise.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool parseProbeBackend(std::string_view text,
                                                MediaProbeBackend& outBackend) noexcept;

private:
    [[nodiscard]] ProbeError runSingleBackend(MediaProbeBackend backend,
                                              const tfm::file::IFileSystem& fs,
                                              std::string_view targetPath,
                                              TechInfo& outInfo) const;

    CompositeProbeConfig config_{};
    NativeFfmpegProbe nativeFfmpeg_{};
    NativeGStreamerProbe nativeGst_{};
    ExternalFfmpegProbe extFfmpeg_{};
    ExternalGStreamerProbe extGst_{};
    BuiltinMediaProbe builtin_{};
};

} // namespace tfm::media
