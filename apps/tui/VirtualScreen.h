/// @file VirtualScreen.h
/// @brief Bounded 2D styled cell buffer with diff-based VT100/ANSI rendering.
#pragma once

#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "Color.h"

namespace tfm::tui {

/// @struct ScreenCell
/// @brief Single character cell with associated CellStyle.
struct ScreenCell final {
    char ch { ' ' };
    CellStyle style { };

    /// @brief Equality comparison for diff flushing.
    [[nodiscard]] constexpr bool operator==(const ScreenCell& other) const noexcept
    {
        return (ch == other.ch) && (style == other.style);
    }

    /// @brief Inequality comparison for diff flushing.
    [[nodiscard]] constexpr bool operator!=(const ScreenCell& other) const noexcept
    {
        return !(*this == other);
    }
};

/// @class VirtualScreen
/// @brief Bounded off-screen styled character buffer with full and diff ANSI output.
class VirtualScreen final {
public:
    static constexpr std::uint16_t kMaxCols { 512U };
    static constexpr std::uint16_t kMaxRows { 256U };

    /// @brief Construct a VirtualScreen with clamped dimensions.
    /// @param[in] cols Screen width in cells.
    /// @param[in] rows Screen height in cells.
    VirtualScreen(std::uint16_t cols, std::uint16_t rows);

    /// @brief Resize buffer (clamped to [1, kMaxCols] x [1, kMaxRows]) and clear.
    /// @param[in] cols New width.
    /// @param[in] rows New height.
    void resize(std::uint16_t cols, std::uint16_t rows);

    /// @brief Fill every cell with space (' ') and default style.
    void clear();

    /// @brief Draw single-line text clipped safely to screen bounds with optional style.
    /// @param[in] x Zero-based column.
    /// @param[in] y Zero-based row.
    /// @param[in] text Text to draw.
    /// @param[in] style Cell foreground/background/attribute style.
    void drawText(std::uint16_t x, std::uint16_t y, std::string_view text, const CellStyle& style = CellStyle { });

    /// @brief Draw an ASCII box border with optional title and style.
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

                 /// @brief Read a single rendered row as plain text (ideal for deterministic tests).
                 /// @param[in] y Zero-based row index.
                 /// @return Row string (empty if y >= rows()).
                 [[nodiscard]] std::string rowText(std::uint16_t y) const;

                 /// @brief Serialize the full screen into a VT100/ANSI frame string.
                 /// @return ANSI escape stream with cursor home + styled rows.
                 [[nodiscard]] std::string toAnsi() const;

                 /// @brief Emit minimal ANSI cursor-positioned diff since the last toAnsiDiff() call.
                 /// @return Minimal ANSI diff string (empty if screen is unchanged).
                 [[nodiscard]] std::string toAnsiDiff();

                 /// @brief Return current width in columns.
                 [[nodiscard]] std::uint16_t cols() const noexcept
                 {
                     return cols_;
                 }

                 /// @brief Return current height in rows.
                 [[nodiscard]] std::uint16_t rows() const noexcept
                 {
                     return rows_;
                 }

             private:
                 std::uint16_t cols_ { 80U };
                 std::uint16_t rows_ { 24U };
                 std::vector<ScreenCell> cells_ { };
                 std::vector<ScreenCell> prevCells_ { };
                 bool hasPrevFrame_ { false };
};

} // namespace tfm::tui
