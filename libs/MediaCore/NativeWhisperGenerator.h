/// @file NativeWhisperGenerator.h
/// @brief Optional in-process whisper.cpp C-API ISubtitleGenerator (TFM_ENABLE_WHISPER=ON).
#pragma once

#include <string_view>
#include <vector>

#include "ISubtitleGenerator.h"

namespace tfm::media {

/// @class NativeWhisperGenerator
/// @brief Programmatic whisper.cpp backend with real-time new_segment_callback streaming.
class NativeWhisperGenerator final : public ISubtitleGenerator {
public:
    /// @copydoc ISubtitleGenerator::isAvailable
    [[nodiscard]] bool isAvailable() const noexcept override;

    /// @copydoc ISubtitleGenerator::backendName
    [[nodiscard]] std::string_view backendName() const noexcept override {
        return "whisper-native";
    }

    /// @copydoc ISubtitleGenerator::generate
    [[nodiscard]] AsrError generate(const tfm::file::IFileSystem& fs,
                                    const IMediaDecoder* decoder,
                                    std::string_view mediaPath,
                                    const AsrOptions& opts,
                                    const tfm::file::CancelToken& cancel,
                                    std::vector<SubtitleCue>& outCues,
                                    CueStreamFn onCue = {}) const override;
};

} // namespace tfm::media
