/// @file BuiltinMediaProbe.h
/// @brief Zero-dependency binary container header probe for MP4 (ISO BMFF) and MKV (EBML).
#pragma once

#include <cstddef>
#include <cstdint>

#include <string_view>

#include "IMediaProbe.h"
#include "MediaEntities.h"

namespace tfm::file {
class IFileSystem;
} // namespace tfm::file

namespace tfm::media {

/// @class BuiltinMediaProbe
/// @brief Lightweight MP4 and MKV header parser with strict bounds and nesting depth caps.
class BuiltinMediaProbe final : public IMediaProbe {
public:
    static constexpr std::size_t kMaxBoxDepth{16U};
    static constexpr std::size_t kMaxProbeBytes{256U * 1024U};
    static constexpr std::size_t kMaxStreamsPerKind{64U};
    static constexpr std::size_t kMaxTrackNameLen{128U};

    /// @copydoc IMediaProbe::probe
    [[nodiscard]] ProbeError probe(const tfm::file::IFileSystem& fs,
                                   std::string_view path,
                                   TechInfo& outInfo) const override;

    /// @brief Probe a raw in-memory media header buffer directly (ideal for fuzzing/unit tests).
    /// @param[in] data Pointer to container header bytes.
    /// @param[in] len Number of valid bytes in data.
    /// @param[out] outInfo Populated on ProbeError::Ok.
    /// @return ProbeError::Ok on success, or an error code on malformed/unsupported input.
    [[nodiscard]] static ProbeError probeBytes(const std::uint8_t* data,
                                               std::size_t len,
                                               TechInfo& outInfo);
};

} // namespace tfm::media
