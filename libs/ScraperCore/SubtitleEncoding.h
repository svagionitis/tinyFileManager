/// @file SubtitleEncoding.h
/// @brief Zero-dependency subtitle encoding detection and UTF-8 normalization (no ICU/regex).
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>

#include "ScraperValueObjects.h"

namespace tfm::scraper {

/// @enum SubtitleEncoding
/// @brief Supported input character encodings for subtitle payload normalization.
enum class SubtitleEncoding : std::uint8_t {
    Auto = 0U,   ///< Detect BOM, valid UTF-8, or fallback codepage.
    Utf8,        ///< UTF-8 (strips optional BOM).
    Utf16Le,     ///< UTF-16 little-endian.
    Utf16Be,     ///< UTF-16 big-endian.
    Windows1253, ///< Greek legacy codepage (CP1253).
    Windows1252, ///< Western European legacy codepage (CP1252).
    Windows1251, ///< Cyrillic legacy codepage (CP1251).
    Windows1250, ///< Central European legacy codepage (CP1250).
    Windows1256, ///< Arabic legacy codepage (CP1256).
    Iso88591     ///< Latin-1 byte-to-codepoint identity mapping.
};

/// @enum EncodingPolicy
/// @brief Controls whether SubtitleDownloader::saveSidecar() transcodes legacy encodings.
enum class EncodingPolicy : std::uint8_t {
    RequireUtf8 = 0U, ///< Strict raw byte check (existing behavior).
    NormalizeToUtf8   ///< Auto-detect and normalize payload to clean UTF-8 with LF endings.
};

/// @struct EncodingConvertResult
/// @brief Result returned by normalizeSubtitleUtf8().
struct EncodingConvertResult final {
    bool ok{false};                                    ///< True on valid decode and UTF-8 output.
    SubtitleEncoding detected{SubtitleEncoding::Utf8}; ///< Encoding detected or selected.
    bool converted{false};                             ///< True when bytes changed.
    std::string text{};                                ///< Clean UTF-8 text (zero NUL bytes).
};

/// @brief Validate strict RFC 3629 UTF-8 byte sequence (zero-heap, noexcept).
/// @param[in] bytes Input byte slice.
/// @return True iff valid UTF-8 with no overlong encodings, surrogates, or > U+10FFFF.
[[nodiscard]] bool isValidUtf8(std::string_view bytes) noexcept;

/// @brief Pick default legacy 8-bit fallback encoding for a subtitle language (zero-heap).
/// @param[in] lang Subtitle language code (e.g. "el" -> Windows1253).
/// @return SubtitleEncoding::Windows1253 for Greek, else SubtitleEncoding::Windows1252.
[[nodiscard]] SubtitleEncoding defaultFallbackForLang(LanguageCode lang) noexcept;

/// @brief Detect subtitle encoding from BOM, UTF-8 validity, or fallback (zero-heap, noexcept).
/// @param[in] bytes Raw subtitle bytes.
/// @param[in] fallback Codepage returned when no BOM and bytes are not valid UTF-8.
/// @return Detected SubtitleEncoding (never returns Auto).
[[nodiscard]] SubtitleEncoding detectSubtitleEncoding(
    std::string_view bytes,
    SubtitleEncoding fallback = SubtitleEncoding::Windows1252) noexcept;

/// @brief Heuristic 8-bit codepage detector scanning at most 64 KiB (zero-heap, noexcept).
/// @param[in] bytes Raw non-UTF-8 subtitle bytes.
/// @param[in] fallback Codepage returned when sample is too short or ambiguous.
/// @param[out] outConfidence Optional normalized confidence in [0.0F, 1.0F].
/// @return Detected SubtitleEncoding (never returns Auto).
[[nodiscard]] SubtitleEncoding detectEncodingSample(
    std::string_view bytes,
    SubtitleEncoding fallback = SubtitleEncoding::Windows1252,
    float* outConfidence = nullptr) noexcept;

/// @brief Detect and normalize subtitle payload bytes to clean UTF-8 with LF line endings.
/// @param[in] rawBytes Raw subtitle bytes (non-empty, <= kMaxPayloadBytes = 4 MiB).
/// @param[in] hint Explicit encoding or SubtitleEncoding::Auto.
/// @param[in] fallback Legacy codepage used when hint == Auto and input is not UTF-8/UTF-16.
/// @return EncodingConvertResult with ok=false on empty, oversized, NUL, or malformed UTF-16 input.
[[nodiscard]] EncodingConvertResult normalizeSubtitleUtf8(
    std::string_view rawBytes,
    SubtitleEncoding hint = SubtitleEncoding::Auto,
    SubtitleEncoding fallback = SubtitleEncoding::Windows1252);

} // namespace tfm::scraper
