/// @file VirtualScreen.cpp
/// @brief Implementation of bounded 2D zero-heap UTF-8/ASCII VirtualScreen with diff ANSI flush.
#include "VirtualScreen.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <array>
#include <string>
#include <string_view>

namespace tfm::tui {

namespace {

[[nodiscard]] bool isContByte(unsigned char b) noexcept {
    return (b & 0xC0U) == 0x80U;
}

[[nodiscard]] bool isControlScalar(std::uint32_t cp) noexcept {
    return (cp < 0x20U) || ((cp >= 0x7FU) && (cp <= 0x9FU));
}

void appendCellGlyph(const ScreenCell& cell, std::string& out) {
    if ((cell.width == 0U) || (cell.utf8Len == 0U)) {
        return;
    }
    const std::size_t len{
        (cell.utf8Len <= 4U) ? static_cast<std::size_t>(cell.utf8Len) : 1U};
    out.append(cell.utf8.data(), len);
}

} // namespace

VirtualScreen::VirtualScreen(std::uint16_t cols, std::uint16_t rows) {
    resize(cols, rows);
}

void VirtualScreen::resize(std::uint16_t cols, std::uint16_t rows) {
    cols_ = std::max<std::uint16_t>(1U, std::min<std::uint16_t>(cols, kMaxCols));
    rows_ = std::max<std::uint16_t>(1U, std::min<std::uint16_t>(rows, kMaxRows));
    const std::size_t total{static_cast<std::size_t>(cols_) * static_cast<std::size_t>(rows_)};
    cells_.assign(total, ScreenCell{});
    prevCells_.clear();
    hasPrevFrame_ = false;
}

void VirtualScreen::clear() {
    std::fill(cells_.begin(), cells_.end(), ScreenCell{});
}

bool VirtualScreen::decodeUtf8Scalar(std::string_view input,
                                     std::size_t& consumed,
                                     std::uint32_t& outCodePoint) noexcept {
    consumed = 0U;
    outCodePoint = 0xFFFDU;
    if (input.empty()) {
        return false;
    }

    const unsigned char b0{static_cast<unsigned char>(input[0U])};
    if (b0 < 0x80U) {
        consumed = 1U;
        outCodePoint = static_cast<std::uint32_t>(b0);
        return true;
    }

    if ((b0 >= 0xC2U) && (b0 <= 0xDFU)) {
        if (input.size() < 2U) {
            consumed = 1U;
            return false;
        }
        const unsigned char b1{static_cast<unsigned char>(input[1U])};
        if (!isContByte(b1)) {
            consumed = 1U;
            return false;
        }
        consumed = 2U;
        outCodePoint = (static_cast<std::uint32_t>(b0 & 0x1FU) << 6U) |
                       static_cast<std::uint32_t>(b1 & 0x3FU);
        return true;
    }

    if ((b0 >= 0xE0U) && (b0 <= 0xEFU)) {
        if (input.size() < 3U) {
            consumed = 1U;
            return false;
        }
        const unsigned char b1{static_cast<unsigned char>(input[1U])};
        const unsigned char b2{static_cast<unsigned char>(input[2U])};
        if (!isContByte(b1) || !isContByte(b2)) {
            consumed = 1U;
            return false;
        }
        if ((b0 == 0xE0U) && (b1 < 0xA0U)) {
            consumed = 1U;
            return false;
        }
        if ((b0 == 0xEDU) && (b1 >= 0xA0U)) {
            // Reject UTF-16 surrogates (U+D800..U+DFFF).
            consumed = 1U;
            return false;
        }
        consumed = 3U;
        outCodePoint = (static_cast<std::uint32_t>(b0 & 0x0FU) << 12U) |
                       (static_cast<std::uint32_t>(b1 & 0x3FU) << 6U) |
                       static_cast<std::uint32_t>(b2 & 0x3FU);
        return true;
    }

    if ((b0 >= 0xF0U) && (b0 <= 0xF4U)) {
        if (input.size() < 4U) {
            consumed = 1U;
            return false;
        }
        const unsigned char b1{static_cast<unsigned char>(input[1U])};
        const unsigned char b2{static_cast<unsigned char>(input[2U])};
        const unsigned char b3{static_cast<unsigned char>(input[3U])};
        if (!isContByte(b1) || !isContByte(b2) || !isContByte(b3)) {
            consumed = 1U;
            return false;
        }
        if ((b0 == 0xF0U) && (b1 < 0x90U)) {
            consumed = 1U;
            return false;
        }
        if ((b0 == 0xF4U) && (b1 > 0x8FU)) {
            consumed = 1U;
            return false;
        }
        consumed = 4U;
        outCodePoint = (static_cast<std::uint32_t>(b0 & 0x07U) << 18U) |
                       (static_cast<std::uint32_t>(b1 & 0x3FU) << 12U) |
                       (static_cast<std::uint32_t>(b2 & 0x3FU) << 6U) |
                       static_cast<std::uint32_t>(b3 & 0x3FU);
        return true;
    }

    consumed = 1U;
    return false;
}

std::uint8_t VirtualScreen::scalarDisplayWidth(std::uint32_t cp) noexcept {
    if (((cp >= 0x1100U) && (cp <= 0x115FU)) || ((cp >= 0x2E80U) && (cp <= 0xA4CFU)) ||
        ((cp >= 0xAC00U) && (cp <= 0xD7A3U)) || ((cp >= 0xF900U) && (cp <= 0xFAFFU)) ||
        ((cp >= 0xFE10U) && (cp <= 0xFE6FU)) || ((cp >= 0xFF00U) && (cp <= 0xFF60U)) ||
        ((cp >= 0xFFE0U) && (cp <= 0xFFE6U)) || ((cp >= 0x1F300U) && (cp <= 0x1FAFFU)) ||
        ((cp >= 0x20000U) && (cp <= 0x3FFFDU))) {
        return 2U;
    }
    return 1U;
}

void VirtualScreen::clearPartnerCell(std::size_t rowBase, std::uint16_t col) {
    const ScreenCell& existing{cells_[rowBase + static_cast<std::size_t>(col)]};
    if ((existing.width == 0U) && (col > 0U)) {
        cells_[rowBase + static_cast<std::size_t>(col - 1U)] = ScreenCell{};
    } else if ((existing.width == 2U) && (static_cast<std::uint16_t>(col + 1U) < cols_)) {
        cells_[rowBase + static_cast<std::size_t>(col + 1U)] = ScreenCell{};
    }
}

void VirtualScreen::drawText(std::uint16_t x,
                             std::uint16_t y,
                             std::string_view text,
                             const CellStyle& style) {
    if ((y >= rows_) || (x >= cols_)) {
        return;
    }

    const std::size_t rowBase{static_cast<std::size_t>(y) * static_cast<std::size_t>(cols_)};
    std::uint16_t curX{x};
    std::size_t pos{0U};

    while ((pos < text.size()) && (curX < cols_)) {
        std::size_t consumed{0U};
        std::uint32_t cp{0U};
        const bool valid{decodeUtf8Scalar(text.substr(pos), consumed, cp)};
        if (consumed == 0U) {
            break;
        }

        ScreenCell cell{};
        cell.style = style;

        if (!valid) {
            cell.utf8 = {'?', '\0', '\0', '\0'};
            cell.utf8Len = 1U;
            cell.width = 1U;
        } else if (isControlScalar(cp)) {
            cell.utf8 = {' ', '\0', '\0', '\0'};
            cell.utf8Len = 1U;
            cell.width = 1U;
        } else if (cp < 0x80U) {
            cell.utf8 = {static_cast<char>(cp), '\0', '\0', '\0'};
            cell.utf8Len = 1U;
            cell.width = 1U;
        } else if (glyphMode_ == TuiGlyphMode::Ascii) {
            cell.utf8 = {'?', '\0', '\0', '\0'};
            cell.utf8Len = 1U;
            cell.width = 1U;
        } else {
            const std::uint8_t w{scalarDisplayWidth(cp)};
            if ((w == 2U) && (static_cast<std::uint16_t>(curX + 1U) >= cols_)) {
                break;
            }
            cell.utf8 = {'\0', '\0', '\0', '\0'};
            for (std::size_t k{0U}; (k < consumed) && (k < 4U); ++k) {
                cell.utf8[k] = text[pos + k];
            }
            cell.utf8Len = static_cast<std::uint8_t>(consumed);
            cell.width = w;
        }

        clearPartnerCell(rowBase, curX);
        cells_[rowBase + static_cast<std::size_t>(curX)] = cell;
        if (cell.width == 2U) {
            const std::uint16_t nextX{static_cast<std::uint16_t>(curX + 1U)};
            clearPartnerCell(rowBase, nextX);
            ScreenCell cont{};
            cont.utf8 = {'\0', '\0', '\0', '\0'};
            cont.utf8Len = 0U;
            cont.width = 0U;
            cont.style = style;
            cells_[rowBase + static_cast<std::size_t>(nextX)] = cont;
            curX = static_cast<std::uint16_t>(curX + 2U);
        } else {
            curX = static_cast<std::uint16_t>(curX + 1U);
        }
        pos += consumed;
    }
}

void VirtualScreen::drawBox(std::uint16_t x,
                            std::uint16_t y,
                            std::uint16_t w,
                            std::uint16_t h,
                            std::string_view title,
                            const CellStyle& style) {
    if ((w < 2U) || (h < 2U)) {
        return;
    }

    const bool useUtf8{glyphMode_ == TuiGlyphMode::Utf8};
    const std::string_view tl{useUtf8 ? symbols::kBoxTopLeft : "+"};
    const std::string_view tr{useUtf8 ? symbols::kBoxTopRight : "+"};
    const std::string_view bl{useUtf8 ? symbols::kBoxBottomLeft : "+"};
    const std::string_view br{useUtf8 ? symbols::kBoxBottomRight : "+"};
    const std::string_view hz{useUtf8 ? symbols::kBoxHoriz : "-"};
    const std::string_view vt{useUtf8 ? symbols::kBoxVert : "|"};

    std::string topLine{};
    std::string botLine{};
    const std::size_t inner{static_cast<std::size_t>(w - 2U)};
    topLine.reserve(tl.size() + (inner * hz.size()) + tr.size());
    botLine.reserve(bl.size() + (inner * hz.size()) + br.size());
    topLine.append(tl);
    botLine.append(bl);
    for (std::size_t i{0U}; i < inner; ++i) {
        topLine.append(hz);
        botLine.append(hz);
    }
    topLine.append(tr);
    botLine.append(br);

    drawText(x, y, topLine, style);
    drawText(x, static_cast<std::uint16_t>(y + h - 1U), botLine, style);

    for (std::uint16_t r{1U}; static_cast<std::uint16_t>(r + 1U) < h; ++r) {
        const std::uint16_t curY{static_cast<std::uint16_t>(y + r)};
        drawText(x, curY, vt, style);
        drawText(static_cast<std::uint16_t>(x + w - 1U), curY, vt, style);
    }

    if (!title.empty() && (w > 4U)) {
        const std::size_t maxTitle{static_cast<std::size_t>(w - 4U)};
        const std::string label{" " + std::string{title.substr(0U, maxTitle)} + " "};
        CellStyle titleStyle{style};
        titleStyle.bold = true;
        drawText(static_cast<std::uint16_t>(x + 1U), y, label, titleStyle);
    }
}

std::string VirtualScreen::rowText(std::uint16_t y) const {
    if (y >= rows_) {
        return {};
    }
    const std::size_t start{static_cast<std::size_t>(y) * static_cast<std::size_t>(cols_)};
    std::string out{};
    out.reserve(static_cast<std::size_t>(cols_));
    for (std::uint16_t c{0U}; c < cols_; ++c) {
        appendCellGlyph(cells_[start + static_cast<std::size_t>(c)], out);
    }
    return out;
}

std::string VirtualScreen::toAnsi() const {
    std::string out{};
    out.reserve(static_cast<std::size_t>(cols_ + 8U) * static_cast<std::size_t>(rows_) + 32U);
    out.append("\x1B[2J\x1B[H");

    CellStyle active{};
    for (std::uint16_t r{0U}; r < rows_; ++r) {
        const std::size_t rowBase{static_cast<std::size_t>(r) * static_cast<std::size_t>(cols_)};
        for (std::uint16_t c{0U}; c < cols_; ++c) {
            const ScreenCell& cell{cells_[rowBase + static_cast<std::size_t>(c)]};
            if ((cell.width == 0U) || (cell.utf8Len == 0U)) {
                continue;
            }
            if (cell.style != active) {
                out.append(cell.style.toAnsiSgr());
                active = cell.style;
            }
            appendCellGlyph(cell, out);
        }
        if (static_cast<std::uint16_t>(r + 1U) < rows_) {
            out.append("\r\n");
        }
    }
    if (active != CellStyle{}) {
        out.append("\x1B[0m");
    }
    return out;
}

std::string VirtualScreen::toAnsiDiff() {
    if (!hasPrevFrame_ || (prevCells_.size() != cells_.size())) {
        prevCells_ = cells_;
        hasPrevFrame_ = true;
        return toAnsi();
    }

    std::string out{};
    CellStyle active{};
    bool styled{false};

    for (std::uint16_t r{0U}; r < rows_; ++r) {
        const std::size_t rowBase{static_cast<std::size_t>(r) * static_cast<std::size_t>(cols_)};
        for (std::uint16_t c{0U}; c < cols_; ++c) {
            const std::size_t idx{rowBase + static_cast<std::size_t>(c)};
            if (cells_[idx] == prevCells_[idx]) {
                continue;
            }
            prevCells_[idx] = cells_[idx];
            if ((cells_[idx].width == 0U) || (cells_[idx].utf8Len == 0U)) {
                continue;
            }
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
            appendCellGlyph(cells_[idx], out);
        }
    }

    if (styled) {
        out.append("\x1B[0m");
    }
    return out;
}

} // namespace tfm::tui
