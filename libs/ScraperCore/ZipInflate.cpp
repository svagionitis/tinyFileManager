/// @file ZipInflate.cpp
/// @brief Bounded, dependency-free RFC 1951 DEFLATE decoder (BTYPE 00, 01, 10).
#include "ZipInflate.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <array>
#include <vector>

namespace tfm::scraper {

namespace {

constexpr std::size_t kMaxCodeBits{15U};
constexpr std::size_t kMaxLitLenSyms{288U};
constexpr std::size_t kMaxDistSyms{32U};
constexpr std::size_t kMaxCodeLenSyms{19U};

constexpr std::array<std::uint16_t, 29U> kLenBase{{
    3U, 4U, 5U, 6U, 7U, 8U, 9U, 10U, 11U, 13U, 15U, 17U, 19U, 23U, 27U, 31U,
    35U, 43U, 51U, 59U, 67U, 83U, 99U, 115U, 131U, 163U, 195U, 227U, 258U}};

constexpr std::array<std::uint8_t, 29U> kLenExtra{{
    0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 1U, 1U, 1U, 1U, 2U, 2U, 2U, 2U,
    3U, 3U, 3U, 3U, 4U, 4U, 4U, 4U, 5U, 5U, 5U, 5U, 0U}};

constexpr std::array<std::uint16_t, 30U> kDistBase{{
    1U, 2U, 3U, 4U, 5U, 7U, 9U, 13U, 17U, 25U, 33U, 49U, 65U, 97U, 129U, 193U,
    257U, 385U, 513U, 769U, 1025U, 1537U, 2049U, 3073U, 4097U, 6145U, 8193U,
    12289U, 16385U, 24577U}};

constexpr std::array<std::uint8_t, 30U> kDistExtra{{
    0U, 0U, 0U, 0U, 1U, 1U, 2U, 2U, 3U, 3U, 4U, 4U, 5U, 5U, 6U, 6U,
    7U, 7U, 8U, 8U, 9U, 9U, 10U, 10U, 11U, 11U, 12U, 12U, 13U, 13U}};

constexpr std::array<std::size_t, kMaxCodeLenSyms> kCodeLenOrder{{
    16U, 17U, 18U, 0U, 8U, 7U, 9U, 6U, 10U, 5U, 11U, 4U, 12U, 3U, 13U, 2U, 14U, 1U, 15U}};

struct BitReader final {
    const std::uint8_t* data{nullptr};
    std::size_t len{0U};
    std::size_t bytePos{0U};
    std::uint64_t bitBuf{0U};
    std::uint32_t bitCount{0U};

    void ensureBits(std::uint32_t n) noexcept {
        while (bitCount < n && bytePos < len) {
            bitBuf |= static_cast<std::uint64_t>(data[bytePos]) << bitCount;
            ++bytePos;
            bitCount += 8U;
        }
    }

    [[nodiscard]] bool readBits(std::uint32_t n, std::uint32_t& out) noexcept {
        if (n == 0U) {
            out = 0U;
            return true;
        }
        ensureBits(n);
        if (bitCount < n) {
            return false;
        }
        const std::uint64_t mask{(1ULL << n) - 1ULL};
        out = static_cast<std::uint32_t>(bitBuf & mask);
        bitBuf >>= n;
        bitCount -= n;
        return true;
    }

    void alignToByte() noexcept {
        const std::uint32_t drop{bitCount & 7U};
        if (drop > 0U) {
            bitBuf >>= drop;
            bitCount -= drop;
        }
    }

    [[nodiscard]] bool readAlignedByte(std::uint8_t& out) noexcept {
        alignToByte();
        std::uint32_t v{0U};
        if (!readBits(8U, v)) {
            return false;
        }
        out = static_cast<std::uint8_t>(v);
        return true;
    }
};

struct HuffmanTable final {
    std::array<std::int32_t, kMaxCodeBits + 1U> count{};
    std::vector<std::uint16_t> symbols{};

    [[nodiscard]] bool build(const std::uint8_t* lengths, std::size_t numSyms) {
        count.fill(0);
        for (std::size_t i{0U}; i < numSyms; ++i) {
            if (lengths[i] > kMaxCodeBits) {
                return false;
            }
            ++count[lengths[i]];
        }
        if (count[0] == static_cast<std::int32_t>(numSyms)) {
            symbols.clear();
            return true;
        }

        // Check for oversubscribed Huffman tree.
        std::int32_t left{1};
        for (std::size_t bits{1U}; bits <= kMaxCodeBits; ++bits) {
            left <<= 1;
            left -= count[bits];
            if (left < 0) {
                return false;
            }
        }

        std::array<std::int32_t, kMaxCodeBits + 1U> offs{};
        for (std::size_t bits{1U}; bits < kMaxCodeBits; ++bits) {
            offs[bits + 1U] = offs[bits] + count[bits];
        }

        symbols.assign(numSyms, 0U);
        for (std::size_t sym{0U}; sym < numSyms; ++sym) {
            const std::uint8_t len{lengths[sym]};
            if (len != 0U) {
                symbols[static_cast<std::size_t>(offs[len])] = static_cast<std::uint16_t>(sym);
                ++offs[len];
            }
        }
        return true;
    }

