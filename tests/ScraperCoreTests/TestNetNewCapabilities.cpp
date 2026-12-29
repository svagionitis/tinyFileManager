/// @file TestNetNewCapabilities.cpp
/// @brief Edge-case, fault-injection, and MC/DC tests for Section 2.7 Net-New Capabilities.
#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "BatchRetryQueue.h"
#include "FieldProvenance.h"
#include "FileTypes.h"
#include "MediaEntities.h"
#include "MetadataMerge.h"
#include "MockFileSystem.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"
#include "SubtitleDownloader.h"
#include "SubtitleEncoding.h"
#include "ZeroHeapGuard.h"
#include "ZipInflate.h"

namespace tfm::scraper {
namespace {

[[nodiscard]] std::string bytesToStr(const std::vector<std::uint8_t>& bytes) {
    std::string out{};
    out.reserve(bytes.size());
    for (const std::uint8_t b : bytes) {
        out.push_back(static_cast<char>(b));
    }
    return out;
}

void pushLe16(std::string& out, std::uint16_t v) {
    out.push_back(static_cast<char>(static_cast<unsigned char>(v & 0xFFU)));
    out.push_back(static_cast<char>(static_cast<unsigned char>((v >> 8U) & 0xFFU)));
}

void pushLe32(std::string& out, std::uint32_t v) {
    pushLe16(out, static_cast<std::uint16_t>(v & 0xFFFFU));
    pushLe16(out, static_cast<std::uint16_t>((v >> 16U) & 0xFFFFU));
}

// Build a minimal PKZIP local file header entry.
std::string makeZipEntry(std::string_view name,
                         std::uint16_t method,
                         std::uint16_t flags,
                         std::string_view body) {
    std::string z{};
    z.append("PK\x03\x04", 4U);
    pushLe16(z, 20U);                                   // version needed
    pushLe16(z, flags);                                 // general purpose bit flag
    pushLe16(z, method);                                // compression method
    pushLe16(z, 0U);                                    // mod time
    pushLe16(z, 0U);                                    // mod date
    pushLe32(z, 0U);                                    // crc32 (unused by extractor)
    pushLe32(z, static_cast<std::uint32_t>(body.size())); // compressed size
    pushLe32(z, static_cast<std::uint32_t>(body.size())); // uncompressed size
    pushLe16(z, static_cast<std::uint16_t>(name.size()));
    pushLe16(z, 0U);                                    // extra len
    z.append(name);
    z.append(body);
    return z;
}

// --- A. Windows-1251 & Windows-1250 ---

TEST(NetNewCapabilitiesTest, TranscodesCp1251CyrillicAndCp1250Polish) {
    // Windows-1251 "Привет": C0=А, CF=П, F0=р, E8=и, E2=в, E5=е, F2=т
    const char ruBytes[] = {'\xCF', '\xF0', '\xE8', '\xE2', '\xE5', '\xF2'};
    const EncodingConvertResult ruRes{normalizeSubtitleUtf8(
        std::string_view{ruBytes, sizeof(ruBytes)},
        SubtitleEncoding::Auto,
        defaultFallbackForLang(*LanguageCode::create("ru")))};
    ASSERT_TRUE(ruRes.ok);
    EXPECT_EQ(ruRes.detected, SubtitleEncoding::Windows1251);
    EXPECT_EQ(ruRes.text, "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82");

    // Windows-1250 "Łódź": A3=Ł, F3=ó, 64=d, 9F=ź
    const char plBytes[] = {'\xA3', '\xF3', 'd', '\x9F'};
    const EncodingConvertResult plRes{normalizeSubtitleUtf8(
        std::string_view{plBytes, sizeof(plBytes)},
        SubtitleEncoding::Auto,
        defaultFallbackForLang(*LanguageCode::create("pl")))};
    ASSERT_TRUE(plRes.ok);
    EXPECT_EQ(plRes.detected, SubtitleEncoding::Windows1250);
    EXPECT_EQ(plRes.text, "\xC5\x81\xC3\xB3\x64\xC5\xBA");
}

TEST(NetNewCapabilitiesTest, DefaultFallbackForLangIsZeroHeap) {
    const LanguageCode ru{*LanguageCode::create("ru")};
    const LanguageCode pl{*LanguageCode::create("pl")};
    const LanguageCode el{*LanguageCode::create("el")};
    const LanguageCode en{*LanguageCode::create("en")};
    tfm::test::ZeroHeapGuard guard{};
    EXPECT_EQ(defaultFallbackForLang(ru), SubtitleEncoding::Windows1251);
    EXPECT_EQ(defaultFallbackForLang(pl), SubtitleEncoding::Windows1250);
    EXPECT_EQ(defaultFallbackForLang(el), SubtitleEncoding::Windows1253);
    EXPECT_EQ(defaultFallbackForLang(en), SubtitleEncoding::Windows1252);
    EXPECT_EQ(guard.allocCount(), 0U);
}

// --- B. Bounded RFC 1951 ZipInflate & deflate PKZIP extraction ---

TEST(NetNewCapabilitiesTest, InflateStoredBlockAndRejectsBadNlenAndReserved) {
    // BFINAL=1, BTYPE=00 (0x01), LEN=5, NLEN=0xFFFA, payload "Hello"
    const std::uint8_t stored[] = {0x01U, 0x05U, 0x00U, 0xFAU, 0xFFU, 'H', 'e', 'l', 'l', 'o'};
    std::vector<std::uint8_t> out{};
    ASSERT_EQ(inflateDeflate(stored, sizeof(stored), 64U, out), InflateError::Ok);
    EXPECT_EQ(bytesToStr(out), "Hello");

    // Bad ~NLEN.
    const std::uint8_t badNlen[] = {0x01U, 0x05U, 0x00U, 0x00U, 0x00U, 'H', 'e', 'l', 'l', 'o'};
    EXPECT_EQ(inflateDeflate(badNlen, sizeof(badNlen), 64U, out), InflateError::InvalidStream);

    // OutputTooLarge zip-bomb guard.
    EXPECT_EQ(inflateDeflate(stored, sizeof(stored), 4U, out), InflateError::OutputTooLarge);

    // Reserved BTYPE=11 (BFINAL=1 -> 0b111 = 0x07).
    const std::uint8_t reserved[] = {0x07U};
    EXPECT_EQ(inflateDeflate(reserved, sizeof(reserved), 64U, out), InflateError::InvalidStream);

    // Empty / truncated input.
    EXPECT_EQ(inflateDeflate(nullptr, 0U, 64U, out), InflateError::TruncatedInput);
}

TEST(NetNewCapabilitiesTest, InflateFixedHuffmanAndExtractsDeflateZipEntry) {
    // Fixed-Huffman DEFLATE of "Hello" produced by zlib deflateInit2(-15).
    const std::uint8_t fixedHello[] = {0xF3U, 0x48U, 0xCDU, 0xC9U, 0xC9U, 0x07U, 0x00U};
    std::vector<std::uint8_t> out{};
    ASSERT_EQ(inflateDeflate(fixedHello, sizeof(fixedHello), 64U, out), InflateError::Ok);
    EXPECT_EQ(bytesToStr(out), "Hello");

    // Wrap inside PKZIP deflate (method 8) entry.
    const std::string deflateBody(reinterpret_cast<const char*>(fixedHello), sizeof(fixedHello));
    const std::string zip{makeZipEntry("movie.srt", 8U, 0U, deflateBody)};
    std::string extracted{};
    ASSERT_TRUE(SubtitleDownloader::extractSubtitlePayload(zip, extracted));
    EXPECT_EQ(extracted, "Hello");

    // Encrypted entry (flag bit 0x0001) must be rejected.
    const std::string encZip{makeZipEntry("movie.srt", 8U, 0x0001U, deflateBody)};
    EXPECT_FALSE(SubtitleDownloader::extractSubtitlePayload(encZip, extracted));
}

TEST(NetNewCapabilitiesTest, InflateFixedHuffmanBackReferenceAndOutputCap) {
    // Fixed-Huffman DEFLATE of "aaaaaaaaaaaaaaaa" (16 'a' bytes) generated via zlib wbits=-15.
    const std::uint8_t repA[] = {0x4BU, 0x4CU, 0x44U, 0x05U, 0x00U};
    std::vector<std::uint8_t> out{};
    ASSERT_EQ(inflateDeflate(repA, sizeof(repA), 32U, out), InflateError::Ok);
    EXPECT_EQ(out.size(), 16U);
    EXPECT_EQ(bytesToStr(out), std::string(16U, 'a'));

    // Exceed maxOutBytes -> OutputTooLarge.
    EXPECT_EQ(inflateDeflate(repA, sizeof(repA), 10U, out), InflateError::OutputTooLarge);
}

// --- C. Provenance-annotated scrape diff preview ---

TEST(NetNewCapabilitiesTest, DiffMovieProvAnnotatesManualLocksAndFormatsJson) {
    tfm::media::Movie cur{};
    cur.title = "Old \"Title\"";
    cur.plot = "Old plot";

    tfm::media::Movie scraped{};
    scraped.title = "New Title";
    scraped.plot = "New\nplot";

    tfm::media::FieldProvenanceMap prov{};
    tfm::media::markFieldManual(prov, "title", 1000LL);
    prov["plot"] = tfm::media::FieldOrigin{"tmdb", 1000LL, false};

    const auto rows{MetadataMerge::diffMovieProv(cur, scraped, prov, "imdb")};
    bool foundTitle{false};
    bool foundPlot{false};
    for (const auto& r : rows) {
        if (r.diff.fieldKey == "title") {
            foundTitle = true;
            EXPECT_TRUE(r.lockedManual);
            EXPECT_EQ(r.currentProvider, "manual");
            EXPECT_EQ(r.nextProvider, "imdb");
        } else if (r.diff.fieldKey == "plot") {
            foundPlot = true;
            EXPECT_FALSE(r.lockedManual);
            EXPECT_EQ(r.currentProvider, "tmdb");
            EXPECT_EQ(r.nextProvider, "imdb");
        }
    }
    EXPECT_TRUE(foundTitle);
    EXPECT_TRUE(foundPlot);

    const std::string text{MetadataMerge::formatDiffText(rows)};
    EXPECT_NE(text.find("[LOCKED] title"), std::string::npos);
    EXPECT_NE(text.find("[CHANGE] plot (tmdb -> imdb)"), std::string::npos);

    const std::string json{MetadataMerge::formatDiffJson(rows)};
    EXPECT_NE(json.find("\\\"Title\\\""), std::string::npos);
    EXPECT_NE(json.find("New plot"), std::string::npos);
    EXPECT_NE(json.find("\"lockedManual\":true"), std::string::npos);
}

// --- D. BatchRetryQueue ---

TEST(NetNewCapabilitiesTest, BatchRetryQueueBackoffPersistenceAndPruning) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/data"), tfm::file::FileError::Ok);

