/// @file ExternalFfmpegProbe.h
/// @brief Non-programmatic CLI `ffprobe` JSON subprocess IMediaProbe.
#pragma once

#include <cstddef>

#include <string>
#include <string_view>

#include "IMediaProbe.h"
#include "MediaEntities.h"

namespace tfm::file {
class IFileSystem;
} // namespace tfm::file

namespace tfm::media {

/// @class ExternalFfmpegProbe
/// @brief Invokes `ffprobe -print_format json` via ProcessPipe and parses bounded JSON.
class ExternalFfmpegProbe final : public IMediaProbe {
public:
    static constexpr std::size_t kMaxJsonBytes{512U * 1024U};

    /// @brief Construct probe with optional explicit ffprobe executable path.
    /// @param[in] explicitBinary Optional full path to ffprobe(.exe); empty searches PATH.
    explicit ExternalFfmpegProbe(std::string explicitBinary = {});

    /// @brief Return true if ffprobe executable is resolvable and runnable.
    [[nodiscard]] bool isAvailable() const;

    /// @brief Return canonical backend identifier ("ffprobe").
    [[nodiscard]] std::string_view backendName() const noexcept;

    /// @copydoc IMediaProbe::probe
    [[nodiscard]] ProbeError probe(const tfm::file::IFileSystem& fs,
                                   std::string_view path,
                                   TechInfo& outInfo) const override;

    /// @brief Parse raw `ffprobe -print_format json -show_format -show_streams` stdout text.
    /// @param[in] jsonText Raw UTF-8 JSON output from ffprobe.
    /// @param[out] outInfo Populated on success.
    /// @return True on valid ffprobe JSON; false on syntax, depth, or size errors.
    [[nodiscard]] static bool parseFfprobeJson(std::string_view jsonText, TechInfo& outInfo);

private:
    std::string explicitBinary_{};
};

} // namespace tfm::media
