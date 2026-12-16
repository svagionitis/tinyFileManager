/// @file DiscProbeHelper.h
/// @brief Optical disc directory/image resolver for BDMV (Blu-ray), VIDEO_TS (DVD), and ISO.
#pragma once

#include <string>
#include <string_view>

#include "IFileSystem.h"
#include "MediaValueObjects.h"

namespace tfm::media {

/// @struct DiscResolution
/// @brief Resolved optical disc metadata and primary playable stream path.
struct DiscResolution final {
    DiscFormat format{DiscFormat::None};        ///< Detected disc structure format.
    std::string mainStreamPath{};               ///< Full path to primary .m2ts/.vob stream to probe.
    bool hasBluRay3DSsif{false};                ///< True when BDMV/STREAM/SSIF contains MVC 3D streams.
};

/// @class DiscProbeHelper
/// @brief Resolves BDMV, VIDEO_TS, and ISO paths via IFileSystem without path traversal.
class DiscProbeHelper final {
public:
    /// @brief Inspect path via IFileSystem to resolve BDMV, VIDEO_TS, or ISO targets.
    /// @param[in] fs Filesystem seam.
    /// @param[in] path File or directory path.
    /// @param[out] outRes Populated resolution record.
    /// @return True if path represents a recognized optical disc layout; false for regular files.
    [[nodiscard]] static bool resolve(const tfm::file::IFileSystem& fs,
                                      std::string_view path,
                                      DiscResolution& outRes);
};

} // namespace tfm::media
