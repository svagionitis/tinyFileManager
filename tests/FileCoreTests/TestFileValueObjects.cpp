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

} // namespace
