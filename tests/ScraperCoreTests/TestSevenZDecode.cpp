/// @file TestSevenZDecode.cpp
/// @brief Unit, boundary, MC/DC, security, and integration tests for built-in .7z decoder.
#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "SevenZDecode.h"
#include "SubtitleArchive.h"
#include "SubtitleDownloader.h"

namespace {

using tfm::scraper::ArchiveEntry;
using tfm::scraper::ArchiveSelectQuery;
using tfm::scraper::SevenZError;
using tfm::scraper::SubtitleDownloader;
using tfm::scraper::extract7zEntry;
using tfm::scraper::extractBest7zSub;
using tfm::scraper::list7zEntries;

constexpr std::uint8_t kCopy7z[120U]{
    0x37U, 0x7AU, 0xBCU, 0xAFU, 0x27U, 0x1CU, 0x00U, 0x04U, 0xDEU, 0xB5U, 0xE3U, 0x4EU,
    0x2AU, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x2EU, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0x6BU, 0x1CU, 0xD3U, 0xE8U, 0x31U, 0x0AU, 0x30U, 0x30U,
    0x3AU, 0x30U, 0x30U, 0x3AU, 0x30U, 0x31U, 0x2CU, 0x30U, 0x30U, 0x30U, 0x20U, 0x2DU,
    0x2DU, 0x3EU, 0x20U, 0x30U, 0x30U, 0x3AU, 0x30U, 0x30U, 0x3AU, 0x30U, 0x33U, 0x2CU,
    0x30U, 0x30U, 0x30U, 0x0AU, 0x48U, 0x65U, 0x6CU, 0x6CU, 0x6FU, 0x20U, 0x37U, 0x7AU,
    0x21U, 0x0AU, 0x01U, 0x04U, 0x06U, 0x00U, 0x01U, 0x09U, 0x2AU, 0x00U, 0x07U, 0x0BU,
    0x01U, 0x00U, 0x01U, 0x01U, 0x00U, 0x0CU, 0x2AU, 0x00U, 0x00U, 0x05U, 0x01U, 0x11U,
    0x15U, 0x00U, 0x6DU, 0x00U, 0x6FU, 0x00U, 0x76U, 0x00U, 0x69U, 0x00U, 0x65U, 0x00U,
    0x2EU, 0x00U, 0x73U, 0x00U, 0x72U, 0x00U, 0x74U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U};

constexpr std::uint8_t kLzma17z[127U]{
    0x37U, 0x7AU, 0xBCU, 0xAFU, 0x27U, 0x1CU, 0x00U, 0x04U, 0x04U, 0x90U, 0x58U, 0xAFU,
    0x29U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x36U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0xE2U, 0x60U, 0x05U, 0x90U, 0x00U, 0x18U, 0x82U, 0x82U,
    0x5CU, 0x0CU, 0x66U, 0x2CU, 0xDDU, 0xC0U, 0x8DU, 0x74U, 0x9FU, 0x60U, 0x1FU, 0x2CU,
    0xBAU, 0x21U, 0xA8U, 0x34U, 0xAEU, 0x45U, 0xF1U, 0xBBU, 0x57U, 0xFDU, 0x0FU, 0x31U,
    0xBFU, 0xDFU, 0xC6U, 0x52U, 0x35U, 0x95U, 0x21U, 0xC2U, 0xFFU, 0xCBU, 0x5EU, 0x00U,
    0x00U, 0x01U, 0x04U, 0x06U, 0x00U, 0x01U, 0x09U, 0x29U, 0x00U, 0x07U, 0x0BU, 0x01U,
    0x00U, 0x01U, 0x23U, 0x03U, 0x01U, 0x01U, 0x05U, 0x5DU, 0x00U, 0x00U, 0x01U, 0x00U,
    0x0CU, 0x2AU, 0x00U, 0x00U, 0x05U, 0x01U, 0x11U, 0x15U, 0x00U, 0x6DU, 0x00U, 0x6FU,
    0x00U, 0x76U, 0x00U, 0x69U, 0x00U, 0x65U, 0x00U, 0x2EU, 0x00U, 0x73U, 0x00U, 0x72U,
    0x00U, 0x74U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U};

constexpr std::uint8_t kLzma27z[123U]{
    0x37U, 0x7AU, 0xBCU, 0xAFU, 0x27U, 0x1CU, 0x00U, 0x04U, 0xBAU, 0x94U, 0x55U, 0xC3U,
    0x2BU, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x30U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0xF4U, 0x18U, 0xD7U, 0xB2U, 0xE0U, 0x00U, 0x29U, 0x00U,
    0x23U, 0x5DU, 0x00U, 0x18U, 0x82U, 0x82U, 0x5CU, 0x0CU, 0x66U, 0x2CU, 0xDDU, 0xC0U,
    0x8DU, 0x74U, 0x9FU, 0x60U, 0x1FU, 0x2CU, 0xBAU, 0x21U, 0xA8U, 0x34U, 0xAEU, 0x45U,
    0xF1U, 0xBBU, 0x57U, 0xFDU, 0x0FU, 0x31U, 0xBFU, 0xDFU, 0xC6U, 0x51U, 0xB7U, 0x7AU,
    0xDFU, 0x00U, 0x00U, 0x01U, 0x04U, 0x06U, 0x00U, 0x01U, 0x09U, 0x2BU, 0x00U, 0x07U,
    0x0BU, 0x01U, 0x00U, 0x01U, 0x21U, 0x21U, 0x01U, 0x08U, 0x0CU, 0x2AU, 0x00U, 0x00U,
    0x05U, 0x01U, 0x11U, 0x15U, 0x00U, 0x6DU, 0x00U, 0x6FU, 0x00U, 0x76U, 0x00U, 0x69U,
    0x00U, 0x65U, 0x00U, 0x2EU, 0x00U, 0x73U, 0x00U, 0x72U, 0x00U, 0x74U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U};

constexpr std::uint8_t kMulti7z[210U]{
    0x37U, 0x7AU, 0xBCU, 0xAFU, 0x27U, 0x1CU, 0x00U, 0x04U, 0xE2U, 0x48U, 0x9BU, 0x51U,
    0x2DU, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x85U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0x67U, 0xDBU, 0xADU, 0xAAU, 0xE0U, 0x00U, 0x4BU, 0x00U,
    0x25U, 0x5DU, 0x00U, 0x18U, 0x82U, 0x82U, 0x5CU, 0x0CU, 0x66U, 0x2CU, 0xDDU, 0xC0U,
    0x8DU, 0x74U, 0x9FU, 0x60U, 0x1FU, 0x2CU, 0xBAU, 0x21U, 0xA7U, 0x19U, 0x0BU, 0x4CU,
    0xA2U, 0xE1U, 0x41U, 0xE8U, 0x7BU, 0xCFU, 0xB2U, 0x29U, 0x7BU, 0x98U, 0xA8U, 0xF0U,
    0x91U, 0x22U, 0x29U, 0x00U, 0x00U, 0x01U, 0x04U, 0x06U, 0x00U, 0x01U, 0x09U, 0x2DU,
    0x00U, 0x07U, 0x0BU, 0x01U, 0x00U, 0x01U, 0x21U, 0x21U, 0x01U, 0x08U, 0x0CU, 0x4CU,
    0x00U, 0x08U, 0x0DU, 0x03U, 0x09U, 0x24U, 0x24U, 0x00U, 0x00U, 0x05U, 0x03U, 0x11U,
    0x63U, 0x00U, 0x53U, 0x00U, 0x68U, 0x00U, 0x6FU, 0x00U, 0x77U, 0x00U, 0x2EU, 0x00U,
    0x53U, 0x00U, 0x30U, 0x00U, 0x31U, 0x00U, 0x45U, 0x00U, 0x30U, 0x00U, 0x31U, 0x00U,
    0x2EU, 0x00U, 0x65U, 0x00U, 0x6EU, 0x00U, 0x2EU, 0x00U, 0x73U, 0x00U, 0x72U, 0x00U,
    0x74U, 0x00U, 0x00U, 0x00U, 0x53U, 0x00U, 0x68U, 0x00U, 0x6FU, 0x00U, 0x77U, 0x00U,
    0x2EU, 0x00U, 0x53U, 0x00U, 0x30U, 0x00U, 0x31U, 0x00U, 0x45U, 0x00U, 0x30U, 0x00U,
    0x32U, 0x00U, 0x2EU, 0x00U, 0x65U, 0x00U, 0x6CU, 0x00U, 0x2EU, 0x00U, 0x73U, 0x00U,
    0x72U, 0x00U, 0x74U, 0x00U, 0x00U, 0x00U, 0x72U, 0x00U, 0x65U, 0x00U, 0x61U, 0x00U,
    0x64U, 0x00U, 0x6DU, 0x00U, 0x65U, 0x00U, 0x2EU, 0x00U, 0x74U, 0x00U, 0x78U, 0x00U,
    0x74U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U};

constexpr std::uint8_t kUnicode7z[83U]{
    0x37U, 0x7AU, 0xBCU, 0xAFU, 0x27U, 0x1CU, 0x00U, 0x04U, 0x7FU, 0x2BU, 0xADU, 0x3CU,
    0x03U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x30U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0xFFU, 0x8AU, 0xDCU, 0x0BU, 0x6FU, 0x6BU, 0x0AU, 0x01U,
    0x04U, 0x06U, 0x00U, 0x01U, 0x09U, 0x03U, 0x00U, 0x07U, 0x0BU, 0x01U, 0x00U, 0x01U,
    0x01U, 0x00U, 0x0CU, 0x03U, 0x00U, 0x00U, 0x05U, 0x01U, 0x11U, 0x17U, 0x00U, 0xC4U,
    0x03U, 0xB1U, 0x03U, 0xB9U, 0x03U, 0xBDU, 0x03U, 0xAFU, 0x03U, 0xB1U, 0x03U, 0x2EU,
    0x00U, 0x73U, 0x00U, 0x72U, 0x00U, 0x74U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U};

constexpr std::uint8_t kTraversal7z[119U]{
    0x37U, 0x7AU, 0xBCU, 0xAFU, 0x27U, 0x1CU, 0x00U, 0x04U, 0x38U, 0x34U, 0x7DU, 0x0AU,
    0x09U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x4EU, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0x3BU, 0x2AU, 0xBDU, 0x9BU, 0x62U, 0x61U, 0x64U, 0x0AU,
    0x67U, 0x6FU, 0x6FU, 0x64U, 0x0AU, 0x01U, 0x04U, 0x06U, 0x00U, 0x01U, 0x09U, 0x09U,
    0x00U, 0x07U, 0x0BU, 0x01U, 0x00U, 0x01U, 0x01U, 0x00U, 0x0CU, 0x09U, 0x00U, 0x08U,
    0x0DU, 0x02U, 0x09U, 0x04U, 0x00U, 0x00U, 0x05U, 0x02U, 0x11U, 0x2FU, 0x00U, 0x2EU,
    0x00U, 0x2EU, 0x00U, 0x2FU, 0x00U, 0x65U, 0x00U, 0x73U, 0x00U, 0x63U, 0x00U, 0x61U,
    0x00U, 0x70U, 0x00U, 0x65U, 0x00U, 0x2EU, 0x00U, 0x73U, 0x00U, 0x72U, 0x00U, 0x74U,
    0x00U, 0x00U, 0x00U, 0x73U, 0x00U, 0x61U, 0x00U, 0x66U, 0x00U, 0x65U, 0x00U, 0x2EU,
    0x00U, 0x73U, 0x00U, 0x72U, 0x00U, 0x74U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U};

constexpr std::uint8_t kAbsPath7z[94U]{
    0x37U, 0x7AU, 0xBCU, 0xAFU, 0x27U, 0x1CU, 0x00U, 0x04U, 0xFDU, 0xE6U, 0x41U, 0xA4U,
    0x04U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x3AU, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0xC3U, 0xCFU, 0x76U, 0xC4U, 0x62U, 0x61U, 0x64U, 0x0AU,
    0x01U, 0x04U, 0x06U, 0x00U, 0x01U, 0x09U, 0x04U, 0x00U, 0x07U, 0x0BU, 0x01U, 0x00U,
    0x01U, 0x01U, 0x00U, 0x0CU, 0x04U, 0x00U, 0x00U, 0x05U, 0x01U, 0x11U, 0x21U, 0x00U,
    0x2FU, 0x00U, 0x65U, 0x00U, 0x74U, 0x00U, 0x63U, 0x00U, 0x2FU, 0x00U, 0x70U, 0x00U,
    0x61U, 0x00U, 0x73U, 0x00U, 0x73U, 0x00U, 0x77U, 0x00U, 0x64U, 0x00U, 0x2EU, 0x00U,
    0x73U, 0x00U, 0x72U, 0x00U, 0x74U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U};

constexpr std::uint8_t kNullPayload7z[79U]{
    0x37U, 0x7AU, 0xBCU, 0xAFU, 0x27U, 0x1CU, 0x00U, 0x04U, 0x5CU, 0x0AU, 0xA4U, 0xF2U,
    0x05U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x2AU, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0xCFU, 0x16U, 0x36U, 0xC0U, 0x61U, 0x62U, 0x00U, 0x63U,
    0x64U, 0x01U, 0x04U, 0x06U, 0x00U, 0x01U, 0x09U, 0x05U, 0x00U, 0x07U, 0x0BU, 0x01U,
    0x00U, 0x01U, 0x01U, 0x00U, 0x0CU, 0x05U, 0x00U, 0x00U, 0x05U, 0x01U, 0x11U, 0x11U,
    0x00U, 0x6EU, 0x00U, 0x75U, 0x00U, 0x6CU, 0x00U, 0x2EU, 0x00U, 0x73U, 0x00U, 0x72U,
    0x00U, 0x74U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U};

constexpr std::uint8_t kBigDict7z[89U]{
    0x37U, 0x7AU, 0xBCU, 0xAFU, 0x27U, 0x1CU, 0x00U, 0x04U, 0x7FU, 0xF8U, 0x15U, 0x49U,
    0x05U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x34U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0x73U, 0x0AU, 0x62U, 0x7CU, 0x00U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x01U, 0x04U, 0x06U, 0x00U, 0x01U, 0x09U, 0x05U, 0x00U, 0x07U, 0x0BU, 0x01U,
    0x00U, 0x01U, 0x23U, 0x03U, 0x01U, 0x01U, 0x05U, 0x5DU, 0x00U, 0x00U, 0x00U, 0x40U,
    0x0CU, 0x01U, 0x00U, 0x00U, 0x05U, 0x01U, 0x11U, 0x13U, 0x00U, 0x62U, 0x00U, 0x6FU,
    0x00U, 0x6DU, 0x00U, 0x62U, 0x00U, 0x2EU, 0x00U, 0x73U, 0x00U, 0x72U, 0x00U, 0x74U,
    0x00U, 0x00U, 0x00U, 0x00U, 0x00U};

constexpr std::uint8_t kBadCodec7z[71U]{
    0x37U, 0x7AU, 0xBCU, 0xAFU, 0x27U, 0x1CU, 0x00U, 0x04U, 0x1CU, 0x3FU, 0xD1U, 0x33U,
    0x01U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x26U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0x90U, 0xD1U, 0x2AU, 0x90U, 0x78U, 0x01U, 0x04U, 0x06U,
    0x00U, 0x01U, 0x09U, 0x01U, 0x00U, 0x07U, 0x0BU, 0x01U, 0x00U, 0x01U, 0x01U, 0x7FU,
    0x0CU, 0x01U, 0x00U, 0x00U, 0x05U, 0x01U, 0x11U, 0x0DU, 0x00U, 0x78U, 0x00U, 0x2EU,
    0x00U, 0x73U, 0x00U, 0x72U, 0x00U, 0x74U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U};

std::string bytesToStr(const std::uint8_t* data, std::size_t len) {
    std::string out{};
    out.reserve(len);
    for (std::size_t i{0U}; i < len; ++i) {
        out.push_back(static_cast<char>(data[i]));
    }
    return out;
}

TEST(SevenZDecodeTests, ExtractsCopyLzma1AndLzma2Fixtures) {
    constexpr std::string_view kExpected{"1\n00:00:01,000 --> 00:00:03,000\nHello 7z!\n"};
    const ArchiveSelectQuery q{};

    for (const std::string& arc : {
             bytesToStr(kCopy7z, sizeof(kCopy7z)),
             bytesToStr(kLzma17z, sizeof(kLzma17z)),
             bytesToStr(kLzma27z, sizeof(kLzma27z))}) {
        std::vector<ArchiveEntry> entries{};
        ASSERT_EQ(list7zEntries(arc, entries), SevenZError::Ok);
        ASSERT_EQ(entries.size(), 1U);
        EXPECT_EQ(entries[0].name, "movie.srt");
        EXPECT_TRUE(entries[0].isSubtitle);
        EXPECT_EQ(entries[0].uncompSize, kExpected.size());

        std::string text{};
        std::string winName{};
        ASSERT_TRUE(extractBest7zSub(arc, q, 4096U, text, &winName));
        EXPECT_EQ(text, kExpected);
        EXPECT_EQ(winName, "movie.srt");
    }
}

TEST(SevenZDecodeTests, MultiEntrySolidLzma2SelectsBestSubtitle) {
    const std::string arc{bytesToStr(kMulti7z, sizeof(kMulti7z))};
    std::vector<ArchiveEntry> entries{};
    ASSERT_EQ(list7zEntries(arc, entries), SevenZError::Ok);
    ASSERT_EQ(entries.size(), 3U);

    ArchiveSelectQuery q{};
    q.season = 1U;
    q.episode = 2U;
    q.language = "el";
    std::string text{};
    std::string winName{};
    ASSERT_TRUE(extractBest7zSub(arc, q, 4096U, text, &winName));
    EXPECT_EQ(winName, "Show.S01E02.el.srt");
    EXPECT_EQ(text, "1\n00:00:01,000 --> 00:00:02,000\nEp2\n");
}

TEST(SevenZDecodeTests, HandlesUtf16GreekFilenames) {
    const std::string arc{bytesToStr(kUnicode7z, sizeof(kUnicode7z))};
    std::vector<ArchiveEntry> entries{};
    ASSERT_EQ(list7zEntries(arc, entries), SevenZError::Ok);
    ASSERT_EQ(entries.size(), 1U);
    EXPECT_EQ(entries[0].name, "\xCF\x84\xCE\xB1\xCE\xB9\xCE\xBD\xCE\xAF\xCE\xB1.srt");

    std::string text{};
    ASSERT_TRUE(extractBest7zSub(arc, ArchiveSelectQuery{}, 1024U, text));
    EXPECT_EQ(text, "ok\n");
}

TEST(SevenZDecodeTests, RejectsPathTraversalAbsolutePathsAndNullPayloads) {
    const std::string trav{bytesToStr(kTraversal7z, sizeof(kTraversal7z))};
    std::vector<ArchiveEntry> entries{};
    ASSERT_EQ(list7zEntries(trav, entries), SevenZError::Ok);
    ASSERT_EQ(entries.size(), 1U);
    EXPECT_EQ(entries[0].name, "safe.srt");

    std::vector<std::uint8_t> rawOut{};
    EXPECT_EQ(extract7zEntry(trav, 0U, 1024U, rawOut), SevenZError::EntryNotFound);
    EXPECT_EQ(extract7zEntry(trav, 1U, 1024U, rawOut), SevenZError::Ok);

    const std::string absArc{bytesToStr(kAbsPath7z, sizeof(kAbsPath7z))};
    ASSERT_EQ(list7zEntries(absArc, entries), SevenZError::Ok);
    EXPECT_TRUE(entries.empty());
    EXPECT_EQ(extract7zEntry(absArc, 0U, 1024U, rawOut), SevenZError::EntryNotFound);

    const std::string nulArc{bytesToStr(kNullPayload7z, sizeof(kNullPayload7z))};
    std::string text{};
    EXPECT_FALSE(extractBest7zSub(nulArc, ArchiveSelectQuery{}, 1024U, text));
}

TEST(SevenZDecodeTests, EnforcesBoundsBombsAndBadIndices) {
    const std::string arc{bytesToStr(kCopy7z, sizeof(kCopy7z))};
    std::vector<std::uint8_t> out{};
    constexpr std::size_t kExactLen{42U};

    // Exact maxOutBytes boundary (MC/DC): 0 fails, len-1 fails, len passes.
    EXPECT_EQ(extract7zEntry(arc, 0U, 0U, out), SevenZError::OutputTooLarge);
    EXPECT_EQ(extract7zEntry(arc, 0U, kExactLen - 1U, out), SevenZError::OutputTooLarge);
    EXPECT_EQ(extract7zEntry(arc, 0U, kExactLen, out), SevenZError::Ok);
    EXPECT_EQ(out.size(), kExactLen);

    // Out-of-range entry index.
    EXPECT_EQ(extract7zEntry(arc, 99U, 1024U, out), SevenZError::EntryNotFound);

    // Oversized input (> 16 MiB).
    std::string huge((16U * 1024U * 1024U) + 1U, 'A');
    huge[0] = 0x37;
    huge[1] = 0x7A;
    std::vector<ArchiveEntry> entries{};
    EXPECT_EQ(list7zEntries(huge, entries), SevenZError::InputTooLarge);
    EXPECT_EQ(extract7zEntry(huge, 0U, 1024U, out), SevenZError::InputTooLarge);

    // 1 GiB LZMA dictionary must fail safely without allocating 1 GiB.
    const std::string bigDict{bytesToStr(kBigDict7z, sizeof(kBigDict7z))};
    const SevenZError bigDictErr{extract7zEntry(bigDict, 0U, 1024U, out)};
    EXPECT_TRUE((bigDictErr == SevenZError::AllocLimit) ||
                (bigDictErr == SevenZError::InvalidArchive));

    // Unknown codec ID returns UnsupportedCodec.
    const std::string badCodec{bytesToStr(kBadCodec7z, sizeof(kBadCodec7z))};
    EXPECT_EQ(extract7zEntry(badCodec, 0U, 1024U, out), SevenZError::UnsupportedCodec);
}

TEST(SevenZDecodeTests, RejectsEmptyTruncatedAndCorruptCrc) {
    std::vector<ArchiveEntry> entries{};
    std::vector<std::uint8_t> out{};
    EXPECT_EQ(list7zEntries("", entries), SevenZError::InvalidArchive);
    EXPECT_EQ(list7zEntries("not a 7z archive", entries), SevenZError::InvalidArchive);
    EXPECT_EQ(extract7zEntry("", 0U, 1024U, out), SevenZError::InvalidArchive);

    const std::string valid{bytesToStr(kCopy7z, sizeof(kCopy7z))};
    const std::size_t cuts[]{6U, 16U, 31U, 40U, valid.size() - 1U};
    for (const std::size_t cut : cuts) {
        EXPECT_NE(list7zEntries(std::string_view{valid}.substr(0U, cut), entries),
                  SevenZError::Ok);
    }

    std::string badCrc{valid};
    badCrc[badCrc.size() - 5U] = static_cast<char>(badCrc[badCrc.size() - 5U] ^ 0xFF);
    EXPECT_EQ(list7zEntries(badCrc, entries), SevenZError::InvalidArchive);
}

TEST(SevenZDecodeTests, IntegratesWithSubtitleDownloaderAndPreservesRarFalse) {
    const std::string arc{bytesToStr(kLzma27z, sizeof(kLzma27z))};
    std::string text{};
    std::string name{};
    ASSERT_TRUE(SubtitleDownloader::extractSubtitlePayload(
        arc, ArchiveSelectQuery{}, text, &name));
    EXPECT_EQ(name, "movie.srt");
    EXPECT_EQ(text, "1\n00:00:01,000 --> 00:00:03,000\nHello 7z!\n");

    // RAR must still return false (external extractor only).
    const std::uint8_t rarMagic[8U]{0x52U, 0x61U, 0x72U, 0x21U, 0x1AU, 0x07U, 0x01U, 0x00U};
    EXPECT_FALSE(SubtitleDownloader::extractSubtitlePayload(
        bytesToStr(rarMagic, sizeof(rarMagic)), ArchiveSelectQuery{}, text, &name));
}

struct Test7zItem final {
    std::vector<std::uint16_t> nameUtf16{};
    std::string data{};
    bool isDir{false};
};

std::uint32_t testCrc32(const std::vector<std::uint8_t>& buf) noexcept {
    std::uint32_t crc{0xFFFFFFFFU};
    for (const std::uint8_t b : buf) {
        crc ^= static_cast<std::uint32_t>(b);
        for (int k{0}; k < 8; ++k) {
            const std::uint32_t mask{((crc & 1U) != 0U) ? 0xEDB88320U : 0U};
            crc = (crc >> 1U) ^ mask;
        }
    }
    return ~crc;
}

void pushVarU64(std::vector<std::uint8_t>& out, std::uint64_t val) {
    if (val < 0x80U) {
        out.push_back(static_cast<std::uint8_t>(val));
        return;
    }
    for (std::uint32_t n{1U}; n < 8U; ++n) {
        const std::uint64_t limit{std::uint64_t{1U} << (7U * (n + 1U))};
        if (val < limit) {
            const std::uint32_t shift{8U * n};
            const std::uint8_t prefix{static_cast<std::uint8_t>((0xFFU << (8U - n)) & 0xFFU)};
            out.push_back(static_cast<std::uint8_t>(prefix | static_cast<std::uint8_t>(val >> shift)));
            for (std::uint32_t i{0U}; i < n; ++i) {
                out.push_back(static_cast<std::uint8_t>((val >> (8U * i)) & 0xFFU));
            }
            return;
        }
    }
    out.push_back(0xFFU);
    for (std::uint32_t i{0U}; i < 8U; ++i) {
        out.push_back(static_cast<std::uint8_t>((val >> (8U * i)) & 0xFFU));
    }
}

void pushLe32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (std::uint32_t i{0U}; i < 4U; ++i) {
        out.push_back(static_cast<std::uint8_t>((v >> (8U * i)) & 0xFFU));
    }
}

