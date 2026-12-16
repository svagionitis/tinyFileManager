/// @file ExternalGStreamerProbe.h
/// @brief Non-programmatic CLI `gst-discoverer-1.0 -v` subprocess IMediaProbe.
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

/// @class ExternalGStreamerProbe
/// @brief Invokes `gst-discoverer-1.0 -v` via ProcessPipe and parses structured output.
class ExternalGStreamerProbe final : public IMediaProbe {
public:
    static constexpr std::size_t kMaxOutputBytes{512U * 1024U};

    /// @brief Construct probe with optional explicit gst-discoverer-1.0 executable path.
    /// @param[in] explicitBinary Optional full path to gst-discoverer-1.0(.exe); empty searches PATH.
    explicit ExternalGStreamerProbe(std::string explicitBinary = {});

    /// @brief Return true if gst-discoverer-1.0 executable is resolvable and runnable.
    [[nodiscard]] bool isAvailable() const;

    /// @brief Return canonical backend identifier ("gst-discoverer").
    [[nodiscard]] std::string_view backendName() const noexcept;

    /// @copydoc IMediaProbe::probe
    [[nodiscard]] ProbeError probe(const tfm::file::IFileSystem& fs,
                                   std::string_view path,
                                   TechInfo& outInfo) const override;

    /// @brief Parse raw `gst-discoverer-1.0 -v` stdout text (zero std::regex).
    /// @param[in] text Raw UTF-8 stdout from gst-discoverer-1.0.
    /// @param[out] outInfo Populated on success.
    /// @return True if at least one valid container/stream property was parsed.
    [[nodiscard]] static bool parseDiscovererOutput(std::string_view text, TechInfo& outInfo);

private:
    std::string explicitBinary_{};
};

} // namespace tfm::media
