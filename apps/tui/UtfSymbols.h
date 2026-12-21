/// @file UtfSymbols.h
/// @brief Dual UTF-8/ASCII glyph tables, fractional progress bars, and Braille helpers for tfm-tui.
#pragma once

#include <cstddef>
#include <cstdint>

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace tfm::tui {

/// @enum TuiGlyphMode
/// @brief Active terminal glyph rendering mode (7-bit ASCII or modern UTF-8 + Braille).
enum class TuiGlyphMode : std::uint8_t { Ascii = 0U, Utf8 };

namespace symbols {

// Rounded box-drawing characters (UTF-8)
inline constexpr std::string_view kBoxTopLeft{"\xE2\x95\xAD"};     // U+256D
inline constexpr std::string_view kBoxTopRight{"\xE2\x95\xAE"};    // U+256E
inline constexpr std::string_view kBoxBottomLeft{"\xE2\x95\xB0"};  // U+2570
inline constexpr std::string_view kBoxBottomRight{"\xE2\x95\xAF"}; // U+256F
inline constexpr std::string_view kBoxHoriz{"\xE2\x94\x80"};       // U+2500
inline constexpr std::string_view kBoxVert{"\xE2\x94\x82"};        // U+2502

// Selection and status badges (UTF-8)
inline constexpr std::string_view kCursorUtf8{"\xE2\x96\xB8"};     // U+25B8
inline constexpr std::string_view kBadgeDot{"\xE2\x97\x8F"};       // U+25CF
inline constexpr std::string_view kBadgeOpen{"\xE2\x97\x8B"};      // U+25CB
inline constexpr std::string_view kBadgeCheck{"\xE2\x9C\x94"};     // U+2714
inline constexpr std::string_view kBadgeCross{"\xE2\x9C\x96"};     // U+2716

// Fractional horizontal progress blocks (0/8 .. 8/8)
inline constexpr std::array<std::string_view, 9U> kBlocksH{
    " ",
    "\xE2\x96\x8F", // 1/8
    "\xE2\x96\x8E", // 2/8
    "\xE2\x96\x8D", // 3/8
    "\xE2\x96\x8C", // 4/8
    "\xE2\x96\x8B", // 5/8
    "\xE2\x96\x8A", // 6/8
    "\xE2\x96\x89", // 7/8
    "\xE2\x96\x88"  // 8/8
};

// 10-frame Braille spinner (U+2800..U+28FF, 3-byte UTF-8, display width 1)
inline constexpr std::array<std::string_view, 10U> kBrailleSpinner{
    "\xE2\xA0\x8B", // U+280B
    "\xE2\xA0\x99", // U+2819
    "\xE2\xA0\xB9", // U+2839
    "\xE2\xA0\xB8", // U+2838
    "\xE2\xA0\xBC", // U+283C
    "\xE2\xA0\xB4", // U+2834
    "\xE2\xA0\xA6", // U+2826
    "\xE2\xA0\xA7", // U+2827
    "\xE2\xA0\x87", // U+2807
    "\xE2\xA0\x8F"  // U+280F
};

// 4-frame ASCII fallback spinner
inline constexpr std::array<std::string_view, 4U> kAsciiSpinner{"|", "/", "-", "\\"};

/// @brief Return the active cursor prefix for list rows in the given glyph mode.
/// @param[in] mode Active TuiGlyphMode.
/// @return Cursor string (`"> "` in ASCII, `"\xE2\x96\xB8 "` in UTF-8).
[[nodiscard]] inline std::string_view cursorPrefix(TuiGlyphMode mode) noexcept {
    return (mode == TuiGlyphMode::Utf8) ? "\xE2\x96\xB8 " : "> ";
}

/// @brief Return the animated spinner frame for tick in the given glyph mode.
/// @param[in] mode Active TuiGlyphMode.
/// @param[in] tick Monotonic animation frame counter.
/// @return 1-column spinner glyph (Braille in UTF-8, ASCII in Ascii mode).
[[nodiscard]] inline std::string_view spinnerFrame(TuiGlyphMode mode, std::size_t tick) noexcept {
    if (mode == TuiGlyphMode::Utf8) {
        return kBrailleSpinner[tick % kBrailleSpinner.size()];
    }
    return kAsciiSpinner[tick % kAsciiSpinner.size()];
}

/// @brief Render a smooth fractional UTF-8 progress bar of given cell width.
/// @param[in] ratio Progress ratio clamped to [0.0, 1.0].
/// @param[in] width Number of character cells.
/// @return UTF-8 progress bar string.
[[nodiscard]] inline std::string renderProgressBar(double ratio, std::size_t width) {
    if (width == 0U) {
        return {};
    }
    const double clamped{(ratio < 0.0) ? 0.0 : ((ratio > 1.0) ? 1.0 : ratio)};
    const double exactEighths{clamped * static_cast<double>(width * 8U)};
    const std::size_t totalEighths{static_cast<std::size_t>(exactEighths)};
    const std::size_t fullCells{totalEighths / 8U};
    const std::size_t remEighths{totalEighths % 8U};

    std::string out{};
    out.reserve(width * 3U);
    for (std::size_t i{0U}; i < width; ++i) {
        if (i < fullCells) {
            out.append(kBlocksH[8U]);
        } else if ((i == fullCells) && (remEighths > 0U)) {
            out.append(kBlocksH[remEighths]);
        } else {
            out.push_back(' ');
        }
    }
    return out;
}

/// @brief Render a deterministic ASCII progress bar of given cell width.
/// @param[in] ratio Progress ratio clamped to [0.0, 1.0].
/// @param[in] width Number of character cells.
/// @return 7-bit ASCII progress bar string using '#' and '-'.
[[nodiscard]] inline std::string renderAsciiBar(double ratio, std::size_t width) {
    if (width == 0U) {
        return {};
    }
    const double clamped{(ratio < 0.0) ? 0.0 : ((ratio > 1.0) ? 1.0 : ratio)};
    const std::size_t filled{static_cast<std::size_t>(clamped * static_cast<double>(width))};
    std::string out(width, '-');
    for (std::size_t i{0U}; (i < filled) && (i < width); ++i) {
        out[i] = '#';
    }
    return out;
}

/// @brief Encode a pair of 0..4 vertical sample levels into one 3-byte UTF-8 Braille cell.
/// @param[in] leftLevel Left column height clamped to [0, 4].
/// @param[in] rightLevel Right column height clamped to [0, 4].
/// @return 3-byte UTF-8 Braille Pattern character (U+2800..U+28FF).
[[nodiscard]] inline std::string encodeBraillePair(std::uint8_t leftLevel,
                                                   std::uint8_t rightLevel) {
    // Braille dot bit masks from bottom row to top row:
    // Left column: dot 7 (0x40), dot 3 (0x04), dot 2 (0x02), dot 1 (0x01)
    // Right column: dot 8 (0x80), dot 6 (0x20), dot 5 (0x10), dot 4 (0x08)
    constexpr std::array<std::uint8_t, 5U> kLeftMasks{0x00U, 0x40U, 0x44U, 0x46U, 0x47U};
    constexpr std::array<std::uint8_t, 5U> kRightMasks{0x00U, 0x80U, 0xA0U, 0xB0U, 0xB8U};
    const std::uint8_t l{(leftLevel > 4U) ? static_cast<std::uint8_t>(4U) : leftLevel};
    const std::uint8_t r{(rightLevel > 4U) ? static_cast<std::uint8_t>(4U) : rightLevel};
    const std::uint32_t cp{0x2800U + static_cast<std::uint32_t>(kLeftMasks[l] | kRightMasks[r])};
    std::string out(3U, '\0');
    out[0U] = static_cast<char>(0xE0U | ((cp >> 12U) & 0x0FU));
    out[1U] = static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU));
    out[2U] = static_cast<char>(0x80U | (cp & 0x3FU));
    return out;
}

