/// @file TestZipInflate.cpp
/// @brief Full-coverage unit, boundary, truncation, and fuzz-sweep tests for ZipInflate.
#include <cstddef>
#include <cstdint>

#include <array>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "SubtitleDownloader.h"
#include "SubtitleEncoding.h"
#include "ZipInflate.h"

namespace tfm::scraper {
namespace {

// Minimal bit-writer helper to construct exact malformed/edge RFC 1951 streams.
struct BitWriter final {
    std::vector<std::uint8_t> bytes{};
    std::uint64_t buf{0U};
    std::uint32_t bits{0U};

    void writeBits(std::uint32_t val, std::uint32_t count) {
        buf |= (static_cast<std::uint64_t>(val) << bits);
        bits += count;
        while (bits >= 8U) {
            bytes.push_back(static_cast<std::uint8_t>(buf & 0xFFU));
            buf >>= 8U;
            bits -= 8U;
        }
    }

    // Write MSB-first canonical Huffman code.
    void writeHuff(std::uint32_t code, std::uint32_t len) {
        for (std::uint32_t i{0U}; i < len; ++i) {
            const std::uint32_t bit{(code >> (len - 1U - i)) & 1U};
            writeBits(bit, 1U);
        }
    }

    void flush() {
        if (bits > 0U) {
            bytes.push_back(static_cast<std::uint8_t>(buf & 0xFFU));
            buf = 0U;
            bits = 0U;
        }
    }
};

void pushLe16(std::string& out, std::uint16_t v) {
    out.push_back(static_cast<char>(static_cast<unsigned char>(v & 0xFFU)));
    out.push_back(static_cast<char>(static_cast<unsigned char>((v >> 8U) & 0xFFU)));
}

void pushLe32(std::string& out, std::uint32_t v) {
    pushLe16(out, static_cast<std::uint16_t>(v & 0xFFFFU));
    pushLe16(out, static_cast<std::uint16_t>((v >> 16U) & 0xFFFFU));
}

[[nodiscard]] std::string bytesToStr(const std::vector<std::uint8_t>& bytes) {
    std::string out{};
    out.reserve(bytes.size());
    for (const std::uint8_t b : bytes) {
        out.push_back(static_cast<char>(b));
    }
    return out;
}

std::string makeDeflateZip(std::string_view name, const std::uint8_t* body, std::size_t len) {
    std::string z{};
    z.append("PK\x03\x04", 4U);
    pushLe16(z, 20U);
    pushLe16(z, 0U);
    pushLe16(z, 8U); // DEFLATE
    pushLe16(z, 0U);
    pushLe16(z, 0U);
    pushLe32(z, 0U);
    pushLe32(z, static_cast<std::uint32_t>(len));
    pushLe32(z, static_cast<std::uint32_t>(len));
    pushLe16(z, static_cast<std::uint16_t>(name.size()));
    pushLe16(z, 0U);
    z.append(name);
    z.append(reinterpret_cast<const char*>(body), len);
    return z;
}

constexpr std::string_view kExpectedSrt{
    "1\n00:00:01,000 --> 00:00:03,500\nHello, world! Welcome to tinyFileManager.\n\n"
    "2\n00:00:04,000 --> 00:00:06,500\nHello, world! Testing dynamic Huffman DEFLATE.\n\n"
    "3\n00:00:07,000 --> 00:00:09,500\nThe quick brown fox jumps over the lazy dog 0123456789.\n\n"
    "4\n00:00:10,000 --> 00:00:12,500\nThe quick brown fox jumps over the lazy dog 0123456789!\n\n"
    "5\n00:00:13,000 --> 00:00:15,500\nRepeating pattern: abcdefghij abcdefghij abcdefghij!\n\n"};

// zlib.compressobj(level=9, wbits=-15) output of kExpectedSrt (first block BTYPE=10 dynamic Huffman).
constexpr std::array<std::uint8_t, 213U> kDynamicSrtDeflate{{
    0xA5U, 0xCFU, 0xBDU, 0x6EU, 0xC2U, 0x30U, 0x14U, 0x05U, 0xE0U, 0xDDU, 0x4FU, 0x71U,
    0xD8U, 0x43U, 0x65U, 0xE7U, 0x07U, 0x0AU, 0x03U, 0x52U, 0x25U, 0x40U, 0x0CU, 0xEDU,
    0x52U, 0x45U, 0xEAU, 0x6CU, 0x92U, 0x9BU, 0x60U, 0xEAU, 0xD8U, 0xC1U, 0x38U, 0xA5U,
    0xE9U, 0xD3U, 0xD7U, 0x8DU, 0xC8U, 0x12U, 0xB1U, 0x55U, 0xBAU, 0xC3U, 0xD1U, 0x39U,
    0xD2U, 0x27U, 0x5DU, 0xC1U, 0x38U, 0x5FU, 0xFFU, 0x9DU, 0x88U, 0x38U, 0xE7U, 0x98U,
    0xCFU, 0x37U, 0xB8U, 0x17U, 0x49U, 0x94U, 0x71U, 0xCEU, 0x0EU, 0xA4U, 0xB5U, 0x8DU,
    0x70U, 0xB3U, 0x4EU, 0x97U, 0x33U, 0x7CU, 0x90U, 0x2EU, 0x6CU, 0x43U, 0xF0U, 0x16U,
    0x5EU, 0x99U, 0x7EU, 0xAFU, 0x34U, 0xBDU, 0x49U, 0x23U, 0x6BU, 0x72U, 0x4FU, 0x8CU,
    0xC5U, 0x23U, 0x95U, 0x4EU, 0xA9U, 0xC5U, 0x03U, 0x2AU, 0xA7U, 0x6BU, 0x20U, 0x6AU,
    0x94U, 0xBDU, 0x91U, 0x8DU, 0x2AU, 0x70U, 0xE8U, 0xAAU, 0xAAU, 0x91U, 0x06U, 0xDBU,
    0xDDU, 0xFEU, 0xF5U, 0x25U, 0xDFU, 0x05U, 0x2FU, 0x19U, 0xBDU, 0xE5U, 0xD4U, 0x5BU,
    0x0DU, 0x5EU, 0x7EU, 0x22U, 0x5CU, 0x3AU, 0x55U, 0x7CU, 0xE2U, 0xE8U, 0xECU, 0xCDU,
    0xA0U, 0xB2U, 0xDFU, 0x38U, 0x77U, 0x4DU, 0x7BU, 0x85U, 0xFDU, 0x22U, 0x07U, 0x1FU,
    0x66U, 0x2DU, 0x7FU, 0x7AU, 0x94U, 0xB6U, 0x06U, 0x17U, 0x71U, 0x92U, 0x66U, 0x8BU,
    0xE5U, 0xF3U, 0x2AU, 0xC0U, 0xE9U, 0x1DU, 0x16U, 0x7CU, 0x02U, 0x8BU, 0xF8U, 0x1FU,
    0xF0U, 0x8CU, 0xB1U, 0x6CU, 0x84U, 0x93U, 0x29U, 0x9CU, 0x0DU, 0xF0U, 0x3BU, 0xB5U,
    0x24U, 0x87U, 0xAFU, 0x5BU, 0xE9U, 0x3DU, 0x39U, 0xB3U, 0x86U, 0x3CU, 0x16U, 0x25U,
    0x55U, 0xF5U, 0x49U, 0x9DU, 0x1FU, 0xC7U, 0xA0U, 0xFEU, 0x02U}};

TEST(ZipInflateTest, HandlesNullEmptyAndZeroLengthFinalBlocks) {
    std::vector<std::uint8_t> out{0xAAU, 0xBBU};
    EXPECT_EQ(inflateDeflate(nullptr, 0U, 64U, out), InflateError::TruncatedInput);
    EXPECT_TRUE(out.empty());

    EXPECT_EQ(inflateDeflate(nullptr, 4U, 64U, out), InflateError::TruncatedInput);

    // Empty fixed-Huffman block: BFINAL=1, BTYPE=01, EOB(256)=7-bit 0000000.
    const std::uint8_t emptyFixed[] = {0x03U, 0x00U};
    out = {0x01U};
    ASSERT_EQ(inflateDeflate(emptyFixed, sizeof(emptyFixed), 0U, out), InflateError::Ok);
    EXPECT_TRUE(out.empty());

    // Empty stored block: BFINAL=1, BTYPE=00, LEN=0, NLEN=0xFFFF.
    const std::uint8_t emptyStored[] = {0x01U, 0x00U, 0x00U, 0xFFU, 0xFFU};
    ASSERT_EQ(inflateDeflate(emptyStored, sizeof(emptyStored), 0U, out), InflateError::Ok);
    EXPECT_TRUE(out.empty());
}

TEST(ZipInflateTest, StoredBlockMultiBlockExactBoundsAndErrors) {
    // Non-final stored "Hi" + final stored "!"
    const std::uint8_t multi[] = {
        0x00U, 0x02U, 0x00U, 0xFDU, 0xFFU, 'H', 'i',
        0x01U, 0x01U, 0x00U, 0xFEU, 0xFFU, '!'};
    std::vector<std::uint8_t> out{};

    // Exact boundary succeeds; 1 byte less fails with OutputTooLarge.
    ASSERT_EQ(inflateDeflate(multi, sizeof(multi), 3U, out), InflateError::Ok);
    EXPECT_EQ(bytesToStr(out), "Hi!");
    EXPECT_EQ(inflateDeflate(multi, sizeof(multi), 2U, out), InflateError::OutputTooLarge);
    EXPECT_TRUE(out.empty());

    // Every prefix truncation of multi returns TruncatedInput.
    for (std::size_t cut{0U}; cut < sizeof(multi); ++cut) {
        EXPECT_EQ(inflateDeflate(multi, cut, 64U, out), InflateError::TruncatedInput);
        EXPECT_TRUE(out.empty());
    }

    // Mismatched ~NLEN.
    const std::uint8_t badNlen[] = {0x01U, 0x02U, 0x00U, 0x00U, 0x00U, 'A', 'B'};
    EXPECT_EQ(inflateDeflate(badNlen, sizeof(badNlen), 64U, out), InflateError::InvalidStream);
}

TEST(ZipInflateTest, MixedStoredAndFixedHuffmanMultiBlock) {
    // Block 1 (non-final, BTYPE=00): "AB"
    // Block 2 (final, BTYPE=01): "CD" + EOB
    BitWriter bw{};
    bw.writeBits(0U, 1U); // BFINAL=0
    bw.writeBits(0U, 2U); // BTYPE=00
    bw.flush();
    bw.bytes.push_back(0x02U);
    bw.bytes.push_back(0x00U);
    bw.bytes.push_back(0xFDU);
    bw.bytes.push_back(0xFFU);
    bw.bytes.push_back('A');
    bw.bytes.push_back('B');

    bw.writeBits(1U, 1U); // BFINAL=1
    bw.writeBits(1U, 2U); // BTYPE=01
    // Fixed Huffman: 0..143 are 8 bits starting at 00110000 (0x30).
    bw.writeHuff(0x30U + 'C', 8U);
    bw.writeHuff(0x30U + 'D', 8U);
    bw.writeHuff(0U, 7U); // EOB 256
    bw.flush();

    std::vector<std::uint8_t> out{};
    ASSERT_EQ(inflateDeflate(bw.bytes.data(), bw.bytes.size(), 64U, out), InflateError::Ok);
    EXPECT_EQ(bytesToStr(out), "ABCD");
}

TEST(ZipInflateTest, FixedHuffmanEdgeCasesLiteralCapInvalidDistAndReservedSyms) {
    std::vector<std::uint8_t> out{};

    // Literal hits maxOutBytes == 0 -> OutputTooLarge.
    {
        BitWriter bw{};
        bw.writeBits(1U, 1U);
        bw.writeBits(1U, 2U);
        bw.writeHuff(0x30U + 'X', 8U);
        bw.writeHuff(0U, 7U);
        bw.flush();
        EXPECT_EQ(inflateDeflate(bw.bytes.data(), bw.bytes.size(), 0U, out),
                  InflateError::OutputTooLarge);
    }

    // Back-reference distance > current output size (0) -> InvalidStream.
    {
        BitWriter bw{};
        bw.writeBits(1U, 1U);
        bw.writeBits(1U, 2U);
        // Symbol 257 (length 3): fixed code = 7-bit 0000001.
        bw.writeHuff(1U, 7U);
        // Distance sym 0 (dist 1): 5-bit 00000.
        bw.writeHuff(0U, 5U);
        bw.writeHuff(0U, 7U);
        bw.flush();
        EXPECT_EQ(inflateDeflate(bw.bytes.data(), bw.bytes.size(), 64U, out),
                  InflateError::InvalidStream);
    }

    // Reserved literal/length symbol 286 (8-bit 11000110) -> InvalidStream.
    {
        BitWriter bw{};
        bw.writeBits(1U, 1U);
        bw.writeBits(1U, 2U);
        bw.writeHuff(0xC6U, 8U);
        bw.flush();
        EXPECT_EQ(inflateDeflate(bw.bytes.data(), bw.bytes.size(), 64U, out),
                  InflateError::InvalidStream);
    }

    // Reserved distance symbol 30 (5-bit 11110) after valid literal + length 257 -> InvalidStream.
    {
        BitWriter bw{};
        bw.writeBits(1U, 1U);
        bw.writeBits(1U, 2U);
        bw.writeHuff(0x30U + 'Z', 8U);
        bw.writeHuff(1U, 7U);   // len 3
        bw.writeHuff(30U, 5U);  // invalid dist sym 30
        bw.flush();
        EXPECT_EQ(inflateDeflate(bw.bytes.data(), bw.bytes.size(), 64U, out),
                  InflateError::InvalidStream);
    }

    // Truncated extra bits for length symbol 265 (1 extra bit) after literal.
    {
        BitWriter bw{};
        bw.writeBits(1U, 1U);
        bw.writeBits(1U, 2U);
        bw.writeHuff(0x30U + 'Z', 8U);
        // Symbol 265 is 7-bit 0001001.
        bw.writeHuff(9U, 7U);
        // Omit extra bit and distance code.
        bw.flush();
        EXPECT_NE(inflateDeflate(bw.bytes.data(), bw.bytes.size(), 64U, out), InflateError::Ok);
    }
}

TEST(ZipInflateTest, DynamicHuffmanSrtRoundTripBoundariesAndAllPrefixes) {
    std::vector<std::uint8_t> out{};
    ASSERT_EQ(inflateDeflate(kDynamicSrtDeflate.data(), kDynamicSrtDeflate.size(),
                             kExpectedSrt.size(), out),
              InflateError::Ok);
    EXPECT_EQ(bytesToStr(out), kExpectedSrt);

    // 1 byte below exact decompressed size triggers OutputTooLarge.
    EXPECT_EQ(inflateDeflate(kDynamicSrtDeflate.data(), kDynamicSrtDeflate.size(),
                             kExpectedSrt.size() - 1U, out),
              InflateError::OutputTooLarge);
    EXPECT_TRUE(out.empty());

    // Every single prefix truncation must fail cleanly with empty output.
    for (std::size_t cut{0U}; cut < kDynamicSrtDeflate.size(); ++cut) {
        const InflateError err{
            inflateDeflate(kDynamicSrtDeflate.data(), cut, kExpectedSrt.size(), out)};
        EXPECT_NE(err, InflateError::Ok) << "cut=" << cut;
        EXPECT_TRUE(out.empty()) << "cut=" << cut;
    }

    // End-to-end inside PKZIP deflate archive via SubtitleDownloader.
    const std::string zip{makeDeflateZip("dynamic.srt", kDynamicSrtDeflate.data(),
                                         kDynamicSrtDeflate.size())};
    std::string extracted{};
    ASSERT_TRUE(SubtitleDownloader::extractSubtitlePayload(zip, extracted));
    EXPECT_EQ(extracted, kExpectedSrt);
}

TEST(ZipInflateTest, DynamicHuffmanRejectsInvalidHeadersAndOversubscribedTree) {
    std::vector<std::uint8_t> out{};

    // HLIT > 286 (hlitRaw = 30 -> nlen = 287).
    {
        BitWriter bw{};
        bw.writeBits(1U, 1U);
        bw.writeBits(2U, 2U);
        bw.writeBits(30U, 5U); // invalid nlen = 287
        bw.writeBits(0U, 5U);
        bw.writeBits(0U, 4U);
        bw.flush();
        EXPECT_EQ(inflateDeflate(bw.bytes.data(), bw.bytes.size(), 64U, out),
                  InflateError::InvalidStream);
    }

    // HDIST > 30 (hdistRaw = 30 -> ndist = 31).
    {
        BitWriter bw{};
        bw.writeBits(1U, 1U);
        bw.writeBits(2U, 2U);
        bw.writeBits(0U, 5U);
        bw.writeBits(30U, 5U); // invalid ndist = 31
        bw.writeBits(0U, 4U);
        bw.flush();
        EXPECT_EQ(inflateDeflate(bw.bytes.data(), bw.bytes.size(), 64U, out),
                  InflateError::InvalidStream);
    }

    // Oversubscribed code-length Huffman table (3 symbols all assigned length 1).
    {
        BitWriter bw{};
        bw.writeBits(1U, 1U);
        bw.writeBits(2U, 2U);
        bw.writeBits(0U, 5U); // nlen = 257
        bw.writeBits(0U, 5U); // ndist = 1
        bw.writeBits(0U, 4U); // ncode = 4
        bw.writeBits(1U, 3U);
        bw.writeBits(1U, 3U);
        bw.writeBits(1U, 3U);
        bw.writeBits(0U, 3U);
        bw.flush();
        EXPECT_EQ(inflateDeflate(bw.bytes.data(), bw.bytes.size(), 64U, out),
                  InflateError::InvalidStream);
    }

    // Repeat symbol 16 at idx == 0 -> InvalidStream.
    {
        BitWriter bw{};
        bw.writeBits(1U, 1U);
        bw.writeBits(2U, 2U);
        bw.writeBits(0U, 5U); // nlen = 257
        bw.writeBits(0U, 5U); // ndist = 1
        bw.writeBits(0U, 4U); // ncode = 4 -> order: 16, 17, 18, 0
        bw.writeBits(1U, 3U); // sym 16 -> len 1 (code 0)
        bw.writeBits(0U, 3U);
        bw.writeBits(0U, 3U);
        bw.writeBits(0U, 3U);
        bw.writeHuff(0U, 1U); // emit sym 16 at idx == 0
        bw.flush();
        EXPECT_EQ(inflateDeflate(bw.bytes.data(), bw.bytes.size(), 64U, out),
                  InflateError::InvalidStream);
    }
}

TEST(ZipInflateTest, SingleByteBitFlipSweepNeverCrashesOrCorruptsOutput) {
    // Flip each byte of the dynamic SRT stream with 0xFF and confirm clean handling.
    std::vector<std::uint8_t> out{};
    for (std::size_t i{0U}; i < kDynamicSrtDeflate.size(); ++i) {
        std::array<std::uint8_t, kDynamicSrtDeflate.size()> mutated{kDynamicSrtDeflate};
        mutated[i] ^= 0xFFU;
        const InflateError err{
            inflateDeflate(mutated.data(), mutated.size(), kExpectedSrt.size() * 2U, out)};
        if (err != InflateError::Ok) {
            EXPECT_TRUE(out.empty());
        } else {
            EXPECT_LE(out.size(), kExpectedSrt.size() * 2U);
        }
    }
}

TEST(ZipInflateTest, ExtractsDeflateZipAndNormalizesAllSupportedEncodings) {
    struct Case final {
        const char* name;
        const std::uint8_t* deflated;
        std::size_t deflatedLen;
        SubtitleEncoding hint;
        SubtitleEncoding fallback;
        std::string_view expectedText;
    };

    static constexpr std::uint8_t kCp1253[] = {
        0x33U, 0xE4U, 0xE5U, 0x32U, 0x30U, 0xB0U, 0x02U, 0x21U, 0x43U, 0x1DU,
        0x03U, 0x03U, 0x03U, 0x05U, 0x5DU, 0x5DU, 0x3BU, 0x05U, 0xA8U, 0x80U,
        0x11U, 0x48U, 0x80U, 0x97U, 0xEBU, 0xF0U, 0xD3U, 0x97U, 0x0FU, 0x15U,
        0x3EU, 0xBFU, 0xFFU, 0xAAU, 0xC8U, 0xCBU, 0x05U, 0x00U};
    static constexpr std::uint8_t kCp1252[] = {
        0x33U, 0xE4U, 0xE5U, 0x32U, 0x30U, 0xB0U, 0x02U, 0x21U, 0x43U, 0x1DU,
        0x03U, 0x03U, 0x03U, 0x05U, 0x5DU, 0x5DU, 0x3BU, 0x05U, 0xA8U, 0x80U,
        0x11U, 0x48U, 0x80U, 0x97U, 0xCBU, 0x39U, 0x31U, 0xEDU, 0xA5U, 0x42U,
        0x83U, 0xC2U, 0xE4U, 0xFCU, 0xECU, 0x29U, 0xBCU, 0x5CU, 0x00U};
    static constexpr std::uint8_t kCp1251[] = {
        0x33U, 0xE4U, 0xE5U, 0x32U, 0x30U, 0xB0U, 0x02U, 0x21U, 0x43U, 0x1DU,
        0x03U, 0x03U, 0x03U, 0x05U, 0x5DU, 0x5DU, 0x3BU, 0x05U, 0xA8U, 0x80U,
        0x11U, 0x48U, 0x80U, 0x97U, 0xEBU, 0xFCU, 0x87U, 0x17U, 0x8FU, 0x9EU,
        0x7EU, 0x52U, 0xE4U, 0xE5U, 0x02U, 0x00U};
    static constexpr std::uint8_t kCp1250[] = {
        0x33U, 0xE4U, 0xE5U, 0x32U, 0x30U, 0xB0U, 0x02U, 0x21U, 0x43U, 0x1DU,
        0x03U, 0x03U, 0x03U, 0x05U, 0x5DU, 0x5DU, 0x3BU, 0x05U, 0xA8U, 0x80U,
        0x11U, 0x48U, 0x80U, 0x97U, 0x6BU, 0xF1U, 0xE7U, 0x94U, 0xF9U, 0xBCU,
        0x5CU, 0x00U};
    static constexpr std::uint8_t kLatin1[] = {
        0x33U, 0xE4U, 0xE5U, 0x32U, 0x30U, 0xB0U, 0x02U, 0x21U, 0x43U, 0x1DU,
        0x03U, 0x03U, 0x03U, 0x05U, 0x5DU, 0x5DU, 0x3BU, 0x05U, 0xA8U, 0x80U,
        0x11U, 0x48U, 0x80U, 0x97U, 0x2BU, 0x2FU, 0xF1U, 0x7DU, 0x59U, 0xAAU,
        0x42U, 0x72U, 0x62U, 0xDAU, 0x4BU, 0x5EU, 0x2EU, 0x00U};
    static constexpr std::uint8_t kUtf8Bom[] = {
        0x7BU, 0xBFU, 0x7BU, 0xBFU, 0x21U, 0x2FU, 0x97U, 0x81U, 0x81U, 0x15U,
        0x08U, 0x19U, 0xEAU, 0x18U, 0x18U, 0x18U, 0x28U, 0xE8U, 0xEAU, 0xDAU,
        0x29U, 0x40U, 0x05U, 0x8CU, 0x40U, 0x02U, 0xBCU, 0x5CU, 0xE7U, 0x26U,
        0x9FU, 0xDBU, 0x7AU, 0x6EU, 0xE7U, 0xB9U, 0x8DU, 0x0AU, 0x1FU, 0xE6U,
        0xCFU, 0x68U, 0xE0U, 0xE5U, 0x02U, 0x00U};

    const Case cases[] = {
        {"el.srt", kCp1253, sizeof(kCp1253), SubtitleEncoding::Auto, SubtitleEncoding::Windows1253,
         "1\n00:00:01,000 --> 00:00:02,000\n\xCE\x93\xCE\xB5\xCE\xB9\xCE\xB1 \xCF\x83\xCE\xBF\xCF\x85!\n"},
        {"en.srt", kCp1252, sizeof(kCp1252), SubtitleEncoding::Auto, SubtitleEncoding::Windows1252,
         "1\n00:00:01,000 --> 00:00:02,000\nCaf\xC3\xA9 \xE2\x82\xAC \xE2\x80\x9Cok\xE2\x80\x9D\n"},
        {"ru.srt", kCp1251, sizeof(kCp1251), SubtitleEncoding::Auto, SubtitleEncoding::Windows1251,
         "1\n00:00:01,000 --> 00:00:02,000\n\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82!\n"},
        {"pl.srt", kCp1250, sizeof(kCp1250), SubtitleEncoding::Auto, SubtitleEncoding::Windows1250,
         "1\n00:00:01,000 --> 00:00:02,000\n\xC5\x81\xC3\xB3\x64\xC5\xBA\n"},
        {"fr.srt", kLatin1, sizeof(kLatin1), SubtitleEncoding::Iso88591, SubtitleEncoding::Iso88591,
         "1\n00:00:01,000 --> 00:00:02,000\nna\xC3\xAFve caf\xC3\xA9\n"},
        {"utf8.srt", kUtf8Bom, sizeof(kUtf8Bom), SubtitleEncoding::Auto, SubtitleEncoding::Windows1252,
         "1\n00:00:01,000 --> 00:00:02,000\n\xCE\x93\xCE\xB5\xCE\xB9\xCE\xB1 \xF0\x9F\x98\x80\n"},
    };

    for (const Case& tc : cases) {
        const std::string zip{makeDeflateZip(tc.name, tc.deflated, tc.deflatedLen)};
        std::string extracted{};
        ASSERT_TRUE(SubtitleDownloader::extractSubtitlePayload(zip, extracted)) << tc.name;
        const EncodingConvertResult norm{
            normalizeSubtitleUtf8(extracted, tc.hint, tc.fallback)};
        ASSERT_TRUE(norm.ok) << tc.name;
        EXPECT_EQ(norm.text, tc.expectedText) << tc.name;
    }
}

} // namespace
} // namespace tfm::scraper
