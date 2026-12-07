/// @file TestVirtualScreen.cpp
/// @brief Unit tests for bounded VirtualScreen 2D character buffer.
#include <string>

#include <gtest/gtest.h>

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

} // namespace