/// @brief Render a compact sparkline from normalized [0.0, 1.0] samples in UTF-8 Braille or ASCII.
/// @param[in] samples Normalized values in [0.0, 1.0].
/// @param[in] mode Active TuiGlyphMode (Braille 2x4 dots in Utf8, 5-level ASCII in Ascii).
/// @return Sparkline string (empty if samples is empty).
[[nodiscard]] inline std::string renderBrailleSparkline(const std::vector<double>& samples,
                                                        TuiGlyphMode mode) {
    if (samples.empty()) {
        return {};
    }
    auto toLevel = [](double v) noexcept -> std::uint8_t {
        const double c{(v < 0.0) ? 0.0 : ((v > 1.0) ? 1.0 : v)};
        return static_cast<std::uint8_t>(c * 4.0 + 0.5);
    };
    if (mode == TuiGlyphMode::Ascii) {
        constexpr std::string_view kLevels{" .:-=#"};
        std::string out{};
        out.reserve(samples.size());
        for (const double v : samples) {
            const std::uint8_t lv{toLevel(v)};
            const std::size_t idx{(lv < kLevels.size()) ? static_cast<std::size_t>(lv)
                                                        : (kLevels.size() - 1U)};
            out.push_back(kLevels[idx]);
        }
        return out;
    }

    std::string out{};
    out.reserve(((samples.size() + 1U) / 2U) * 3U);
    for (std::size_t i{0U}; i < samples.size(); i += 2U) {
        const std::uint8_t l{toLevel(samples[i])};
        const std::uint8_t r{
            (i + 1U < samples.size()) ? toLevel(samples[i + 1U]) : static_cast<std::uint8_t>(0U)};
        out.append(encodeBraillePair(l, r));
    }
    return out;
}

