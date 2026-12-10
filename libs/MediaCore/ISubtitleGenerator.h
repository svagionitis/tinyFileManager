/// @file ISubtitleGenerator.h
/// @brief Abstract local speech-to-text (ASR) subtitle generator seam for MediaCore.
#pragma once

#include <cstdint>

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "SrtCodec.h"

namespace tfm::file {
class CancelToken;
class IFileSystem;
} // namespace tfm::file

namespace tfm::media {

class IMediaDecoder;

/// @enum AsrBackend
/// @brief Selectable local speech-to-text backend policy.
enum class AsrBackend : std::uint8_t {
    Auto = 0U,     ///< Native whisper.cpp C-API -> whisper-cli subprocess -> None.
    WhisperNative, ///< Force compiled-in whisper.cpp C-API backend.
    WhisperCli,    ///< Force external whisper-cli subprocess pipe.
    None           ///< Disable local ASR generation.
};

/// @enum AsrTaskMode
/// @brief Transcription vs English translation mode for Whisper ASR.
enum class AsrTaskMode : std::uint8_t {
    Transcribe = 0U,   ///< Transcribe spoken audio in its original language.
    TranslateToEnglish ///< Translate spoken audio directly into English subtitles.
};

/// @enum AsrError
/// @brief Status codes returned by ISubtitleGenerator::generate().
enum class AsrError : std::uint8_t {
    Ok = 0U,             ///< Transcription succeeded and produced cues.
    Unavailable,         ///< ASR backend binary or library is unavailable.
    ModelNotFound,       ///< Configured GGML model file is missing or invalid.
    DecodeFailed,        ///< Failed to extract 16 kHz mono PCM from media.
    ProcessFailed,       ///< External ASR subprocess failed.
    Timeout,             ///< ASR exceeded wall-clock timeout.
    Canceled,            ///< Cooperative cancellation requested.
    OutputLimitExceeded, ///< ASR output exceeded safety byte cap.
    ParseError           ///< ASR output contained no valid timed cues.
};

/// @struct AsrOptions
/// @brief Configuration for local speech-to-text subtitle generation.
struct AsrOptions final {
    std::string modelPath{};                        ///< Path to GGML Whisper model (.bin).
    std::string language{"auto"};                   ///< 2-letter ISO code or "auto".
    AsrTaskMode taskMode{AsrTaskMode::Transcribe};  ///< Transcribe or TranslateToEnglish.
    std::uint32_t threads{0U};                      ///< 0 = auto clamped [1..16].
    std::uint32_t chunkSeconds{0U};                 ///< 0 = full pass; >0 = rolling live chunks.
    std::uint32_t maxDurationSec{0U};               ///< 0 = full media; >0 = cap duration.
    std::uint32_t timeoutMs{300000U};               ///< Hard timeout per invocation.
};

/// @brief Callback invoked incrementally as each spoken SubtitleCue is recognized.
using CueStreamFn = std::function<void(const SubtitleCue&)>;

/// @class ISubtitleGenerator
/// @brief Zero-Qt abstract interface for offline and live speech-to-text subtitle generation.
class ISubtitleGenerator {
public:
    /// @brief Virtual destructor for polymorphic ownership.
    virtual ~ISubtitleGenerator() = default;

    /// @brief Check whether this ASR backend is available on the current host.
    [[nodiscard]] virtual bool isAvailable() const noexcept = 0;

    /// @brief Return a static ASCII identifier for this backend.
    [[nodiscard]] virtual std::string_view backendName() const noexcept = 0;

    /// @brief Transcribe or translate audio into timed SubtitleCues with optional live streaming.
    /// @param[in] fs Filesystem seam used for WAV reading and model presence checks.
    /// @param[in] decoder Optional IMediaDecoder for compressed video/audio (may be nullptr for WAV).
    /// @param[in] mediaPath Input media file path.
    /// @param[in] opts Model path, language, task mode, chunking, and timeout bounds.
    /// @param[in] cancel Cooperative cancellation token.
    /// @param[out] outCues Cleared and populated with timed cues on AsrError::Ok.
    /// @param[in] onCue Optional live streaming callback fired as each cue is recognized.
    /// @return AsrError::Ok on success, or deterministic error status.
    [[nodiscard]] virtual AsrError generate(const tfm::file::IFileSystem& fs,
                                            const IMediaDecoder* decoder,
                                            std::string_view mediaPath,
                                            const AsrOptions& opts,
                                            const tfm::file::CancelToken& cancel,
                                            std::vector<SubtitleCue>& outCues,
                                            CueStreamFn onCue = {}) const = 0;
};

/// @brief Convert AsrBackend to its canonical lowercase ASCII slug.
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] std::string_view asrBackendName(AsrBackend backend) noexcept;

/// @brief Parse an ASCII ASR backend slug ("auto", "whisper", "whisper-cli", "none").
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] bool parseAsrBackend(std::string_view text, AsrBackend& outBackend) noexcept;

/// @brief Instantiate an ISubtitleGenerator matching the requested backend policy.
/// @param[in] backend Backend preference.
/// @param[in] whisperCliPath Optional explicit whisper-cli executable path.
/// @return Ready ISubtitleGenerator, or nullptr when unavailable or AsrBackend::None.
[[nodiscard]] std::unique_ptr<ISubtitleGenerator> createSubGenerator(
    AsrBackend backend,
    std::string_view whisperCliPath = {});

} // namespace tfm::media
