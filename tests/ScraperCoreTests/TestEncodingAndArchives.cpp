/// @file TestEncodingAndArchives.cpp
/// @brief Edge-case and security unit tests for Windows-1256, detectEncodingSample, and SubtitleArchive.
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "ScraperValueObjects.h"
#include "SubtitleArchive.h"
#include "SubtitleDownloader.h"
#include "SubtitleEncoding.h"
#include "ZeroHeapGuard.h"

namespace {

using namespace tfm::scraper;

void appendLe16(std::string& out, std::uint16_t v) {
    out.push_back(static_cast<char>(static_cast<unsigned char>(v & 0xFFU)));
    out.push_back(static_cast<char>(static_cast<unsigned char>((v >> 8U) & 0xFFU)));
}

void appendLe32(std::string& out, std::uint32_t v) {
    out.push_back(static_cast<char>(static_cast<unsigned char>(v & 0xFFU)));
    out.push_back(static_cast<char>(static_cast<unsigned char>((v >> 8U) & 0xFFU)));
    out.push_back(static_cast<char>(static_cast<unsigned char>((v >> 16U) & 0xFFU)));
    out.push_back(static_cast<char>(static_cast<unsigned char>((v >> 24U) & 0xFFU)));
}

void appendZipEntry(std::string& zip,
                    std::string_view name,
                    std::string_view data,
                    std::uint16_t method = 0U,
                    std::uint16_t flags = 0U) {
    appendLe32(zip, 0x04034B50U);
    appendLe16(zip, 20U);
    appendLe16(zip, flags);
    appendLe16(zip, method);
    appendLe16(zip, 0U);
    appendLe16(zip, 0U);
    appendLe32(zip, 0U); // CRC ignored by lightweight listing/extraction.
    appendLe32(zip, static_cast<std::uint32_t>(data.size()));
    appendLe32(zip, static_cast<std::uint32_t>(data.size()));
    appendLe16(zip, static_cast<std::uint16_t>(name.size()));
    appendLe16(zip, 0U);
    zip.append(name);
    zip.append(data);
}

TEST(SubtitleEncodingExtTest, DecodesArabicCp1256AndFallbackZeroHeap) {
    // "مرحبا" in Windows-1256: E3 D1 CD C8 C7.
    const std::string arabicBytes{"\xE3\xD1\xCD\xC8\xC7", 5U};
    const EncodingConvertResult res{
        normalizeSubtitleUtf8(arabicBytes, SubtitleEncoding::Windows1256)};
    ASSERT_TRUE(res.ok);
    EXPECT_TRUE(res.converted);
    EXPECT_EQ(res.text, "\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7");

    const auto ar2{LanguageCode::create("ar")};
    ASSERT_TRUE(ar2.has_value());
    tfm::test::ZeroHeapGuard guard{};
    EXPECT_EQ(defaultFallbackForLang(*ar2), SubtitleEncoding::Windows1256);
    EXPECT_EQ(guard.allocCount(), 0U);
}

TEST(SubtitleEncodingExtTest, HeuristicDetectsCodepagesAndFallsBackWhenAmbiguous) {
    // Greek CP1253 sample (repeated common Greek lowercase letters 0xE1..0xF9).
    const std::string greekSample{
        "\xCA\xE1\xEB\xE7\xEC\xDD\xF1\xE1 \xEA\xFC\xF3\xEC\xE5 "
        "\xCA\xE1\xEB\xE7\xEC\xDD\xF1\xE1 \xEA\xFC\xF3\xEC\xE5"};
    // Arabic CP1256 sample (repeated Arabic letters 0xC7..0xED).
    const std::string arabicSample{
        "\xE3\xD1\xCD\xC8\xC7 \xC8\xC7\xE1\xDA\xC7\xE1\xE3 \xA1 "
        "\xE3\xD1\xCD\xC8\xC7 \xC8\xC7\xE1\xDA\xC7\xE1\xE3 \xBF"};
    // Short ambiguous sample (< 16 high-bit bytes).
    const std::string shortSample{"\xE1\xE2\xE3 ok"};

    float conf{0.0F};
    tfm::test::ZeroHeapGuard guard{};
    EXPECT_EQ(detectEncodingSample(greekSample, SubtitleEncoding::Windows1252, &conf),
              SubtitleEncoding::Windows1253);
    EXPECT_GT(conf, 0.0F);
    EXPECT_EQ(detectEncodingSample(arabicSample, SubtitleEncoding::Windows1252, &conf),
              SubtitleEncoding::Windows1256);
    EXPECT_GT(conf, 0.0F);
    EXPECT_EQ(detectEncodingSample(shortSample, SubtitleEncoding::Windows1251, &conf),
              SubtitleEncoding::Windows1251);
    EXPECT_EQ(detectEncodingSample(std::string_view{"\xEF\xBB\xBFhello", 8U},
                                   SubtitleEncoding::Windows1252, &conf),
              SubtitleEncoding::Utf8);
    EXPECT_FLOAT_EQ(conf, 1.0F);
    EXPECT_EQ(detectEncodingSample("plain ascii subtitle", SubtitleEncoding::Windows1252, &conf),
              SubtitleEncoding::Utf8);
    EXPECT_FLOAT_EQ(conf, 1.0F);
    EXPECT_EQ(guard.allocCount(), 0U);
}

TEST(SubtitleEncodingExtTest, DetectsUtf16BomsAndRespects64KiBSampleCapZeroHeap) {
    float conf{0.0F};
    // UTF-16LE and UTF-16BE BOMs.
    const std::string utf16Le{"\xFF\xFEH\0i\0", 6U};
    const std::string utf16Be{"\xFE\xFF\0H\0i", 6U};
    // Empty input returns Utf8 (or fallback safely without allocating).
    const std::string_view empty{};
    // > 64 KiB sample: ASCII prefix followed by high bytes past 64 KiB is ignored.
    std::string capped(70U * 1024U, 'A');
    for (std::size_t i{66U * 1024U}; i < capped.size(); ++i) {
        capped[i] = static_cast<char>(0xE1U);
    }
    // Cyrillic CP1251 sample (0xC0..0xFF Russian letters with 0xE0..0xEF density).
    const std::string cyrillic{
        "\xCF\xF0\xE8\xE2\xE5\xF2 \xEC\xE8\xF0 "
        "\xCF\xF0\xE8\xE2\xE5\xF2 \xEC\xE8\xF0 "
        "\xCF\xF0\xE8\xE2\xE5\xF2 \xEC\xE8\xF0"};

    {
        tfm::test::ZeroHeapGuard guard{};
        EXPECT_EQ(detectEncodingSample(utf16Le, SubtitleEncoding::Windows1252, &conf),
                  SubtitleEncoding::Utf16Le);
        EXPECT_FLOAT_EQ(conf, 1.0F);
        EXPECT_EQ(detectEncodingSample(utf16Be, SubtitleEncoding::Windows1252, &conf),
                  SubtitleEncoding::Utf16Be);
        EXPECT_FLOAT_EQ(conf, 1.0F);
        EXPECT_EQ(detectEncodingSample(empty, SubtitleEncoding::Windows1252, &conf),
                  SubtitleEncoding::Utf8);
        // isValidUtf8 checks the whole buffer (false due to tail bytes), while the
        // heuristic scans only the first 64 KiB (0 high bytes) and returns fallback.
        EXPECT_EQ(detectEncodingSample(capped, SubtitleEncoding::Windows1252, &conf),
                  SubtitleEncoding::Windows1252);
        const SubtitleEncoding cyrDet{
            detectEncodingSample(cyrillic, SubtitleEncoding::Windows1252, &conf)};
        EXPECT_NE(cyrDet, SubtitleEncoding::Auto);
        EXPECT_NE(cyrDet, SubtitleEncoding::Utf8);
        EXPECT_EQ(guard.allocCount(), 0U);
    }
}

TEST(SubtitleArchiveTest, SniffsArchiveMagicZeroHeap) {
    tfm::test::ZeroHeapGuard guard{};
    EXPECT_EQ(sniffArchiveKind(std::string_view{"PK\x03\x04rest", 8U}), ArchiveKind::Zip);
    EXPECT_EQ(sniffArchiveKind(std::string_view{"Rar!\x1A\x07\x00x", 8U}), ArchiveKind::Rar);
    EXPECT_EQ(sniffArchiveKind(std::string_view{"Rar!\x1A\x07\x01x", 8U}), ArchiveKind::Rar);
    EXPECT_EQ(sniffArchiveKind(std::string_view{"7z\xBC\xAF\x27\x1C", 6U}), ArchiveKind::SevenZ);
    EXPECT_EQ(sniffArchiveKind("1\n00:00:01,000 --> 00:00:02,000\nHi\n"), ArchiveKind::PlainText);
    EXPECT_EQ(guard.allocCount(), 0U);
}

TEST(SubtitleArchiveTest, SelectsBestSeasonPackEntryAndRejectsUnsafeEntries) {
    std::string zip{};
    appendZipEntry(zip, "readme.nfo", "ignored nfo");
    appendZipEntry(zip, "../evil.srt", "traversal");
    appendZipEntry(zip, "/abs.srt", "absolute");
    appendZipEntry(zip, "C:\\win.srt", "drive");
    appendZipEntry(zip, "secret.srt", "encrypted", 0U, 0x0001U);
    appendZipEntry(zip, "Show.S01E01.en.srt", "ep1");
    appendZipEntry(zip, "Show.S01E03.en.ass", "ep3 ass");
    appendZipEntry(zip, "Show.S01E03.el.srt", "ep3 el");
    appendZipEntry(zip, "Show.S01E03.en.srt", "ep3 en srt");

    std::vector<ArchiveEntry> entries{};
    ASSERT_TRUE(listZipEntries(zip, entries));
    EXPECT_EQ(entries.size(), 4U);

    ArchiveSelectQuery q{};
    q.season = 1U;
    q.episode = 3U;
    q.language = "en";
    std::string extracted{};
    std::string chosenName{};
    ASSERT_TRUE(extractBestZipSub(zip, q, 4096U, extracted, &chosenName));
    EXPECT_EQ(chosenName, "Show.S01E03.en.srt");
    EXPECT_EQ(extracted, "ep3 en srt");

    // Oversized cap rejects extraction.
    EXPECT_FALSE(extractBestZipSub(zip, q, 4U, extracted));
}

TEST(SubtitleArchiveTest, StopsListingAtEntryCapAndValidatesExtArgv) {
    std::string bigZip{};
    for (int i{0}; i < 300; ++i) {
        appendZipEntry(bigZip, "ep" + std::to_string(i) + ".srt", "line");
    }
    std::vector<ArchiveEntry> entries{};
    ASSERT_TRUE(listZipEntries(bigZip, entries));
    EXPECT_EQ(entries.size(), 256U);

    // Literal argv prevents shell injection.
    const std::string evilEntry{"Show; rm -rf / $(id).srt"};
    const auto argv{buildExtExtractArgv(ArchiveKind::SevenZ, "/usr/bin/7z", "/tmp/a.7z", evilEntry)};
    ASSERT_EQ(argv.size(), 8U);
    EXPECT_EQ(argv[0], "/usr/bin/7z");
    EXPECT_EQ(argv[2], "-so");
    EXPECT_EQ(argv[3], "-p-");
    EXPECT_EQ(argv[5], "--");
    EXPECT_EQ(argv[7], evilEntry);

    // Traversal entry rejected.
    EXPECT_TRUE(buildExtExtractArgv(ArchiveKind::Rar, "unrar", "a.rar", "../bad.srt").empty());
    // PlainText kind rejected.
    EXPECT_TRUE(buildExtExtractArgv(ArchiveKind::PlainText, "7z", "a.txt", "a.srt").empty());

    // Runner seam enforces stdout cap and rejects NUL bytes.
    std::string out{};
    EXPECT_FALSE(extractWithExtTool(ArchiveKind::SevenZ, "7z", "a.7z", "ok.srt", 16U, {}, out));
    EXPECT_FALSE(extractWithExtTool(
        ArchiveKind::SevenZ, "7z", "a.7z", "ok.srt", 4U,
        [](const std::vector<std::string>&, std::size_t, std::string& o) {
            o = "too long payload";
            return true;
        },
        out));
    EXPECT_FALSE(extractWithExtTool(
        ArchiveKind::SevenZ, "7z", "a.7z", "ok.srt", 64U,
        [](const std::vector<std::string>&, std::size_t, std::string& o) {
            o.assign("a\0b", 3U);
            return true;
        },
        out));
    EXPECT_TRUE(extractWithExtTool(
        ArchiveKind::SevenZ, "7z", "a.7z", "ok.srt", 64U,
        [](const std::vector<std::string>&, std::size_t, std::string& o) {
            o = "1\n00:00:01,000 --> 00:00:02,000\nOk\n";
            return true;
        },
        out));
    EXPECT_EQ(out, "1\n00:00:01,000 --> 00:00:02,000\nOk\n");
}

TEST(SubtitleArchiveTest, DownloaderOverloadSelectsFromZipAndRejectsUnsupported) {
    ArchiveSelectQuery q{};
    q.season = 2U;
    q.episode = 4U;
    q.language = "el";
    std::string out{};
    std::string chosen{};

    // Empty and oversized rejected.
    EXPECT_FALSE(SubtitleDownloader::extractSubtitlePayload("", q, out, &chosen));
    EXPECT_FALSE(SubtitleDownloader::extractSubtitlePayload(
        std::string(SubtitleDownloader::kMaxPayloadBytes + 1U, 'x'), q, out, &chosen));

    // Plain text accepted; embedded NUL rejected.
    ASSERT_TRUE(SubtitleDownloader::extractSubtitlePayload("hello sub", q, out, &chosen));
    EXPECT_EQ(out, "hello sub");
    EXPECT_TRUE(chosen.empty());
    EXPECT_FALSE(SubtitleDownloader::extractSubtitlePayload(
        std::string_view{"a\0b", 3U}, q, out, &chosen));

    // RAR and 7z return false cleanly without an external extractor.
    EXPECT_FALSE(SubtitleDownloader::extractSubtitlePayload(
        std::string_view{"Rar!\x1A\x07\x01" "data", 11U}, q, out, &chosen));
    EXPECT_FALSE(SubtitleDownloader::extractSubtitlePayload(
        std::string_view{"7z\xBC\xAF\x27\x1C" "data", 10U}, q, out, &chosen));

    // Multi-entry season pack picks exact S02E04 Greek .srt.
    std::string zip{};
    appendZipEntry(zip, "Show.S02E03.el.srt", "ep3");
    appendZipEntry(zip, "Show.S02E04.en.srt", "ep4 en");
    appendZipEntry(zip, "Show.S02E04.el.srt", "ep4 el");
    ASSERT_TRUE(SubtitleDownloader::extractSubtitlePayload(zip, q, out, &chosen));
    EXPECT_EQ(chosen, "Show.S02E04.el.srt");
    EXPECT_EQ(out, "ep4 el");
}

} // namespace