    BatchRetryQueue q{};
    ASSERT_TRUE(q.enqueue("movie:/a.mkv", ScraperMediaKind::Movie, "tmdb",
                          ScraperError::RateLimited, 1000LL));
    // First attempt -> +30s default backoff.
    EXPECT_TRUE(q.collectDue(30999LL).empty());
    ASSERT_EQ(q.collectDue(31000LL).size(), 1U);

    // Second attempt -> +60s exponential backoff.
    ASSERT_TRUE(q.enqueue("movie:/a.mkv", ScraperMediaKind::Movie, "tmdb",
                          ScraperError::NetworkError, 40000LL));
    EXPECT_TRUE(q.collectDue(99999LL).empty());
    EXPECT_EQ(q.collectDue(100000LL).size(), 1U);

    // Explicit Retry-After override.
    ASSERT_TRUE(q.enqueue("movie:/b.mkv", ScraperMediaKind::Movie, "imdb",
                          ScraperError::RateLimited, 1000LL, 5000LL));
    ASSERT_EQ(q.collectDue(6000LL).size(), 1U);
    EXPECT_EQ(q.collectDue(6000LL)[0U].itemKey, "movie:/b.mkv");

    // Persistence round-trip + traversal rejection.
    EXPECT_FALSE(q.save(fs, "/data/../bad.json"));
    EXPECT_FALSE(q.load(fs, "/data/../bad.json"));
    ASSERT_TRUE(q.save(fs, "/data/batch_retry.json"));