    [[nodiscard]] InflateError decode(BitReader& br, std::uint16_t& outSym) const noexcept {
        std::int32_t code{0};
        std::int32_t first{0};
        std::int32_t index{0};
        for (std::size_t len{1U}; len <= kMaxCodeBits; ++len) {
            std::uint32_t bit{0U};
            if (!br.readBits(1U, bit)) {
                return InflateError::TruncatedInput;
            }
            code |= static_cast<std::int32_t>(bit);
            const std::int32_t cnt{count[len]};
            if ((code - cnt) < first) {
                const std::size_t pos{static_cast<std::size_t>(index + (code - first))};
                if (pos >= symbols.size()) {
                    return InflateError::InvalidStream;
                }
                outSym = symbols[pos];
                return InflateError::Ok;
            }
            index += cnt;
            first += cnt;
            first <<= 1;
            code <<= 1;
        }
        return InflateError::InvalidStream;
    }
};

[[nodiscard]] InflateError inflateStored(BitReader& br,
                                         std::size_t maxOutBytes,
                                         std::vector<std::uint8_t>& out) {
    std::uint8_t b0{0U};
    std::uint8_t b1{0U};
    std::uint8_t b2{0U};
    std::uint8_t b3{0U};
    if (!br.readAlignedByte(b0) || !br.readAlignedByte(b1) ||
        !br.readAlignedByte(b2) || !br.readAlignedByte(b3)) {
        return InflateError::TruncatedInput;
    }
    const std::uint16_t len{static_cast<std::uint16_t>(b0 | (static_cast<std::uint16_t>(b1) << 8U))};
    const std::uint16_t nlen{static_cast<std::uint16_t>(b2 | (static_cast<std::uint16_t>(b3) << 8U))};
    if (len != static_cast<std::uint16_t>(~nlen)) {
        return InflateError::InvalidStream;
    }
    if (len > maxOutBytes || out.size() > (maxOutBytes - len)) {
        return InflateError::OutputTooLarge;
    }
    for (std::uint16_t i{0U}; i < len; ++i) {
        std::uint8_t val{0U};
        if (!br.readAlignedByte(val)) {
            return InflateError::TruncatedInput;
        }
        out.push_back(val);
    }
    return InflateError::Ok;
}

[[nodiscard]] InflateError buildFixedTables(HuffmanTable& litLen, HuffmanTable& dist) {
    std::array<std::uint8_t, kMaxLitLenSyms> llLens{};
    for (std::size_t i{0U}; i <= 143U; ++i) {
        llLens[i] = 8U;
    }
    for (std::size_t i{144U}; i <= 255U; ++i) {
        llLens[i] = 9U;
    }
    for (std::size_t i{256U}; i <= 279U; ++i) {
        llLens[i] = 7U;
    }
    for (std::size_t i{280U}; i <= 287U; ++i) {
        llLens[i] = 8U;
    }
    std::array<std::uint8_t, kMaxDistSyms> dLens{};
    dLens.fill(5U);
    if (!litLen.build(llLens.data(), llLens.size()) || !dist.build(dLens.data(), dLens.size())) {
        return InflateError::InvalidStream;
    }
    return InflateError::Ok;
}

[[nodiscard]] InflateError buildDynamicTables(BitReader& br,
                                              HuffmanTable& litLen,
                                              HuffmanTable& dist) {
    std::uint32_t hlitRaw{0U};
    std::uint32_t hdistRaw{0U};
    std::uint32_t hclenRaw{0U};
    if (!br.readBits(5U, hlitRaw) || !br.readBits(5U, hdistRaw) || !br.readBits(4U, hclenRaw)) {
        return InflateError::TruncatedInput;
    }
    const std::size_t nlen{static_cast<std::size_t>(hlitRaw) + 257U};
    const std::size_t ndist{static_cast<std::size_t>(hdistRaw) + 1U};
    const std::size_t ncode{static_cast<std::size_t>(hclenRaw) + 4U};
    if (nlen > 286U || ndist > 30U || ncode > kMaxCodeLenSyms) {
        return InflateError::InvalidStream;
    }

    std::array<std::uint8_t, kMaxCodeLenSyms> clLens{};
    for (std::size_t i{0U}; i < ncode; ++i) {
        std::uint32_t v{0U};
        if (!br.readBits(3U, v)) {
            return InflateError::TruncatedInput;
        }
        clLens[kCodeLenOrder[i]] = static_cast<std::uint8_t>(v);
    }
    HuffmanTable clTable{};
    if (!clTable.build(clLens.data(), clLens.size())) {
        return InflateError::InvalidStream;
    }

    std::array<std::uint8_t, kMaxLitLenSyms + kMaxDistSyms> allLens{};
    const std::size_t total{nlen + ndist};
    std::size_t idx{0U};
    while (idx < total) {
        std::uint16_t sym{0U};
        const InflateError err{clTable.decode(br, sym)};
        if (err != InflateError::Ok) {
            return err;
        }
        if (sym < 16U) {
            allLens[idx] = static_cast<std::uint8_t>(sym);
            ++idx;
            continue;
        }
        std::uint8_t repeatVal{0U};
        std::uint32_t extraBits{0U};
        std::size_t repeatCount{0U};
        if (sym == 16U) {
            if (idx == 0U) {
                return InflateError::InvalidStream;
            }
            repeatVal = allLens[idx - 1U];
            extraBits = 2U;
            repeatCount = 3U;
        } else if (sym == 17U) {
            repeatVal = 0U;
            extraBits = 3U;
            repeatCount = 3U;
        } else if (sym == 18U) {
            repeatVal = 0U;
            extraBits = 7U;
            repeatCount = 11U;
        } else {
            return InflateError::InvalidStream;
        }
        std::uint32_t extra{0U};
        if (!br.readBits(extraBits, extra)) {
            return InflateError::TruncatedInput;
        }
        repeatCount += static_cast<std::size_t>(extra);
        if ((idx + repeatCount) > total) {
            return InflateError::InvalidStream;
        }
        for (std::size_t r{0U}; r < repeatCount; ++r) {
            allLens[idx] = repeatVal;
            ++idx;
        }
    }

    if (!litLen.build(allLens.data(), nlen) || !dist.build(allLens.data() + nlen, ndist)) {
        return InflateError::InvalidStream;
    }
    return InflateError::Ok;
}

[[nodiscard]] InflateError inflateCodes(BitReader& br,
                                        const HuffmanTable& litLen,
                                        const HuffmanTable& dist,
                                        std::size_t maxOutBytes,
                                        std::vector<std::uint8_t>& out) {
    for (;;) {
        std::uint16_t sym{0U};
        const InflateError decErr{litLen.decode(br, sym)};
        if (decErr != InflateError::Ok) {
            return decErr;
        }
        if (sym < 256U) {
            if (out.size() >= maxOutBytes) {
                return InflateError::OutputTooLarge;
            }
            out.push_back(static_cast<std::uint8_t>(sym));
            continue;
        }
        if (sym == 256U) {
            return InflateError::Ok;
        }
        const std::size_t lenIdx{static_cast<std::size_t>(sym - 257U)};
        if (lenIdx >= kLenBase.size()) {
            return InflateError::InvalidStream;
        }
        std::uint32_t lenExtra{0U};
        if (!br.readBits(kLenExtra[lenIdx], lenExtra)) {
            return InflateError::TruncatedInput;
        }
        const std::size_t copyLen{static_cast<std::size_t>(kLenBase[lenIdx] + lenExtra)};

        std::uint16_t distSym{0U};
        const InflateError distErr{dist.decode(br, distSym)};
        if (distErr != InflateError::Ok) {
            return distErr;
        }
        if (distSym >= kDistBase.size()) {
            return InflateError::InvalidStream;
        }
        std::uint32_t distExtra{0U};
        if (!br.readBits(kDistExtra[distSym], distExtra)) {
            return InflateError::TruncatedInput;
        }
        const std::size_t copyDist{static_cast<std::size_t>(kDistBase[distSym] + distExtra)};
        if (copyDist == 0U || copyDist > out.size()) {
            return InflateError::InvalidStream;
        }
        if (copyLen > maxOutBytes || out.size() > (maxOutBytes - copyLen)) {
            return InflateError::OutputTooLarge;
        }
        for (std::size_t i{0U}; i < copyLen; ++i) {
            const std::uint8_t b{out[out.size() - copyDist]};
            out.push_back(b);
        }
    }
}

} // namespace

InflateError inflateDeflate(const std::uint8_t* src,
                            std::size_t srcLen,
                            std::size_t maxOutBytes,
                            std::vector<std::uint8_t>& out) {
    out.clear();
    if (srcLen == 0U || src == nullptr) {
        return InflateError::TruncatedInput;
    }

    BitReader br{};
    br.data = src;
    br.len = srcLen;
    out.reserve(std::min(maxOutBytes, srcLen * 4U));

    std::uint32_t bfinal{0U};
    do {
        std::uint32_t btype{0U};
        if (!br.readBits(1U, bfinal) || !br.readBits(2U, btype)) {
            out.clear();
            return InflateError::TruncatedInput;
        }
        InflateError err{InflateError::InvalidStream};
        if (btype == 0U) {
            err = inflateStored(br, maxOutBytes, out);
        } else if (btype == 1U) {
            HuffmanTable litLen{};
            HuffmanTable dist{};
            err = buildFixedTables(litLen, dist);
            if (err == InflateError::Ok) {
                err = inflateCodes(br, litLen, dist, maxOutBytes, out);
            }
        } else if (btype == 2U) {
            HuffmanTable litLen{};
            HuffmanTable dist{};
            err = buildDynamicTables(br, litLen, dist);
            if (err == InflateError::Ok) {
                err = inflateCodes(br, litLen, dist, maxOutBytes, out);
            }
        } else {
            err = InflateError::InvalidStream;
        }
        if (err != InflateError::Ok) {
            out.clear();
            return err;
        }
    } while (bfinal == 0U);

    return InflateError::Ok;
}

} // namespace tfm::scraper
