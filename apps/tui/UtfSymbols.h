/// @file UtfSymbols.h
/// @brief UTF-8 box-drawing, fractional progress bar, and status badge constants for tfm-tui.
#pragma once

#include <cstddef>

#include <array>
#include <string>
#include <string_view>

namespace tfm::tui::symbols {

// Rounded box-drawing characters (UTF-8)
inline constexpr std::string_view kBoxTopLeft{"\xE2\x95\xAD"};     // U+256D
inline constexpr std::string_view kBoxTopRight{"\xE2\x95\xAE"};    // U+256E
inline constexpr std::string_view kBoxBottomLeft{"\xE2\x95\xB0"};  // U+2570
inline constexpr std::string_view kBoxBottomRight{"\xE2\x95\xAF"}; // U+256F
inline constexpr std::string_view kBoxHoriz{"\xE2\x94\x80"};       // U+2500
inline constexpr std::string_view kBoxVert{"\xE2\x94\x82"};        // U+2502

// Status badges (UTF-8)
inline constexpr std::string_view kBadgeDot{"\xE2\x97\x8F"};       // U+25CF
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

} // namespace tfm::tui::symbols
