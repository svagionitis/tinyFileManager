/// @file SrtCodec.h
/// @brief Zero-regex SubRip (.srt) formatter/parser and 16 kHz mono WAV encoder for ASR.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

namespace tfm::media {

/// @struct SubtitleCue
/// @brief Single timed subtitle segment emitted by ASR or parsed from an .srt file.
struct SubtitleCue final {
    std::uint64_t startMs{0U}; ///< Cue start timestamp in milliseconds.
    std::uint64_t endMs{0U};   ///< Cue end timestamp in milliseconds.
    std::string text{};        ///< UTF-8 subtitle caption text.
};

/// @class SrtCodec
/// @brief Pure C++17 SubRip (.srt) codec and Whisper stdout timestamp parser (zero std::regex).
class SrtCodec final {
public:
    static constexpr std::size_t kMaxCues{50000U};
    static constexpr std::size_t kTimestampLen{12U};
    static constexpr std::uint32_t kWhisperSampleRateHz{16000U};

    /// @brief Format milliseconds as "HH:MM:SS,mmm" into a 12-byte caller buffer.
    /// @param[in] ms Timestamp in milliseconds (hours clamped at 99).
    /// @param[out] outBuf 12-byte output buffer (no NUL terminator).
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    static void formatTimestamp(std::uint64_t ms, char (&outBuf)[kTimestampLen]) noexcept;

    /// @brief Parse "HH:MM:SS,mmm" or "HH:MM:SS.mmm" into milliseconds.
    /// @param[in] text 12-char timestamp view.
    /// @param[out] outMs Populated milliseconds on success.
    /// @return True if valid timestamp; false otherwise.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool parseTimestamp(std::string_view text,
                                             std::uint64_t& outMs) noexcept;

    /// @brief Format a sequence of SubtitleCue entries into a valid UTF-8 SubRip (.srt) string.
    /// @param[in] cues Ordered cues (empty text cues are skipped; control chars stripped).
    /// @return Formatted .srt content.
    [[nodiscard]] static std::string formatSrt(const std::vector<SubtitleCue>& cues);

    /// @brief Parse a UTF-8 SubRip (.srt) document into SubtitleCue entries (bounded by kMaxCues).
    /// @param[in] srtText Raw .srt text (handles optional UTF-8 BOM and CRLF/LF).
    /// @param[out] outCues Cleared and populated on success.
    /// @return True if at least one valid cue was parsed and no NUL bytes were present.
    [[nodiscard]] static bool parseSrt(std::string_view srtText,
                                       std::vector<SubtitleCue>& outCues);

    /// @brief Parse whisper-cli stdout lines ("[HH:MM:SS.mmm --> HH:MM:SS.mmm] text").
    /// @param[in] stdoutText Captured whisper-cli stdout.
    /// @param[in] offsetMs Millisecond offset added to each parsed cue (for rolling chunks).
    /// @param[out] outCues Cleared and populated with parsed cues.
    /// @return True if at least one cue was extracted.
    [[nodiscard]] static bool parseWhisperLines(std::string_view stdoutText,
                                                std::uint64_t offsetMs,
                                                std::vector<SubtitleCue>& outCues);

    /// @brief Encode mono signed 16-bit PCM samples into a valid RIFF/WAVE byte buffer.
    /// @param[in] samples Mono s16le PCM samples.
    /// @param[in] sampleRateHz Sample rate in Hz (e.g. 16000).
    /// @param[out] outWav Cleared and populated with RIFF/WAVE bytes.
    /// @return True on success; false if sampleRateHz == 0 or samples exceed 32-bit RIFF cap.
    [[nodiscard]] static bool encodeWavMono(const std::vector<std::int16_t>& samples,
                                            std::uint32_t sampleRateHz,
                                            std::vector<std::uint8_t>& outWav);
};

} // namespace tfm::media
