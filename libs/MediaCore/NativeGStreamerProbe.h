/// @file NativeGStreamerProbe.h
/// @brief Programmatic in-process GStreamer 1.0 (GstDiscoverer) IMediaProbe.
#pragma once

#include <string_view>

#include "IMediaProbe.h"
#include "MediaEntities.h"

namespace tfm::file {
class IFileSystem;
} // namespace tfm::file

namespace tfm::media {

/// @class NativeGStreamerProbe
/// @brief Direct in-process GStreamer 1.0 GstDiscoverer technical metadata probe.
/// @details Compiles cleanly as an unavailable stub when TFM_HAS_GSTREAMER is not defined.
class NativeGStreamerProbe final : public IMediaProbe {
public:
    /// @brief Return true if compiled with GStreamer pbutils (GstDiscoverer) support.
    [[nodiscard]] bool isAvailable() const noexcept;

    /// @brief Return canonical backend identifier ("native-gstreamer").
    [[nodiscard]] std::string_view backendName() const noexcept;

    /// @copydoc IMediaProbe::probe
    [[nodiscard]] ProbeError probe(const tfm::file::IFileSystem& fs,
                                   std::string_view path,
                                   TechInfo& outInfo) const override;
};

} // namespace tfm::media
