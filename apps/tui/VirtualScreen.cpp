/// @file VirtualScreen.cpp
/// @brief Implementation of bounded 2D VirtualScreen character buffer.
#include "VirtualScreen.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <string>
#include <string_view>

namespace tfm::tui {

VirtualScreen::VirtualScreen(std::uint16_t cols, std::uint16_t rows) {
    resize(cols, rows);
}

void VirtualScreen::resize(std::uint16_t cols, std::uint16_t rows) {
    cols_ = std::max<std::uint16_t>(1U, std::min<std::uint16_t>(cols, kMaxCols));
    rows_ = std::max<std::uint16_t>(1U, std::min<std::uint16_t>(rows, kMaxRows));
    cells_.assign(static_cast<std::size_t>(cols_) * static_cast<std::size_t>(rows_), ' ');
}

void VirtualScreen::clear() {
    std::fill(cells_.begin(), cells_.end(), ' ');
}

void VirtualScreen::drawText(std::uint16_t x, std::uint16_t y, std::string_view text) {
    if ((y >= rows_) || (x >= cols_)) {
        return;
    }

    const std::size_t rowBase{static_cast<std::size_t>(y) * static_cast<std::size_t>(cols_)};
    const std::size_t maxChars{static_cast<std::size_t>(cols_ - x)};
    const std::size_t count{std::min<std::size_t>(text.size(), maxChars)};
    for (std::size_t i{0U}; i < count; ++i) {
        const char ch{text[i]};
        cells_[rowBase + static_cast<std::size_t>(x) + i] =
            ((ch >= 32) && (ch <= 126)) ? ch : ' ';
    }
}

void VirtualScreen::drawBox(std::uint16_t x,
                            std::uint16_t y,
                            std::uint16_t w,
                            std::uint16_t h,
                            std::string_view title) {
    if ((w < 2U) || (h < 2U)) {
        return;
    }

    std::string horiz(static_cast<std::size_t>(w), '-');
    horiz.front() = '+';
    horiz.back() = '+';
    drawText(x, y, horiz);
    drawText(x, static_cast<std::uint16_t>(y + h - 1U), horiz);

    for (std::uint16_t r{1U}; r + 1U < h; ++r) {
        const std::uint16_t curY{static_cast<std::uint16_t>(y + r)};
        drawText(x, curY, "|");
        drawText(static_cast<std::uint16_t>(x + w - 1U), curY, "|");
    }

    if (!title.empty() && (w > 4U)) {
        const std::size_t maxTitle{static_cast<std::size_t>(w - 4U)};
        const std::string label{" " + std::string{title.substr(0U, maxTitle)} + " "};
        drawText(static_cast<std::uint16_t>(x + 1U), y, label);
    }
}

std::string VirtualScreen::rowText(std::uint16_t y) const {
    if (y >= rows_) {
        return {};
    }
    const std::size_t start{static_cast<std::size_t>(y) * static_cast<std::size_t>(cols_)};
    return std::string(cells_.data() + start, static_cast<std::size_t>(cols_));
}

std::string VirtualScreen::toAnsi() const {
    std::string out{};
    out.reserve(static_cast<std::size_t>(cols_ + 4U) * static_cast<std::size_t>(rows_) + 16U);
    out.append("\x1B[2J\x1B[H");
    for (std::uint16_t r{0U}; r < rows_; ++r) {
        const std::size_t start{static_cast<std::size_t>(r) * static_cast<std::size_t>(cols_)};
        out.append(cells_.data() + start, static_cast<std::size_t>(cols_));
        if (r + 1U < rows_) {
            out.append("\r\n");
        }
    }
    return out;
}

} // namespace tfm::tui