void pushLe64(std::vector<std::uint8_t>& out, std::uint64_t v) {
    for (std::uint32_t i{0U}; i < 8U; ++i) {
        out.push_back(static_cast<std::uint8_t>((v >> (8U * i)) & 0xFFU));
    }
}

std::vector<std::uint16_t> asciiUtf16(std::string_view s) {
    std::vector<std::uint16_t> out{};
    out.reserve(s.size());
    for (const char c : s) {
        out.push_back(static_cast<std::uint16_t>(static_cast<unsigned char>(c)));
    }
    return out;
}

std::string buildCopy7z(const std::vector<Test7zItem>& items,
                        std::uint64_t solidExtraBytes = 0U) {
    std::vector<std::uint8_t> packed{};
    std::vector<std::size_t> nonEmptySizes{};
    std::size_t emptyCount{0U};
    std::size_t emptyFileCount{0U};
    for (const Test7zItem& it : items) {
        if (it.isDir || it.data.empty()) {
            ++emptyCount;
            if (!it.isDir) {
                ++emptyFileCount;
            }
        } else {
            nonEmptySizes.push_back(it.data.size());
            for (const char c : it.data) {
                packed.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(c)));
            }
        }
    }

    const std::uint64_t folderUnpack{static_cast<std::uint64_t>(packed.size()) + solidExtraBytes};
    std::vector<std::uint8_t> hdr{};
    hdr.push_back(0x01U); // kHeader
    if (!nonEmptySizes.empty()) {
        hdr.push_back(0x04U); // kMainStreamsInfo
        hdr.push_back(0x06U); // kPackInfo
        pushVarU64(hdr, 0U);
        pushVarU64(hdr, 1U);
        hdr.push_back(0x09U); // kSize
        pushVarU64(hdr, static_cast<std::uint64_t>(packed.size()));
        hdr.push_back(0x00U);

        hdr.push_back(0x07U); // kUnpackInfo
        hdr.push_back(0x0BU); // kFolder
        pushVarU64(hdr, 1U);
        hdr.push_back(0x00U);
        pushVarU64(hdr, 1U);
        hdr.push_back(0x01U); // Copy coder len=1
        hdr.push_back(0x00U); // Copy coder id=0
        hdr.push_back(0x0CU); // kCodersUnpackSize
        pushVarU64(hdr, folderUnpack);
        hdr.push_back(0x00U);

        if ((nonEmptySizes.size() > 1U) || (solidExtraBytes > 0U)) {
            const std::uint64_t totalStreams{
                static_cast<std::uint64_t>(nonEmptySizes.size()) +
                ((solidExtraBytes > 0U) ? 1U : 0U)};
            hdr.push_back(0x08U); // kSubStreamsInfo
            hdr.push_back(0x0DU); // kNumUnpackStream
            pushVarU64(hdr, totalStreams);
            hdr.push_back(0x09U); // kSize
            const std::size_t explicitCount{(solidExtraBytes > 0U)
                                                ? nonEmptySizes.size()
                                                : (nonEmptySizes.size() - 1U)};
            for (std::size_t i{0U}; i < explicitCount; ++i) {
                pushVarU64(hdr, static_cast<std::uint64_t>(nonEmptySizes[i]));
            }
            hdr.push_back(0x00U);
        }
        hdr.push_back(0x00U); // kEnd MainStreamsInfo
    }

    hdr.push_back(0x05U); // kFilesInfo
    pushVarU64(hdr, static_cast<std::uint64_t>(items.size()));

    if (emptyCount > 0U) {
        const std::size_t maskBytes{(items.size() + 7U) / 8U};
        std::vector<std::uint8_t> emptyMask(maskBytes, 0U);
        for (std::size_t i{0U}; i < items.size(); ++i) {
            if (items[i].isDir || items[i].data.empty()) {
                emptyMask[i / 8U] = static_cast<std::uint8_t>(
                    emptyMask[i / 8U] | static_cast<std::uint8_t>(0x80U >> (i % 8U)));
            }
        }
        hdr.push_back(0x0EU); // kEmptyStream
        pushVarU64(hdr, static_cast<std::uint64_t>(emptyMask.size()));
        hdr.insert(hdr.end(), emptyMask.begin(), emptyMask.end());

        if (emptyFileCount > 0U) {
            const std::size_t efBytes{(emptyCount + 7U) / 8U};
            std::vector<std::uint8_t> efMask(efBytes, 0U);
            std::size_t eIdx{0U};
            for (const Test7zItem& it : items) {
                if (it.isDir || it.data.empty()) {
                    if (!it.isDir) {
                        efMask[eIdx / 8U] = static_cast<std::uint8_t>(
                            efMask[eIdx / 8U] | static_cast<std::uint8_t>(0x80U >> (eIdx % 8U)));
                    }
                    ++eIdx;
                }
            }
            hdr.push_back(0x0FU); // kEmptyFile
            pushVarU64(hdr, static_cast<std::uint64_t>(efMask.size()));
            hdr.insert(hdr.end(), efMask.begin(), efMask.end());
        }
    }

    std::vector<std::uint8_t> namesRaw{0x00U}; // external = 0
    for (const Test7zItem& it : items) {
        for (const std::uint16_t u : it.nameUtf16) {
            namesRaw.push_back(static_cast<std::uint8_t>(u & 0xFFU));
            namesRaw.push_back(static_cast<std::uint8_t>((u >> 8U) & 0xFFU));
        }
        namesRaw.push_back(0x00U);
        namesRaw.push_back(0x00U);
    }
    hdr.push_back(0x11U); // kName
    pushVarU64(hdr, static_cast<std::uint64_t>(namesRaw.size()));
    hdr.insert(hdr.end(), namesRaw.begin(), namesRaw.end());
    hdr.push_back(0x00U); // kEnd FilesInfo
    hdr.push_back(0x00U); // kEnd Header

    std::vector<std::uint8_t> startHdr{};
    pushLe64(startHdr, static_cast<std::uint64_t>(packed.size()));
    pushLe64(startHdr, static_cast<std::uint64_t>(hdr.size()));
    pushLe32(startHdr, testCrc32(hdr));

    std::vector<std::uint8_t> full{0x37U, 0x7AU, 0xBCU, 0xAFU, 0x27U, 0x1CU, 0x00U, 0x04U};
    pushLe32(full, testCrc32(startHdr));
    full.insert(full.end(), startHdr.begin(), startHdr.end());
    full.insert(full.end(), packed.begin(), packed.end());
    full.insert(full.end(), hdr.begin(), hdr.end());
    return bytesToStr(full.data(), full.size());
}