    BatchRetryQueue reloaded{};
    ASSERT_TRUE(reloaded.load(fs, "/data/batch_retry.json"));
    EXPECT_EQ(reloaded.size(), 2U);

    // Exhaust item b and prune.
    for (int i{0}; i < 4; ++i) {
        ASSERT_TRUE(reloaded.enqueue("movie:/b.mkv", ScraperMediaKind::Movie, "imdb",
                                     ScraperError::RateLimited, 1000LL));
    }
    EXPECT_EQ(reloaded.pruneExhausted(5U), 1U);
    EXPECT_EQ(reloaded.size(), 1U);

    EXPECT_TRUE(reloaded.markSucceeded("movie:/a.mkv"));
    EXPECT_FALSE(reloaded.markSucceeded("movie:/a.mkv"));
    EXPECT_EQ(reloaded.size(), 0U);
}

TEST(NetNewCapabilitiesTest, BatchRetryQueueRejectsCorruptJsonWithoutClobbering) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/data"), tfm::file::FileError::Ok);

    BatchRetryQueue q{};
    ASSERT_TRUE(q.enqueue("movie:/keep.mkv", ScraperMediaKind::Movie, "tmdb",
                          ScraperError::NetworkError, 100LL));

    const std::string badVer{R"({"version": 99, "items": []})"};
    std::vector<std::uint8_t> bytes{};
    bytes.reserve(badVer.size());
    for (const char ch : badVer) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    ASSERT_EQ(fs.writeAtomic("/data/bad_retry.json", bytes), tfm::file::FileError::Ok);
    EXPECT_FALSE(q.load(fs, "/data/bad_retry.json"));
    EXPECT_EQ(q.size(), 1U);
}

} // namespace
} // namespace tfm::scraper
