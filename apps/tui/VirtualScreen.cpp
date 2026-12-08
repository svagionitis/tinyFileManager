/// @file VirtualScreen.cpp
/// @brief Implementation of bounded 2D styled VirtualScreen with diff ANSI flush.
#include "VirtualScreen.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <string>
#include <string_view>

namespace tfm::tui {

VirtualScreen::VirtualScreen(std::uint16_t cols, std::uint16_t rows)
{
    resize(cols, rows);
}

void VirtualScreen::resize(std::uint16_t cols, std::uint16_t rows)
{
    cols_ = std::max<std::uint16_t>(1U, std::min<std::uint16_t>(cols, kMaxCols));
    rows_ = std::max<std::uint16_t>(1U, std::min<std::uint16_t>(rows, kMaxRows));
    const std::size_t total { static_cast<std::size_t>(cols_) * static_cast<std::size_t>(rows_) };
    cells_.assign(total, ScreenCell { });
    prevCells_.clear();
    hasPrevFrame_ = false;
}

void VirtualScreen::clear()
{
    std::fill(cells_.begin(), cells_.end(), ScreenCell { });
}

    void VirtualScreen::drawText(std::uint16_t x, std::uint16_t y, std::string_view text, const CellStyle& style)
    {
        if ((y >= rows_) || (x >= cols_)) {
            return;
        }

        const std::size_t rowBase { static_cast<std::size_t>(y) * static_cast<std::size_t>(cols_) };
        const std::size_t maxChars { static_cast<std::size_t>(cols_ - x) };
        const std::size_t count { std::min<std::size_t>(text.size(), maxChars) };
        for (std::size_t i { 0U }; i < count; ++i) {
            const char ch { text[i] };
            ScreenCell& cell { cells_[rowBase + static_cast<std::size_t>(x) + i] };
            cell.ch = ((ch >= 32) && (ch <= 126)) ? ch : ' ';
            cell.style = style;
        }
    }

void VirtualScreen::drawBox(std::uint16_t x,
                            std::uint16_t y,
                            std::uint16_t w,
                            std::uint16_t h,
                            std::string_view title,
                            const CellStyle& style)
                            {
                                if ((w < 2U) || (h < 2U)) {
                                    return;
                                }

                                std::string horiz(static_cast<std::size_t>(w), '-');
                                horiz.front() = '+';
                                horiz.back() = '+';
                                drawText(x, y, horiz, style);
                                drawText(x, static_cast<std::uint16_t>(y + h - 1U), horiz, style);

                                for (std::uint16_t r { 1U }; r + 1U < h; ++r) {
                                    const std::uint16_t curY { static_cast<std::uint16_t>(y + r) };
                                    drawText(x, curY, "|", style);
                                    drawText(static_cast<std::uint16_t>(x + w - 1U), curY, "|", style);
                                }

                                if (!title.empty() && (w > 4U)) {
                                    const std::size_t maxTitle { static_cast<std::size_t>(w - 4U) };
                                    const std::string label { " " + std::string { title.substr(0U, maxTitle) } + " " };
                                    CellStyle titleStyle { style };
                                    titleStyle.bold = true;
                                    drawText(static_cast<std::uint16_t>(x + 1U), y, label, titleStyle);
                                }
                            }

                            std::string VirtualScreen::rowText(std::uint16_t y) const
                            {
                                if (y >= rows_) {
                                    return { };
                                }
                                const std::size_t start { static_cast<std::size_t>(y)
                                    * static_cast<std::size_t>(cols_) };
                                std::string out { };
                                out.reserve(static_cast<std::size_t>(cols_));
                                for (std::uint16_t c { 0U }; c < cols_; ++c) {
                                    out.push_back(cells_[start + static_cast<std::size_t>(c)].ch);
                                }
                                return out;
                            }

                            std::string VirtualScreen::toAnsi() const
                            {
                                std::string out { };
                                out.reserve(
                                    static_cast<std::size_t>(cols_ + 8U) * static_cast<std::size_t>(rows_) + 32U);
                                out.append("\x1B[2J\x1B[H");

                                CellStyle active { };
                                for (std::uint16_t r { 0U }; r < rows_; ++r) {
                                    const std::size_t rowBase { static_cast<std::size_t>(r)
                                        * static_cast<std::size_t>(cols_) };
                                    for (std::uint16_t c { 0U }; c < cols_; ++c) {
                                        const ScreenCell& cell { cells_[rowBase + static_cast<std::size_t>(c)] };
                                        if (cell.style != active) {
                                            out.append(cell.style.toAnsiSgr());
                                            active = cell.style;
                                        }
                                        out.push_back(cell.ch);
                                    }
                                    if (r + 1U < rows_) {
                                        out.append("\r\n");
                                    }
                                }
                                if (active != CellStyle { }) {
                                    out.append("\x1B[0m");
                                }
                                return out;
                            }

                            std::string VirtualScreen::toAnsiDiff()
                            {
                                if (!hasPrevFrame_ || (prevCells_.size() != cells_.size())) {
                                    prevCells_ = cells_;
                                    hasPrevFrame_ = true;
                                    return toAnsi();
                                }

                                std::string out { };
                                CellStyle active { };
                                bool styled { false };

                                for (std::uint16_t r { 0U }; r < rows_; ++r) {
                                    const std::size_t rowBase { static_cast<std::size_t>(r)
                                        * static_cast<std::size_t>(cols_) };
                                    for (std::uint16_t c { 0U }; c < cols_; ++c) {
                                        const std::size_t idx { rowBase + static_cast<std::size_t>(c) };
                                        if (cells_[idx] == prevCells_[idx]) {
                                            continue;
                                        }
                                        prevCells_[idx] = cells_[idx];
                                        // Move cursor (1-based ANSI coordinates).
                                        out.append("\x1B[");
                                        out.append(std::to_string(static_cast<std::uint32_t>(r) + 1U));
                                        out.push_back(';');
                                        out.append(std::to_string(static_cast<std::uint32_t>(c) + 1U));
                                        out.push_back('H');

                                        if (!styled || (cells_[idx].style != active)) {
                                            out.append(cells_[idx].style.toAnsiSgr());
                                            active = cells_[idx].style;
                                            styled = true;
                                        }
                                        out.push_back(cells_[idx].ch);
                                    }
                                }

                                if (styled) {
                                    out.append("\x1B[0m");
                                }
                                return out;
                            }

    } // namespace tfm::tui
