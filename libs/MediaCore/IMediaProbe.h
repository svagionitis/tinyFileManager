/// @file IMediaProbe.h
/// @brief Abstract media technical metadata probe seam.
#pragma once

#include <cstdint>

#include <string_view>

#include "MediaEntities.h"

namespace tfm::file {
class IFileSystem;
} // namespace tfm::file

namespace tfm::media {

/// @enum MediaProbeBackend
/// @brief Selectable probing backend policy (programmatic native libs, CLI subprocesses, or builtin).
enum class MediaProbeBackend : std::uint8_t {
    Auto = 0U,         ///< NativeFfmpeg -> NativeGStreamer -> ExternalFfmpeg -> ExternalGStreamer -> Builtin.
    NativeFfmpeg,      ///< Programmatic in-process libavformat/libavcodec (TFM_HAS_FFMPEG).
    NativeGStreamer,   ///< Programmatic in-process GstDiscoverer (TFM_HAS_GSTREAMER).
    ExternalFfmpeg,    ///< Subprocess ffprobe JSON via ProcessPipe.
    ExternalGStreamer, ///< Subprocess gst-discoverer-1.0 via ProcessPipe.
    BuiltinOnly        ///< Zero-dependency in-process binary header parser only.
};

/// @enum ProbeError
/// @brief Result status codes returned by IMediaProbe::probe().
enum class ProbeError : std::uint8_t {
    Ok = 0U,             ///< Container recognized and metadata extracted.
    IoError,             ///< Failed to read bytes from filesystem.
    UnsupportedFormat,   ///< File signature is not a supported container.
    MalformedContainer,  ///< Truncated, overflowing, or excessively nested container.
    DepthLimitExceeded   ///< Container nesting exceeded internal depth bound.
};

/// @class IMediaProbe
/// @brief Interface for extracting technical container/codec metadata from media files.
class IMediaProbe {
public:
    /// @brief Virtual destructor for polymorphic ownership.
    virtual ~IMediaProbe() = default;

    /// @brief Probe a media file via IFileSystem and populate TechInfo.
    /// @param[in] fs Filesystem seam to read from.
    /// @param[in] path Media file path.
    /// @param[out] outInfo Populated on ProbeError::Ok.
    /// @return ProbeError::Ok on success, or an error code on failure.
    [[nodiscard]] virtual ProbeError probe(const tfm::file::IFileSystem& fs,
                                           std::string_view path,
                                           TechInfo& outInfo) const = 0;
};

} // namespace tfm::media
