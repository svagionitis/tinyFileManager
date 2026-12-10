/// @file ExternalWhisperGenerator.h
/// @brief Zero-build-dep whisper-cli subprocess ISubtitleGenerator over ProcessPipe.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "ISubtitleGenerator.h"

namespace tfm::media {

/// @class ExternalWhisperGenerator
/// @brief Invokes whisper-cli via safe argv[] ProcessPipe with rolling-chunk live cue support.
class ExternalWhisperGenerator final : public ISubtitleGenerator {
public:
    /// @brief Construct an ExternalWhisperGenerator probing whisper-cli or an explicit binary.
    /// @param[in] explicitPath Optional explicit path to whisper-cli executable.
    explicit ExternalWhisperGenerator(std::string_view explicitPath = {});

    /// @copydoc ISubtitleGenerator::isAvailable
    [[nodiscard]] bool isAvailable() const noexcept override { return available_; }

    /// @copydoc ISubtitleGenerator::backendName
    [[nodiscard]] std::string_view backendName() const noexcept override {
        return "whisper-cli";
    }

    /// @copydoc ISubtitleGenerator::generate
    [[nodiscard]] AsrError generate(const tfm::file::IFileSystem& fs,
                                    const IMediaDecoder* decoder,
                                    std::string_view mediaPath,
                                    const AsrOptions& opts,
                                    const tfm::file::CancelToken& cancel,
                                    std::vector<SubtitleCue>& outCues,
                                    CueStreamFn onCue = {}) const override;

private:
    std::string exePath_{};
    bool available_{false};
};

} // namespace tfm::media
