/// @file SubtitleEncoding.cpp
/// @brief Pure C++17 subtitle encoding detection and CP1253/CP1252/Latin-1/UTF-16 to UTF-8.
#include "SubtitleEncoding.h"

#include <cstddef>
#include <cstdint>

#include <array>
#include <string>
#include <string_view>

#include "AsciiUtils.h"
#include "SubtitleDownloader.h"

namespace tfm::scraper {

namespace {

// Windows-1253 (Greek) mapping for bytes 0x80..0xFF. 0x0000 marks undefined slots.
constexpr std::array<std::uint16_t, 128U> kCp1253{{
    0x20ACU, 0x0000U, 0x201AU, 0x0192U, 0x201EU, 0x2026U, 0x2020U, 0x2021U,
    0x0000U, 0x2030U, 0x0000U, 0x2039U, 0x0000U, 0x0000U, 0x0000U, 0x0000U,
    0x0000U, 0x2018U, 0x2019U, 0x201CU, 0x201DU, 0x2022U, 0x2013U, 0x2014U,
    0x0000U, 0x2122U, 0x0000U, 0x203AU, 0x0000U, 0x0000U, 0x0000U, 0x0000U,
    0x00A0U, 0x0385U, 0x0386U, 0x00A3U, 0x00A4U, 0x00A5U, 0x00A6U, 0x00A7U,
    0x00A8U, 0x00A9U, 0x0000U, 0x00ABU, 0x00ACU, 0x00ADU, 0x00AEU, 0x2015U,
    0x00B0U, 0x00B1U, 0x00B2U, 0x00B3U, 0x0384U, 0x00B5U, 0x00B6U, 0x00B7U,
    0x0388U, 0x0389U, 0x038AU, 0x00BBU, 0x038CU, 0x00BDU, 0x038EU, 0x038FU,
    0x0390U, 0x0391U, 0x0392U, 0x0393U, 0x0394U, 0x0395U, 0x0396U, 0x0397U,
    0x0398U, 0x0399U, 0x039AU, 0x039BU, 0x039CU, 0x039DU, 0x039EU, 0x039FU,
    0x03A0U, 0x03A1U, 0x0000U, 0x03A3U, 0x03A4U, 0x03A5U, 0x03A6U, 0x03A7U,
    0x03A8U, 0x03A9U, 0x03AAU, 0x03ABU, 0x03ACU, 0x03ADU, 0x03AEU, 0x03AFU,
    0x03B0U, 0x03B1U, 0x03B2U, 0x03B3U, 0x03B4U, 0x03B5U, 0x03B6U, 0x03B7U,
    0x03B8U, 0x03B9U, 0x03BAU, 0x03BBU, 0x03BCU, 0x03BDU, 0x03BEU, 0x03BFU,
    0x03C0U, 0x03C1U, 0x03C2U, 0x03C3U, 0x03C4U, 0x03C5U, 0x03C6U, 0x03C7U,
    0x03C8U, 0x03C9U, 0x03CAU, 0x03CBU, 0x03CCU, 0x03CDU, 0x03CEU, 0x0000U
}};

// Windows-1252 (Western) mapping for bytes 0x80..0x9F. 0xA0..0xFF match Unicode directly.
constexpr std::array<std::uint16_t, 32U> kCp1252Extra{{
    0x20ACU, 0x0000U, 0x201AU, 0x0192U, 0x201EU, 0x2026U, 0x2020U, 0x2021U,
    0x02C6U, 0x2030U, 0x0160U, 0x2039U, 0x0152U, 0x0000U, 0x017DU, 0x0000U,
    0x0000U, 0x2018U, 0x2019U, 0x201CU, 0x201DU, 0x2022U, 0x2013U, 0x2014U,
    0x02DCU, 0x2122U, 0x0161U, 0x203AU, 0x0153U, 0x0000U, 0x017EU, 0x0178U
}};

[[nodiscard]] std::uint8_t u8Byte(char ch) noexcept {
    return static_cast<std::uint8_t>(static_cast<unsigned char>(ch));
}

void appendUtf8(std::string& out, std::uint32_t cp) {
    if (cp <= 0x7FU) {
        out.push_back(static_cast<char>(static_cast<unsigned char>(cp)));
    } else if (cp <= 0x7FFU) {
        out.push_back(static_cast<char>(static_cast<unsigned char>(0xC0U | (cp >> 6U))));
        out.push_back(static_cast<char>(static_cast<unsigned char>(0x80U | (cp & 0x3FU))));
    } else if (cp <= 0xFFFFU) {
        out.push_back(static_cast<char>(static_cast<unsigned char>(0xE0U | (cp >> 12U))));
        out.push_back(static_cast<char>(static_cast<unsigned char>(0x80U | ((cp >> 6U) & 0x3FU))));
        out.push_back(static_cast<char>(static_cast<unsigned char>(0x80U | (cp & 0x3FU))));
    } else {
        out.push_back(static_cast<char>(static_cast<unsigned char>(0xF0U | (cp >> 18U))));
        out.push_back(static_cast<char>(static_cast<unsigned char>(0x80U | ((cp >> 12U) & 0x3FU))));
        out.push_back(static_cast<char>(static_cast<unsigned char>(0x80U | ((cp >> 6U) & 0x3FU))));
        out.push_back(static_cast<char>(static_cast<unsigned char>(0x80U | (cp & 0x3FU))));
    }
}

[[nodiscard]] bool hasUtf8Bom(std::string_view b) noexcept {
    return b.size() >= 3U && u8Byte(b[0]) == 0xEFU && u8Byte(b[1]) == 0xBBU &&
           u8Byte(b[2]) == 0xBFU;
}

[[nodiscard]] bool hasUtf16LeBom(std::string_view b) noexcept {
    return b.size() >= 2U && u8Byte(b[0]) == 0xFFU && u8Byte(b[1]) == 0xFEU;
}

[[nodiscard]] bool hasUtf16BeBom(std::string_view b) noexcept {
    return b.size() >= 2U && u8Byte(b[0]) == 0xFEU && u8Byte(b[1]) == 0xFFU;
}

[[nodiscard]] bool decodeUtf16(std::string_view bytes,
                               bool bigEndian,
                               std::string& out,
                               bool& outChanged) {
    if ((bytes.size() % 2U) != 0U) {
        return false;
    }
    out.clear();
    out.reserve(bytes.size());
    outChanged = true;

    std::size_t i{0U};
    while (i + 1U < bytes.size()) {
        const std::uint16_t b0{u8Byte(bytes[i])};
        const std::uint16_t b1{u8Byte(bytes[i + 1U])};
        const std::uint16_t unit{
            bigEndian ? static_cast<std::uint16_t>((b0 << 8U) | b1)
                      : static_cast<std::uint16_t>((b1 << 8U) | b0)};
        i += 2U;

        std::uint32_t cp{unit};
        if (unit >= 0xD800U && unit <= 0xDBFFU) {
            if (i + 1U >= bytes.size()) {
                return false;
            }
            const std::uint16_t l0{u8Byte(bytes[i])};
            const std::uint16_t l1{u8Byte(bytes[i + 1U])};
            const std::uint16_t low{
                bigEndian ? static_cast<std::uint16_t>((l0 << 8U) | l1)
                          : static_cast<std::uint16_t>((l1 << 8U) | l0)};
            if (low < 0xDC00U || low > 0xDFFFU) {
                return false;
            }
            i += 2U;
            cp = 0x10000U + ((static_cast<std::uint32_t>(unit - 0xD800U) << 10U) |
                             static_cast<std::uint32_t>(low - 0xDC00U));
        } else if (unit >= 0xDC00U && unit <= 0xDFFFU) {
            return false;
        }

        if (cp == 0U) {
            return false;
        }
        if (cp == '\r') {
            out.push_back('\n');
            if (i + 1U < bytes.size()) {
                const std::uint16_t n0{u8Byte(bytes[i])};
                const std::uint16_t n1{u8Byte(bytes[i + 1U])};
                const std::uint16_t next{
                    bigEndian ? static_cast<std::uint16_t>((n0 << 8U) | n1)
                              : static_cast<std::uint16_t>((n1 << 8U) | n0)};
                if (next == '\n') {
                    i += 2U;
                }
            }
            continue;
        }
        appendUtf8(out, cp);
    }
    return !out.empty();
}

[[nodiscard]] bool decodeEightBit(std::string_view bytes,
                                  SubtitleEncoding enc,
                                  std::string& out,
                                  bool& outChanged) {
    out.clear();
    out.reserve(bytes.size() + (bytes.size() / 4U));
    outChanged = false;

    for (std::size_t i{0U}; i < bytes.size(); ++i) {
        const std::uint8_t b{u8Byte(bytes[i])};
        if (b == 0U) {
            return false;
        }
        if (b == '\r') {
            out.push_back('\n');
            outChanged = true;
            if ((i + 1U) < bytes.size() && u8Byte(bytes[i + 1U]) == '\n') {
                ++i;
            }
            continue;
        }
        if (b < 0x80U) {
            out.push_back(static_cast<char>(static_cast<unsigned char>(b)));
            continue;
        }

        outChanged = true;
        std::uint32_t cp{b};
        if (enc == SubtitleEncoding::Windows1253) {
            const std::uint16_t mapped{kCp1253[b - 0x80U]};
            cp = (mapped == 0U) ? 0xFFFDU : static_cast<std::uint32_t>(mapped);
        } else if (enc == SubtitleEncoding::Windows1252 && b < 0xA0U) {
            const std::uint16_t mapped{kCp1252Extra[b - 0x80U]};
            cp = (mapped == 0U) ? 0xFFFDU : static_cast<std::uint32_t>(mapped);
        }
        appendUtf8(out, cp);
    }
    return true;
}

[[nodiscard]] bool normalizeUtf8Pass(std::string_view bytes,
                                     bool hadBom,
                                     std::string& out,
                                     bool& outChanged) {
    out.clear();
    out.reserve(bytes.size());
    outChanged = hadBom;

    for (std::size_t i{0U}; i < bytes.size(); ++i) {
        const std::uint8_t b{u8Byte(bytes[i])};
        if (b == 0U) {
            return false;
        }
        if (b == '\r') {
            out.push_back('\n');
            outChanged = true;
            if ((i + 1U) < bytes.size() && u8Byte(bytes[i + 1U]) == '\n') {
                ++i;
            }
            continue;
        }
        out.push_back(bytes[i]);
    }
    return true;
}

} // namespace

bool isValidUtf8(std::string_view bytes) noexcept {
    std::size_t i{0U};
    while (i < bytes.size()) {
        const std::uint8_t b0{u8Byte(bytes[i])};
        if (b0 <= 0x7FU) {
            ++i;
            continue;
        }
        if (b0 >= 0xC2U && b0 <= 0xDFU) {
            if ((i + 1U) >= bytes.size()) {
                return false;
            }
            const std::uint8_t b1{u8Byte(bytes[i + 1U])};
            if ((b1 & 0xC0U) != 0x80U) {
                return false;
            }
            i += 2U;
            continue;
        }
        if (b0 >= 0xE0U && b0 <= 0xEFU) {
            if ((i + 2U) >= bytes.size()) {
                return false;
            }
            const std::uint8_t b1{u8Byte(bytes[i + 1U])};
            const std::uint8_t b2{u8Byte(bytes[i + 2U])};
            if ((b1 & 0xC0U) != 0x80U || (b2 & 0xC0U) != 0x80U) {
                return false;
            }
            if (b0 == 0xE0U && b1 < 0xA0U) {
                return false; // Overlong 3-byte encoding.
            }
            if (b0 == 0xEDU && b1 >= 0xA0U) {
                return false; // UTF-16 surrogate range U+D800..U+DFFF.
            }
            i += 3U;
            continue;
        }
        if (b0 >= 0xF0U && b0 <= 0xF4U) {
            if ((i + 3U) >= bytes.size()) {
                return false;
            }
            const std::uint8_t b1{u8Byte(bytes[i + 1U])};
            const std::uint8_t b2{u8Byte(bytes[i + 2U])};
            const std::uint8_t b3{u8Byte(bytes[i + 3U])};
            if ((b1 & 0xC0U) != 0x80U || (b2 & 0xC0U) != 0x80U || (b3 & 0xC0U) != 0x80U) {
                return false;
            }
            if (b0 == 0xF0U && b1 < 0x90U) {
                return false; // Overlong 4-byte encoding.
            }
            if (b0 == 0xF4U && b1 > 0x8FU) {
                return false; // Exceeds U+10FFFF.
            }
            i += 4U;
            continue;
        }
        return false;
    }
    return true;
}

SubtitleEncoding defaultFallbackForLang(LanguageCode lang) noexcept {
    const std::string_view code{lang.view()};
    if (tfm::file::equalsIgnoreCase(code, "el") ||
        tfm::file::equalsIgnoreCase(code, "ell") ||
        tfm::file::equalsIgnoreCase(code, "gre")) {
        return SubtitleEncoding::Windows1253;
    }
    return SubtitleEncoding::Windows1252;
}

SubtitleEncoding detectSubtitleEncoding(std::string_view bytes,
                                        SubtitleEncoding fallback) noexcept {
    if (hasUtf8Bom(bytes)) {
        return SubtitleEncoding::Utf8;
    }
    if (hasUtf16LeBom(bytes)) {
        return SubtitleEncoding::Utf16Le;
    }
    if (hasUtf16BeBom(bytes)) {
        return SubtitleEncoding::Utf16Be;
    }
    if (isValidUtf8(bytes)) {
        return SubtitleEncoding::Utf8;
    }
    if (fallback == SubtitleEncoding::Auto) {
        return SubtitleEncoding::Windows1252;
    }
    return fallback;
}

EncodingConvertResult normalizeSubtitleUtf8(std::string_view rawBytes,
                                            SubtitleEncoding hint,
                                            SubtitleEncoding fallback) {
    EncodingConvertResult res{};
    if (rawBytes.empty() || rawBytes.size() > SubtitleDownloader::kMaxPayloadBytes) {
        return res;
    }

    const SubtitleEncoding enc{
        (hint == SubtitleEncoding::Auto) ? detectSubtitleEncoding(rawBytes, fallback) : hint};
    res.detected = enc;

    if (enc == SubtitleEncoding::Utf8) {
        const bool hadBom{hasUtf8Bom(rawBytes)};
        const std::string_view body{hadBom ? rawBytes.substr(3U) : rawBytes};
        if (body.empty() || !isValidUtf8(body)) {
            return res;
        }
        res.ok = normalizeUtf8Pass(body, hadBom, res.text, res.converted);
        return res;
    }

    if (enc == SubtitleEncoding::Utf16Le) {
        const std::string_view body{hasUtf16LeBom(rawBytes) ? rawBytes.substr(2U) : rawBytes};
        res.ok = decodeUtf16(body, false, res.text, res.converted);
        return res;
    }

    if (enc == SubtitleEncoding::Utf16Be) {
        const std::string_view body{hasUtf16BeBom(rawBytes) ? rawBytes.substr(2U) : rawBytes};
        res.ok = decodeUtf16(body, true, res.text, res.converted);
        return res;
    }

    res.ok = decodeEightBit(rawBytes, enc, res.text, res.converted);
    return res;
}

} // namespace tfm::scraper
