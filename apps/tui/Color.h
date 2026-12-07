/// @file Color.h
/// @brief 24-bit TrueColor, ANSI-16, and terminal cell style abstractions for tfm-tui.
#pragma once

#include <cstdint>

#include <string>

namespace tfm::tui {

/// @struct Rgb
/// @brief 24-bit RGB terminal color triplet.
struct Rgb final {
    std::uint8_t r{0U};
    std::uint8_t g{0U};
    std::uint8_t b{0U};

    /// @brief Equality comparison.
    [[nodiscard]] constexpr bool operator==(const Rgb& other) const noexcept {
        return (r == other.r) && (g == other.g) && (b == other.b);
    }

    /// @brief Inequality comparison.
    [[nodiscard]] constexpr bool operator!=(const Rgb& other) const noexcept {
        return !(*this == other);
    }
};

/// @enum ColorType
/// @brief Discriminator for terminal default, ANSI-16, or 24-bit TrueColor.
enum class ColorType : std::uint8_t {
    Default = 0U,
    Ansi16,
    TrueColor
};

/// @struct Color
/// @brief Portable terminal color value supporting default, ANSI-16, and 24-bit RGB.
struct Color final {
    ColorType type{ColorType::Default};
    std::uint8_t ansiIndex{0U};
    Rgb rgb{};

    /// @brief Return terminal default color.
    [[nodiscard]] static constexpr Color defaultColor() noexcept {
        return Color{ColorType::Default, 0U, {}};
    }

    /// @brief Return standard ANSI 16-color index [0, 15].
    [[nodiscard]] static constexpr Color ansi(std::uint8_t idx) noexcept {
        return Color{ColorType::Ansi16, idx, {}};
    }

    /// @brief Return 24-bit TrueColor RGB value.
    [[nodiscard]] static constexpr Color fromRgb(std::uint8_t r,
                                                 std::uint8_t g,
                                                 std::uint8_t b) noexcept {
        return Color{ColorType::TrueColor, 0U, Rgb{r, g, b}};
    }

    /// @brief Equality comparison.
    [[nodiscard]] constexpr bool operator==(const Color& other) const noexcept {
        if (type != other.type) {
            return false;
        }
        if (type == ColorType::Ansi16) {
            return ansiIndex == other.ansiIndex;
        }
        if (type == ColorType::TrueColor) {
            return rgb == other.rgb;
        }
        return true;
    }

    /// @brief Inequality comparison.
    [[nodiscard]] constexpr bool operator!=(const Color& other) const noexcept {
        return !(*this == other);
    }
};

/// @struct CellStyle
/// @brief Foreground, background, and text attributes for a VirtualScreen cell.
struct CellStyle final {
    Color fg{Color::defaultColor()};
    Color bg{Color::defaultColor()};
    bool bold{false};
    bool dim{false};
    bool reverse{false};

    /// @brief Equality comparison.
    [[nodiscard]] constexpr bool operator==(const CellStyle& other) const noexcept {
        return (fg == other.fg) && (bg == other.bg) &&
               (bold == other.bold) && (dim == other.dim) && (reverse == other.reverse);
    }

    /// @brief Inequality comparison.
    [[nodiscard]] constexpr bool operator!=(const CellStyle& other) const noexcept {
        return !(*this == other);
    }

    /// @brief Format ANSI SGR escape sequence for this style.
    /// @return SGR sequence string (e.g. "\x1B[0;1;38;2;77;163;255m").
    [[nodiscard]] std::string toAnsiSgr() const {
        std::string s{"\x1B[0"};
        if (bold) {
            s.append(";1");
        }
        if (dim) {
            s.append(";2");
        }
        if (reverse) {
            s.append(";7");
        }
        if (fg.type == ColorType::Ansi16) {
            const std::uint8_t code{
                (fg.ansiIndex < 8U)
                    ? static_cast<std::uint8_t>(30U + fg.ansiIndex)
                    : static_cast<std::uint8_t>(82U + fg.ansiIndex)};
            s.push_back(';');
            s.append(std::to_string(code));
        } else if (fg.type == ColorType::TrueColor) {
            s.append(";38;2;");
            s.append(std::to_string(fg.rgb.r));
            s.push_back(';');
            s.append(std::to_string(fg.rgb.g));
            s.push_back(';');
            s.append(std::to_string(fg.rgb.b));
        }
        if (bg.type == ColorType::Ansi16) {
            const std::uint8_t code{
                (bg.ansiIndex < 8U)
                    ? static_cast<std::uint8_t>(40U + bg.ansiIndex)
                    : static_cast<std::uint8_t>(92U + bg.ansiIndex)};
            s.push_back(';');
            s.append(std::to_string(code));
        } else if (bg.type == ColorType::TrueColor) {
            s.append(";48;2;");
            s.append(std::to_string(bg.rgb.r));
            s.push_back(';');
            s.append(std::to_string(bg.rgb.g));
            s.push_back(';');
            s.append(std::to_string(bg.rgb.b));
        }
        s.push_back('m');
        return s;
    }
};

} // namespace tfm::tui