TEST(SevenZDecodeTests, DecodesThreeAndFourByteUtf16AndRejectsInvalidNames) {
    // 3-byte UTF-8: U+20AC Euro sign -> E2 82 AC
    Test7zItem euro{{0x20ACU, '.', 's', 'r', 't'}, "e", false};
    // 4-byte UTF-8 surrogate pair: U+1F3AC (D83C DFAC) -> F0 9F 8E AC
    Test7zItem emoji{{0xD83CU, 0xDFACU, '.', 's', 'r', 't'}, "m", false};
    // Invalid names that must be skipped by list7zEntries and rejected by extract7zEntry.
    Test7zItem loneHigh{{'a', 0xD83DU}, "x", false};
    Test7zItem badLow{{0xD83DU, 'A', '.', 's', 'r', 't'}, "x", false};
    Test7zItem strayLow{{0xDC00U, '.', 's', 'r', 't'}, "x", false};
    std::vector<std::uint16_t> longName(1030U, 'a');
    longName[1026U] = '.';
    longName[1027U] = 's';
    longName[1028U] = 'r';
    longName[1029U] = 't';
    Test7zItem overlong{std::move(longName), "x", false};

    // Embedded NUL inside kName breaks NUL-terminated table framing in SzArEx_Open.
    Test7zItem embNul{{'a', 0x0000U, 'b', '.', 's', 'r', 't'}, "x", false};
    const std::string embNulArc{buildCopy7z({embNul})};
    std::vector<ArchiveEntry> entries{};
    EXPECT_EQ(list7zEntries(embNulArc, entries), SevenZError::InvalidArchive);

    const std::string arc{buildCopy7z(
        {euro, emoji, loneHigh, badLow, strayLow, overlong})};
    ASSERT_EQ(list7zEntries(arc, entries), SevenZError::Ok);
    ASSERT_EQ(entries.size(), 2U);
    EXPECT_EQ(entries[0].name, "\xE2\x82\xAC.srt");
    EXPECT_EQ(entries[1].name, "\xF0\x9F\x8E\xAC.srt");

    std::vector<std::uint8_t> out{};
    EXPECT_EQ(extract7zEntry(arc, 0U, 1024U, out), SevenZError::Ok);
    EXPECT_EQ(extract7zEntry(arc, 1U, 1024U, out), SevenZError::Ok);
    EXPECT_EQ(extract7zEntry(arc, 2U, 1024U, out), SevenZError::EntryNotFound);
    EXPECT_EQ(extract7zEntry(arc, 3U, 1024U, out), SevenZError::EntryNotFound);
    EXPECT_EQ(extract7zEntry(arc, 4U, 1024U, out), SevenZError::EntryNotFound);
    EXPECT_EQ(extract7zEntry(arc, 5U, 1024U, out), SevenZError::EntryNotFound);
}

