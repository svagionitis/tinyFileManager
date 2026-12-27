/// @file TestFileValueObjects.cpp
/// @brief Unit tests for AsciiUtils, RelativePath, and ContentHash invariants.

#include <cstdint>

#include <array>
#include <optional>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include "AsciiUtils.h"
#include "FileTypes.h"
#include "FileValueObjects.h"

namespace {

TEST(FileValueObjects, AsciiUtilsHandlesNegativeSignedChar) {
    const char negChar{static_cast<char>(0xFFU)};
    EXPECT_EQ(tfm::file::toLowerAscii(negChar), negChar);
    EXPECT_EQ(tfm::file::toUpperAscii(negChar), negChar);
    EXPECT_FALSE(tfm::file::isAsciiDigit(negChar));
    EXPECT_FALSE(tfm::file::isAsciiAlpha(negChar));

    EXPECT_TRUE(tfm::file::equalsIgnoreCase("MkV", "mkv"));
    EXPECT_TRUE(tfm::file::endsWithIgnoreCase("Matrix-TRAILER", "-trailer"));
    EXPECT_FALSE(tfm::file::endsWithIgnoreCase("short", "longer-suffix"));
}

TEST(FileValueObjects, RelativePathNormalizesAndRejectsUnsafeInputs) {
    const auto valid{tfm::file::RelativePath::create("Movies\\The Matrix (1999)//movie.mkv")};
    ASSERT_TRUE(valid.has_value());
    EXPECT_EQ(valid->view(), "Movies/The Matrix (1999)/movie.mkv");
    EXPECT_EQ(valid->fileName(), "movie.mkv");
    EXPECT_EQ(valid->parentView(), "Movies/The Matrix (1999)");

    // Reject absolute roots, drive letters, traversal, empty, and NUL bytes.
    EXPECT_FALSE(tfm::file::RelativePath::create("").has_value());
    EXPECT_FALSE(tfm::file::RelativePath::create("/etc/passwd").has_value());
    EXPECT_FALSE(tfm::file::RelativePath::create("\\Windows\\System32").has_value());
    EXPECT_FALSE(tfm::file::RelativePath::create("C:/Movies/film.mkv").has_value());
    EXPECT_FALSE(tfm::file::RelativePath::create("Movies/../secret.txt").has_value());
    EXPECT_FALSE(tfm::file::RelativePath::create("..").has_value());

    const std::string withNul{"Movies/film.mkv\0extra", 21U};
    EXPECT_FALSE(tfm::file::RelativePath::create(withNul).has_value());
}

TEST(FileValueObjects, ContentHashHexRoundTrip) {
    const std::string_view hex{
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"};
    const auto parsed{tfm::file::ContentHash::fromHex(hex)};
    ASSERT_TRUE(parsed.has_value());
    EXPECT_FALSE(parsed->isZero());
    EXPECT_EQ(parsed->toHexString(), hex);

    // Reject wrong length or invalid hex characters.
    EXPECT_FALSE(tfm::file::ContentHash::fromHex("abcd").has_value());
    const std::string badHex(64U, 'z');
    EXPECT_FALSE(tfm::file::ContentHash::fromHex(badHex).has_value());
}

TEST(FileValueObjects, ToLowerAsciiCopyHandlesEdgesAndHighBits) {
    EXPECT_EQ(tfm::file::toLowerAsciiCopy(""), "");
    EXPECT_EQ(tfm::file::toLowerAsciiCopy("ABC xyz 012-_!@"), "abc xyz 012-_!@");

    // Non-ASCII high-bit bytes (0x80..0xFF, negative signed char) remain untouched.
    const std::string highBits{"A\xC3\x89Z\xFF\x80", 6U};
    const std::string expected{"a\xC3\x89z\xFF\x80", 6U};
    EXPECT_EQ(tfm::file::toLowerAsciiCopy(highBits), expected);
}

TEST(FileCoreHelpersTest, TrimAsciiAndJoinRelPathEdgeCases) {
    EXPECT_EQ(tfm::file::trimAsciiView(""), "");
    EXPECT_EQ(tfm::file::trimAsciiView(" \t\r\n "), "");
    EXPECT_EQ(tfm::file::trimAsciiView(" \t hello world \r\n"), "hello world");
    EXPECT_EQ(tfm::file::trimAscii("  abc\t\n"), "abc");

    EXPECT_EQ(tfm::file::joinRelPath("", ""), "");
    EXPECT_EQ(tfm::file::joinRelPath("", "/sub/a.mkv"), "/sub/a.mkv");
    EXPECT_EQ(tfm::file::joinRelPath("/root/", ""), "/root/");
    EXPECT_EQ(tfm::file::joinRelPath("/root///", "\\\\sub/a.mkv"), "/root/sub/a.mkv");
    EXPECT_EQ(tfm::file::joinRelPath("///", "/a"), "a");
    EXPECT_EQ(tfm::file::joinRelPath("/root", "///"), "/root");
}

TEST(AsciiUtilsTests, Full256ByteSweepForCharPredicatesAndCaseTransforms) {
    int digitCount{0};
    int alphaCount{0};
    for (int v{0}; v < 256; ++v) {
        const char ch{static_cast<char>(static_cast<std::uint8_t>(v))};
        const bool expectUpper{(v >= 'A') && (v <= 'Z')};
        const bool expectLower{(v >= 'a') && (v <= 'z')};
        const bool expectDigit{(v >= '0') && (v <= '9')};
        const bool expectAlpha{expectUpper || expectLower};

        EXPECT_EQ(tfm::file::isAsciiDigit(ch), expectDigit);
        EXPECT_EQ(tfm::file::isAsciiAlpha(ch), expectAlpha);
        EXPECT_EQ(tfm::file::toLowerAscii(ch), expectUpper ? static_cast<char>(v + ('a' - 'A')) : ch);
        EXPECT_EQ(tfm::file::toUpperAscii(ch), expectLower ? static_cast<char>(v - ('a' - 'A')) : ch);

        if (expectDigit) {
            ++digitCount;
        }
        if (expectAlpha) {
            ++alphaCount;
        }
    }
    EXPECT_EQ(digitCount, 10);
    EXPECT_EQ(alphaCount, 52);
}

TEST(AsciiUtilsTests, ParseHexNibbleExhaustiveAndPreservesOutOnFailure) {
    int validCount{0};
    for (int v{0}; v < 256; ++v) {
        const char ch{static_cast<char>(static_cast<std::uint8_t>(v))};
        std::uint8_t nib{0xEEU};
        const bool ok{tfm::file::parseHexNibble(ch, nib)};
        if ((v >= '0') && (v <= '9')) {
            EXPECT_TRUE(ok);
            EXPECT_EQ(nib, static_cast<std::uint8_t>(v - '0'));
            ++validCount;
        } else if ((v >= 'a') && (v <= 'f')) {
            EXPECT_TRUE(ok);
            EXPECT_EQ(nib, static_cast<std::uint8_t>(10 + (v - 'a')));
            ++validCount;
        } else if ((v >= 'A') && (v <= 'F')) {
            EXPECT_TRUE(ok);
            EXPECT_EQ(nib, static_cast<std::uint8_t>(10 + (v - 'A')));
            ++validCount;
        } else {
            EXPECT_FALSE(ok);
            EXPECT_EQ(nib, 0xEEU);
        }
    }
    EXPECT_EQ(validCount, 22);
}

TEST(AsciiUtilsTests, CompareEndsWithCopyAndTrimEdgeCases) {
    // equalsIgnoreCase: empty, mixed case, length mismatch, high-bit distinction.
    EXPECT_TRUE(tfm::file::equalsIgnoreCase("", ""));
    EXPECT_FALSE(tfm::file::equalsIgnoreCase("a", ""));
    EXPECT_FALSE(tfm::file::equalsIgnoreCase("ab", "abc"));
    EXPECT_TRUE(tfm::file::equalsIgnoreCase("aBcD_09", "AbCd_09"));
    EXPECT_FALSE(tfm::file::equalsIgnoreCase("aBcD", "aBcE"));
    EXPECT_TRUE(tfm::file::equalsIgnoreCase("\xC3\x89", "\xC3\x89"));
    EXPECT_FALSE(tfm::file::equalsIgnoreCase("\xC3\x89", "\xC3\xA9"));

    // endsWithIgnoreCase: empty suffix, exact match, longer suffix, mismatch, high-bit bytes.
    EXPECT_TRUE(tfm::file::endsWithIgnoreCase("", ""));
    EXPECT_TRUE(tfm::file::endsWithIgnoreCase("movie.mkv", ""));
    EXPECT_FALSE(tfm::file::endsWithIgnoreCase("", ".mkv"));
    EXPECT_TRUE(tfm::file::endsWithIgnoreCase("MKV", "mkv"));
    EXPECT_TRUE(tfm::file::endsWithIgnoreCase("Film.2024.MKV", ".mkv"));
    EXPECT_FALSE(tfm::file::endsWithIgnoreCase("Film.2024.MP4", ".mkv"));
    EXPECT_FALSE(tfm::file::endsWithIgnoreCase("short", "much_longer"));
    EXPECT_FALSE(tfm::file::endsWithIgnoreCase("a\xC3\x89", "\xC3\xA9"));

    // toLowerAsciiCopy: embedded NUL preserved, already-lower unchanged.
    const std::string withNul{"AB\0CD", 5U};
    const std::string expectedNul{"ab\0cd", 5U};
    EXPECT_EQ(tfm::file::toLowerAsciiCopy(withNul), expectedNul);
    EXPECT_EQ(tfm::file::toLowerAsciiCopy("already_lower"), "already_lower");

    // trimAsciiView & trimAscii: leading-only, trailing-only, non-trimmed controls & high bits.
    EXPECT_EQ(tfm::file::trimAsciiView(" \t\r\nabc"), "abc");
    EXPECT_EQ(tfm::file::trimAsciiView("abc \t\r\n"), "abc");
    EXPECT_EQ(tfm::file::trimAsciiView("\v\fabc\v\f"), "\v\fabc\v\f");
    EXPECT_EQ(tfm::file::trimAsciiView("\xFF abc \x80"), "\xFF abc \x80");
    EXPECT_EQ(tfm::file::trimAscii(" \t\r\n "), "");
    EXPECT_EQ(tfm::file::trimAscii(" \t a \tb \r\n"), "a \tb");
    const std::string trimNul{"  a\0b  ", 7U};
    const std::string expectedTrimNul{"a\0b", 3U};
    EXPECT_EQ(tfm::file::trimAscii(trimNul), expectedTrimNul);
}

} // namespace