/// @brief Return a single-cell icon glyph for a TUI navigation tab (zero-heap, noexcept).
/// @param[in] tabIndex 0-based tab index (0=Files .. 7=Storage).
/// @param[in] mode Active TuiGlyphMode.
/// @return 1-column UTF-8 or 7-bit ASCII tab glyph.
[[nodiscard]] constexpr std::string_view tabGlyph(std::uint8_t tabIndex,
                                                  TuiGlyphMode mode) noexcept {
    constexpr std::array<std::string_view, 8U> kUtf8{
        "\xE2\x96\xA4", // 0: Files (U+25A4)
        "\xE2\x96\xB6", // 1: Movies (U+25B6)
        "\xE2\x96\xA3", // 2: TV Shows (U+25A3)
        "\xE2\x99\xAA", // 3: Music (U+266A)
        "\xE2\x87\x84", // 4: Sync (U+21C4)
        "\xE2\x9A\x99", // 5: Tasks (U+2699)
        "\xE2\xA7\x89", // 6: Duplicates (U+29C9)
        "\xE2\x96\xA6"  // 7: Storage (U+25A6)
    };
    constexpr std::array<std::string_view, 8U> kAscii{"F", "M", "T", "A", "S", "K", "D", "U"};
    const std::size_t idx{(tabIndex < 8U) ? static_cast<std::size_t>(tabIndex) : 0U};
    return (mode == TuiGlyphMode::Utf8) ? kUtf8[idx] : kAscii[idx];
}

/// @brief Return a single-cell watched/unwatched indicator glyph (zero-heap, noexcept).
/// @param[in] watched True if item is watched.
/// @param[in] mode Active TuiGlyphMode.
/// @return 1-column UTF-8 or ASCII glyph.
[[nodiscard]] constexpr std::string_view watchedGlyph(bool watched,
                                                      TuiGlyphMode mode) noexcept {
    if (mode == TuiGlyphMode::Utf8) {
        return watched ? kBadgeDot : kBadgeOpen;
    }
    return watched ? "*" : "-";
}

/// @brief Return a single-cell locked (`<lockdata>`) indicator glyph (zero-heap, noexcept).
/// @param[in] mode Active TuiGlyphMode.
/// @return 1-column UTF-8 or ASCII glyph.
[[nodiscard]] constexpr std::string_view lockedGlyph(TuiGlyphMode mode) noexcept {
    return (mode == TuiGlyphMode::Utf8) ? "\xE2\x97\x86" : "L";
}

} // namespace symbols

} // namespace tfm::tui
