/// @file TestVirtualScreen.cpp
/// @brief Unit tests for bounded VirtualScreen 2D character buffer.
#include <string>

#include <gtest/gtest.h>

#include "Color.h"
#include "UtfSymbols.h"
#include "VirtualScreen.h"

namespace {

using tfm::tui::VirtualScreen;

TEST(TestVirtualScreen, ClampsDimensionsDrawsBoxesAndEmitsAnsi) {
    VirtualScreen scr{40U, 10U};
    EXPECT_EQ(scr.cols(), 40U);
    EXPECT_EQ(scr.rows(), 10U);

    scr.drawBox(0U, 0U, 20U, 5U, "Files");
    scr.drawText(2U, 2U, "movie.mkv");
    // Out-of-bounds write must be clipped without crash
    scr.drawText(38U, 9U, "overflow-text");

    EXPECT_NE(scr.rowText(0U).find("Files"), std::string::npos);
    EXPECT_NE(scr.rowText(2U).find("movie.mkv"), std::string::npos);
    EXPECT_EQ(scr.rowText(100U), "");

    const std::string ansi{scr.toAnsi()};
    EXPECT_EQ(ansi.rfind("\x1B[2J\x1B[H", 0U), 0U);

    // Oversized dimensions clamp cleanly
    scr.resize(9999U, 9999U);
    EXPECT_EQ(scr.cols(), VirtualScreen::kMaxCols);
    EXPECT_EQ(scr.rows(), VirtualScreen::kMaxRows);
}

TEST(TestVirtualScreen, EmitsTrueColorSgrProgressBarAndMinimalAnsiDiff) {
    tfm::tui::CellStyle style{};
    style.fg = tfm::tui::Color::fromRgb(77U, 163U, 255U);
    style.bold = true;
    const std::string sgr{style.toAnsiSgr()};
    EXPECT_NE(sgr.find("38;2;77;163;255"), std::string::npos);

    const std::string bar{tfm::tui::symbols::renderProgressBar(0.5, 8U)};
    EXPECT_FALSE(bar.empty());
    EXPECT_EQ(tfm::tui::symbols::renderProgressBar(0.5, 0U), "");

    VirtualScreen scr{20U, 4U};
    scr.drawText(0U, 0U, "hello", style);
    const std::string frame1{scr.toAnsiDiff()};
    EXPECT_FALSE(frame1.empty());

    // Unchanged frame emits empty diff.
    EXPECT_TRUE(scr.toAnsiDiff().empty());

    // Modifying a single cell emits a small positioned diff instead of full redraw.
    scr.drawText(0U, 0U, "H", style);
    const std::string frame2{scr.toAnsiDiff()};
    EXPECT_FALSE(frame2.empty());
    EXPECT_EQ(frame2.find("\x1B[2J"), std::string::npos);
    EXPECT_NE(frame2.find("\x1B[1;1H"), std::string::npos);
}

} // namespace
