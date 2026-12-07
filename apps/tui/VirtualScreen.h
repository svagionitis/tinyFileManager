/// @file VirtualScreen.h
/// @brief Bounded 2D character cell buffer for deterministic VT100/ANSI rendering and tests.
#pragma once

#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

namespace tfm::tui {

/// @class VirtualScreen
/// @brief Bounded off-screen character buffer emitting ANSI output and inspectable rows.
class VirtualScreen final {
public:
    static constexpr std::uint16_t kMaxCols{512U};
    static constexpr std::uint16_t kMaxRows{256U};

    /// @brief Construct a VirtualScreen with clamped dimensions.
    /// @param[in] cols Screen width in cells.
    /// @param[in] rows Screen height in cells.
    VirtualScreen(std::uint16_t cols, std::uint16_t rows);

    /// @brief Resize buffer (clamped to [1, kMaxCols] x [1, kMaxRows]) and clear.
    /// @param[in] cols New width.
    /// @param[in] rows New height.
    void resize(std::uint16_t cols, std::uint16_t rows);

    /// @brief Fill every cell with space (' ').
    void clear();

    /// @brief Draw single-line ASCII/UTF-8 text clipped safely to screen bounds.
    /// @param[in] x Zero-based column.
    /// @param[in] y Zero-based row.
    /// @param[in] text Text to draw.
    void drawText(std::uint16_t x, std::uint16_t y, std::string_view text);

    /// @brief Draw an ASCII box border with optional title on the top edge.
    /// @param[in] x Top-left column.
    /// @param[in] y Top-left row.
    /// @param[in] w Width in cells.
    /// @param[in] h Height in cells.
    /// @param[in] title Optional box title.
    void drawBox(std::uint16_t x,
                 std::uint16_t y,
                 std::uint16_t w,
                 std::uint16_t h,
                 std::string_view title);

    /// @brief Read a single rendered row as a plain string (ideal for deterministic tests).
    /// @param[in] y Zero-based row index.
    /// @return Row string (empty if y >= rows()).
    [[nodiscard]] std::string rowText(std::uint16_t y) const;

    /// @brief Serialize the full screen into a VT100/ANSI frame string.
    /// @return ANSI escape stream with cursor home + rows.
    [[nodiscard]] std::string toAnsi() const;

    /// @brief Return current width in columns.
    [[nodiscard]] std::uint16_t cols() const noexcept { return cols_; }

    /// @brief Return current height in rows.
    [[nodiscard]] std::uint16_t rows() const noexcept { return rows_; }

private:
    std::uint16_t cols_{80U};
    std::uint16_t rows_{24U};
    std::vector<char> cells_{};
};

} // namespace tfm::tui