TEST(SevenZDecodeTests, SkipsDirectoriesAndExtractsEmptyFiles) {
    const std::string arc{buildCopy7z({
        {asciiUtf16("sub"), "", true},
        {asciiUtf16("empty.srt"), "", false},
        {asciiUtf16("ok.srt"), "hi\n", false},
    })};

    std::vector<ArchiveEntry> entries{};
    ASSERT_EQ(list7zEntries(arc, entries), SevenZError::Ok);
    ASSERT_EQ(entries.size(), 2U);
    EXPECT_EQ(entries[0].name, "empty.srt");
    EXPECT_EQ(entries[0].uncompSize, 0U);
    EXPECT_EQ(entries[1].name, "ok.srt");

    std::vector<std::uint8_t> out{};
    EXPECT_EQ(extract7zEntry(arc, 0U, 1024U, out), SevenZError::EntryNotFound);
    ASSERT_EQ(extract7zEntry(arc, 1U, 1024U, out), SevenZError::Ok);
    EXPECT_TRUE(out.empty());
    ASSERT_EQ(extract7zEntry(arc, 2U, 1024U, out), SevenZError::Ok);
    EXPECT_EQ(out.size(), 3U);
}

TEST(SevenZDecodeTests, CapsListingAt256Entries) {
    std::vector<Test7zItem> items{};
    items.reserve(260U);
    for (std::size_t i{0U}; i < 260U; ++i) {
        items.push_back(Test7zItem{asciiUtf16("e" + std::to_string(i) + ".srt"), "x", false});
    }
    const std::string arc{buildCopy7z(items)};
    std::vector<ArchiveEntry> entries{};
    ASSERT_EQ(list7zEntries(arc, entries), SevenZError::Ok);
    EXPECT_EQ(entries.size(), 256U);
}

