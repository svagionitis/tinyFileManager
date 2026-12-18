/// @file VirtualScreen.h
/// @brief Bounded 2D zero-heap UTF-8/ASCII styled cell buffer with diff ANSI rendering.
#pragma once

#include <cstddef>
#include <cstdint>

#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "Color.h"
#include "UtfSymbols.h"

namespace tfm::tui {

/// @struct ScreenCell
/// @brief Single fixed-size zero-heap character cell storing a 1..4 byte UTF-8 scalar and style.
struct ScreenCell final {
    std::array<char, 4U> utf8{' ', '\0', '\0', '\0'}; ///< Inline 1..4 byte UTF-8 glyph bytes.
    std::uint8_t utf8Len{1U};                         ///< Active byte count in utf8 [0, 4].
    std::uint8_t width{1U};                           ///< 1 = narrow, 2 = wide, 0 = continuation.
    CellStyle style{};

    /// @brief Equality comparison for diff flushing.
    [[nodiscard]] constexpr bool operator==(const ScreenCell& other) const noexcept {
        return (utf8Len == other.utf8Len) && (width == other.width) && (utf8 == other.utf8) &&
               (style == other.style);
    }

    /// @brief Inequality comparison for diff flushing.
    [[nodiscard]] constexpr bool operator!=(const ScreenCell& other) const noexcept {
        return !(*this == other);
    }
};

/// @class VirtualScreen
/// @brief Bounded off-screen styled character buffer supporting ASCII and UTF-8 modes.
class VirtualScreen final {
public:
    static constexpr std::uint16_t kMaxCols{512U};
    static constexpr std::uint16_t kMaxRows{256U};

    /// @brief Construct a VirtualScreen with clamped dimensions (defaults to Ascii glyph mode).
    /// @param[in] cols Screen width in cells.
    /// @param[in] rows Screen height in cells.
    VirtualScreen(std::uint16_t cols, std::uint16_t rows);

    /// @brief Set active glyph rendering mode (Ascii or Utf8).
    /// @param[in] mode Desired TuiGlyphMode.
    void setGlyphMode(TuiGlyphMode mode) noexcept { glyphMode_ = mode; }

    /// @brief Return active glyph rendering mode.
    /// @return Active TuiGlyphMode.
    [[nodiscard]] TuiGlyphMode glyphMode() const noexcept { return glyphMode_; }

    /// @brief Resize buffer (clamped to [1, kMaxCols] x [1, kMaxRows]) and clear.
    /// @param[in] cols New width.
    /// @param[in] rows New height.
    void resize(std::uint16_t cols, std::uint16_t rows);

    /// @brief Fill every cell with space (' ') and default style.
    void clear();

    /// @brief Draw single-line text clipped safely to screen bounds with optional style.
    /// @param[in] x Zero-based column.
    /// @param[in] y Zero-based row.
    /// @param[in] text UTF-8 or ASCII text to draw.
    /// @param[in] style Cell foreground/background/attribute style.
    void drawText(std::uint16_t x,
                  std::uint16_t y,
                  std::string_view text,
                  const CellStyle& style = CellStyle{});

    /// @brief Draw a box border using ASCII (+,-,| ) or UTF-8 rounded borders per glyphMode().
    /// @param[in] x Top-left column.
    /// @param[in] y Top-left row.
    /// @param[in] w Width in cells.
    /// @param[in] h Height in cells.
    /// @param[in] title Optional box title.
    /// @param[in] style Border and title style.
    void drawBox(std::uint16_t x,
                 std::uint16_t y,
                 std::uint16_t w,
                 std::uint16_t h,
                 std::string_view title,
                 const CellStyle& style = CellStyle{});

    /// @brief Read a single rendered row as UTF-8/ASCII text (ideal for deterministic tests).
    /// @param[in] y Zero-based row index.
    /// @return Row string (empty if y >= rows()).
    [[nodiscard]] std::string rowText(std::uint16_t y) const;

    /// @brief Serialize the full screen into a VT100/ANSI frame string.
    /// @return ANSI escape stream with cursor home + styled rows.
    [[nodiscard]] std::string toAnsi() const;

    /// @brief Emit minimal ANSI cursor-positioned diff since the last toAnsiDiff() call.
    /// @return Minimal ANSI diff string (empty if screen is unchanged).
    [[nodiscard]] std::string toAnsiDiff();

    /// @brief Decode one RFC 3629 UTF-8 scalar without heap allocations.
    /// @param[in] input Input UTF-8 byte slice.
    /// @param[out] consumed Bytes consumed (>= 1 when input is non-empty).
    /// @param[out] outCodePoint Decoded Unicode scalar (0xFFFD on malformed sequence).
    /// @return True if a valid UTF-8 scalar was decoded; false on empty or malformed input.
    [[nodiscard]] static bool decodeUtf8Scalar(std::string_view input,
                                               std::size_t& consumed,
                                               std::uint32_t& outCodePoint) noexcept;

    /// @brief Return terminal cell display width (1 or 2) for a Unicode scalar.
    /// @param[in] cp Unicode code point.
    /// @return 2 for East Asian Wide / Fullwidth scalars; 1 otherwise.
    [[nodiscard]] static std::uint8_t scalarDisplayWidth(std::uint32_t cp) noexcept;

    /// @brief Return current width in columns.
    [[nodiscard]] std::uint16_t cols() const noexcept { return cols_; }

    /// @brief Return current height in rows.
    [[nodiscard]] std::uint16_t rows() const noexcept { return rows_; }

private:
    void clearPartnerCell(std::size_t rowBase, std::uint16_t col);

    std::uint16_t cols_{80U};
    std::uint16_t rows_{24U};
    TuiGlyphMode glyphMode_{TuiGlyphMode::Ascii};
    std::vector<ScreenCell> cells_{};
    std::vector<ScreenCell> prevCells_{};
    bool hasPrevFrame_{false};
};

} // namespace tfm::tui
