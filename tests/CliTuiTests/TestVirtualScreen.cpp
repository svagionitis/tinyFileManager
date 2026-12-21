/// @file TestVirtualScreen.cpp
/// @brief Unit tests for bounded VirtualScreen 2D character buffer.
#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "Color.h"
#include "UtfSymbols.h"
#include "VirtualScreen.h"
#include "ZeroHeapGuard.h"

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

TEST(TestVirtualScreen, DecodesUtf8SanitizesMalformedAndHandlesWideGlyphBoundaries) {
    // 1. UTF-8 mode renders 2/3/4-byte scalars and rounded boxes natively.
    VirtualScreen utf{20U, 5U};
    utf.setGlyphMode(tfm::tui::TuiGlyphMode::Utf8);
    utf.drawBox(0U, 0U, 20U, 5U, "Am\xC3\xA9lie");
    utf.drawText(2U, 2U, "\xE5\x8D\x83\xE3\x81\xA8"); // Two wide CJK chars (4 columns)
    EXPECT_NE(utf.rowText(0U).find("\xE2\x95\xAD"), std::string::npos);
    EXPECT_NE(utf.rowText(0U).find("Am\xC3\xA9lie"), std::string::npos);
    EXPECT_NE(utf.rowText(2U).find("\xE5\x8D\x83\xE3\x81\xA8"), std::string::npos);

    // Wide glyph at cols - 1 must clip cleanly without splitting across the right edge.
    utf.drawText(19U, 3U, "\xE5\x8D\x83");
    EXPECT_EQ(utf.rowText(3U).find("\xE5\x8D\x83"), std::string::npos);

    // Overwriting trailing half of a wide glyph clears its partner cell cleanly.
    static_cast<void>(utf.toAnsiDiff());
    utf.drawText(3U, 2U, "X");
    EXPECT_EQ(utf.rowText(2U).find("\xE5\x8D\x83"), std::string::npos);
    EXPECT_NE(utf.rowText(2U).find("X"), std::string::npos);
    EXPECT_FALSE(utf.toAnsiDiff().empty());

    // 2. ASCII mode renders '+' boxes and replaces non-ASCII scalars with '?'.
    VirtualScreen asc{20U, 5U};
    asc.setGlyphMode(tfm::tui::TuiGlyphMode::Ascii);
    asc.drawBox(0U, 0U, 20U, 5U, "Files");
    asc.drawText(2U, 2U, "Am\xC3\xA9lie");
    EXPECT_EQ(asc.rowText(0U)[0U], '+');
    EXPECT_NE(asc.rowText(2U).find("Am?lie"), std::string::npos);

    // 3. Malformed UTF-8 (overlong, truncated, surrogate, > U+10FFFF) and C0/C1 controls sanitized.
    std::size_t consumed{0U};
    std::uint32_t cp{0U};
    EXPECT_FALSE(VirtualScreen::decodeUtf8Scalar("\xC0\xAF", consumed, cp));
    EXPECT_FALSE(VirtualScreen::decodeUtf8Scalar("\xE2\x95", consumed, cp));
    EXPECT_FALSE(VirtualScreen::decodeUtf8Scalar("\xED\xA0\x80", consumed, cp));
    EXPECT_FALSE(VirtualScreen::decodeUtf8Scalar("\xF4\x90\x80\x80", consumed, cp));

    VirtualScreen safe{20U, 2U};
    safe.setGlyphMode(tfm::tui::TuiGlyphMode::Utf8);
    safe.drawText(0U, 0U, "\x1B[31m\xC2\x9B" "ok");
    const std::string row0{safe.rowText(0U)};
    EXPECT_EQ(row0.find('\x1B'), std::string::npos);
    EXPECT_EQ(row0.find("\xC2\x9B"), std::string::npos);
    EXPECT_NE(row0.find("ok"), std::string::npos);

    // 4. Braille sparkline in UTF-8 and ASCII modes.
    const std::vector<double> samples{0.0, 0.25, 0.5, 0.75, 1.0};
    const std::string braille{
        tfm::tui::symbols::renderBrailleSparkline(samples, tfm::tui::TuiGlyphMode::Utf8)};
    const std::string asciiSpark{
        tfm::tui::symbols::renderBrailleSparkline(samples, tfm::tui::TuiGlyphMode::Ascii)};
    EXPECT_EQ(braille.size(), 9U); // 3 Braille cells * 3 UTF-8 bytes
    EXPECT_EQ(asciiSpark.size(), 5U);
    EXPECT_EQ(tfm::tui::symbols::renderBrailleSparkline({}, tfm::tui::TuiGlyphMode::Utf8), "");
}

TEST(TestVirtualScreen, TabAndStatusGlyphHelpersAreZeroHeapNoexcept) {
    static_assert(noexcept(tfm::tui::symbols::tabGlyph(0U, tfm::tui::TuiGlyphMode::Utf8)),
                  "tabGlyph must be noexcept");
    static_assert(noexcept(tfm::tui::symbols::watchedGlyph(true, tfm::tui::TuiGlyphMode::Utf8)),
                  "watchedGlyph must be noexcept");
    static_assert(noexcept(tfm::tui::symbols::lockedGlyph(tfm::tui::TuiGlyphMode::Utf8)),
                  "lockedGlyph must be noexcept");

    tfm::test::ZeroHeapGuard guard{};
    for (std::uint8_t t{0U}; t < 8U; ++t) {
        const std::string_view u{tfm::tui::symbols::tabGlyph(t, tfm::tui::TuiGlyphMode::Utf8)};
        const std::string_view a{tfm::tui::symbols::tabGlyph(t, tfm::tui::TuiGlyphMode::Ascii)};
        EXPECT_FALSE(u.empty());
        EXPECT_EQ(a.size(), 1U);
    }
    // Out-of-bounds tab index clamps cleanly to tab 0 without UB.
    EXPECT_EQ(tfm::tui::symbols::tabGlyph(99U, tfm::tui::TuiGlyphMode::Ascii), "F");
    EXPECT_EQ(tfm::tui::symbols::watchedGlyph(true, tfm::tui::TuiGlyphMode::Ascii), "*");
    EXPECT_EQ(tfm::tui::symbols::watchedGlyph(false, tfm::tui::TuiGlyphMode::Ascii), "-");
    EXPECT_EQ(tfm::tui::symbols::lockedGlyph(tfm::tui::TuiGlyphMode::Ascii), "L");
    EXPECT_FALSE(tfm::tui::symbols::lockedGlyph(tfm::tui::TuiGlyphMode::Utf8).empty());
    EXPECT_EQ(guard.allocCount(), 0U);
}

} // namespace