std::string buildLzma2SolidBomb(std::uint64_t padBytes) {
    const std::vector<std::uint8_t> packed{0x00U}; // Minimal LZMA2 end marker
    std::vector<std::uint8_t> hdr{};
    hdr.push_back(0x01U); // kHeader
    hdr.push_back(0x04U); // kMainStreamsInfo
    hdr.push_back(0x06U); // kPackInfo
    pushVarU64(hdr, 0U);
    pushVarU64(hdr, 1U);
    hdr.push_back(0x09U); // kSize
    pushVarU64(hdr, static_cast<std::uint64_t>(packed.size()));
    hdr.push_back(0x00U);

    hdr.push_back(0x07U); // kUnpackInfo
    hdr.push_back(0x0BU); // kFolder
    pushVarU64(hdr, 1U);
    hdr.push_back(0x00U);
    pushVarU64(hdr, 1U);
    hdr.push_back(0x21U); // LZMA2 coder id len=1 with properties
    hdr.push_back(0x21U); // LZMA2 coder id=0x21
    pushVarU64(hdr, 1U);  // props len
    hdr.push_back(0x08U); // 64 KiB dict
    hdr.push_back(0x0CU); // kCodersUnpackSize
    pushVarU64(hdr, 1U + padBytes);
    hdr.push_back(0x00U);

    hdr.push_back(0x08U); // kSubStreamsInfo
    hdr.push_back(0x0DU); // kNumUnpackStream
    pushVarU64(hdr, 2U);
    hdr.push_back(0x09U); // kSize
    pushVarU64(hdr, 1U);  // file 0 is 1 byte; file 1 gets padBytes
    hdr.push_back(0x00U);
    hdr.push_back(0x00U); // kEnd MainStreamsInfo

    hdr.push_back(0x05U); // kFilesInfo
    pushVarU64(hdr, 2U);
    std::vector<std::uint8_t> namesRaw{0x00U};
    for (const std::string_view n : {std::string_view{"a.srt"}, std::string_view{"b.bin"}}) {
        for (const char c : n) {
            namesRaw.push_back(static_cast<std::uint8_t>(c));
            namesRaw.push_back(0x00U);
        }
        namesRaw.push_back(0x00U);
        namesRaw.push_back(0x00U);
    }
    hdr.push_back(0x11U);
    pushVarU64(hdr, static_cast<std::uint64_t>(namesRaw.size()));
    hdr.insert(hdr.end(), namesRaw.begin(), namesRaw.end());
    hdr.push_back(0x00U);
    hdr.push_back(0x00U);

    std::vector<std::uint8_t> startHdr{};
    pushLe64(startHdr, static_cast<std::uint64_t>(packed.size()));
    pushLe64(startHdr, static_cast<std::uint64_t>(hdr.size()));
    pushLe32(startHdr, testCrc32(hdr));

    std::vector<std::uint8_t> full{0x37U, 0x7AU, 0xBCU, 0xAFU, 0x27U, 0x1CU, 0x00U, 0x04U};
    pushLe32(full, testCrc32(startHdr));
    full.insert(full.end(), startHdr.begin(), startHdr.end());
    full.insert(full.end(), packed.begin(), packed.end());
    full.insert(full.end(), hdr.begin(), hdr.end());
    return bytesToStr(full.data(), full.size());
}

TEST(SevenZDecodeTests, DeterministicAllocLimitAndCorruptStream) {
    // Solid LZMA2 folder with 36 MiB unpack size exceeds 32 MiB bounded allocator limit.
    const std::string overAlloc{buildLzma2SolidBomb(36U * 1024U * 1024U)};
    std::vector<std::uint8_t> out{};
    EXPECT_EQ(extract7zEntry(overAlloc, 0U, 1024U, out), SevenZError::AllocLimit);

    // Flip a byte inside LZMA2 payload while keeping valid header CRCs.
    std::string badStream{bytesToStr(kLzma27z, sizeof(kLzma27z))};
    badStream[36U] = static_cast<char>(badStream[36U] ^ 0xFF);
    EXPECT_EQ(extract7zEntry(badStream, 0U, 1024U, out), SevenZError::InvalidArchive);
}

TEST(SevenZDecodeTests, ExtractBest7zSubNegativePathsAndMaxClamp) {
    std::string text{};
    std::string name{"stale"};
    // list7zEntries failure path clears outText and outEntryName.
    EXPECT_FALSE(extractBest7zSub("bad", ArchiveSelectQuery{}, 1024U, text, &name));
    EXPECT_TRUE(text.empty());
    EXPECT_TRUE(name.empty());

    // Archive with only non-subtitle entry hits best < 0.
    const std::string noSub{buildCopy7z({{asciiUtf16("readme.txt"), "info", false}})};
    EXPECT_FALSE(extractBest7zSub(noSub, ArchiveSelectQuery{}, 1024U, text));

    // Valid subtitle entry exceeding caller maxOutBytes fails cleanly.
    const std::string valid{bytesToStr(kCopy7z, sizeof(kCopy7z))};
    EXPECT_FALSE(extractBest7zSub(valid, ArchiveSelectQuery{}, 4U, text));

    // Caller maxOutBytes > 4 MiB clamps to kMax7zOutBytes and succeeds.
    std::vector<std::uint8_t> out{};
    EXPECT_EQ(extract7zEntry(valid, 0U, 64U * 1024U * 1024U, out), SevenZError::Ok);
    EXPECT_EQ(out.size(), 42U);
}

} // namespace
