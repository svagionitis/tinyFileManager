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

#if defined(TFM_HAS_UCHARDET)
#include <uchardet.h>
#endif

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

// Windows-1251 (Cyrillic) mapping for bytes 0x80..0xFF. 0x0000 marks undefined slots.
constexpr std::array<std::uint16_t, 128U> kCp1251{{
    0x0402U, 0x0403U, 0x201AU, 0x0453U, 0x201EU, 0x2026U, 0x2020U, 0x2021U,
    0x20ACU, 0x2030U, 0x0409U, 0x2039U, 0x040AU, 0x040CU, 0x040BU, 0x040FU,
    0x0452U, 0x2018U, 0x2019U, 0x201CU, 0x201DU, 0x2022U, 0x2013U, 0x2014U,
    0x0000U, 0x2122U, 0x0459U, 0x203AU, 0x045AU, 0x045CU, 0x045BU, 0x045FU,
    0x00A0U, 0x040EU, 0x045EU, 0x0408U, 0x00A4U, 0x0490U, 0x00A6U, 0x00A7U,
    0x0401U, 0x00A9U, 0x0404U, 0x00ABU, 0x00ACU, 0x00ADU, 0x00AEU, 0x0407U,
    0x00B0U, 0x00B1U, 0x0406U, 0x0456U, 0x0491U, 0x00B5U, 0x00B6U, 0x00B7U,
    0x0451U, 0x2116U, 0x0454U, 0x00BBU, 0x0458U, 0x0405U, 0x0455U, 0x0457U,
    0x0410U, 0x0411U, 0x0412U, 0x0413U, 0x0414U, 0x0415U, 0x0416U, 0x0417U,
    0x0418U, 0x0419U, 0x041AU, 0x041BU, 0x041CU, 0x041DU, 0x041EU, 0x041FU,
    0x0420U, 0x0421U, 0x0422U, 0x0423U, 0x0424U, 0x0425U, 0x0426U, 0x0427U,
    0x0428U, 0x0429U, 0x042AU, 0x042BU, 0x042CU, 0x042DU, 0x042EU, 0x042FU,
    0x0430U, 0x0431U, 0x0432U, 0x0433U, 0x0434U, 0x0435U, 0x0436U, 0x0437U,
    0x0438U, 0x0439U, 0x043AU, 0x043BU, 0x043CU, 0x043DU, 0x043EU, 0x043FU,
    0x0440U, 0x0441U, 0x0442U, 0x0443U, 0x0444U, 0x0445U, 0x0446U, 0x0447U,
    0x0448U, 0x0449U, 0x044AU, 0x044BU, 0x044CU, 0x044DU, 0x044EU, 0x044FU
}};

// Windows-1250 (Central European) mapping for bytes 0x80..0xFF. 0x0000 marks undefined slots.
constexpr std::array<std::uint16_t, 128U> kCp1250{{
    0x20ACU, 0x0000U, 0x201AU, 0x0000U, 0x201EU, 0x2026U, 0x2020U, 0x2021U,
    0x0000U, 0x2030U, 0x0160U, 0x2039U, 0x015AU, 0x0164U, 0x017DU, 0x0179U,
    0x0000U, 0x2018U, 0x2019U, 0x201CU, 0x201DU, 0x2022U, 0x2013U, 0x2014U,
    0x0000U, 0x2122U, 0x0161U, 0x203AU, 0x015BU, 0x0165U, 0x017EU, 0x017AU,
    0x00A0U, 0x02C7U, 0x02D8U, 0x0141U, 0x00A4U, 0x0104U, 0x00A6U, 0x00A7U,
    0x00A8U, 0x00A9U, 0x015EU, 0x00ABU, 0x00ACU, 0x00ADU, 0x00AEU, 0x017BU,
    0x00B0U, 0x00B1U, 0x02DBU, 0x0142U, 0x00B4U, 0x00B5U, 0x00B6U, 0x00B7U,
    0x00B8U, 0x0105U, 0x015FU, 0x00BBU, 0x013DU, 0x02DDU, 0x013EU, 0x017CU,
    0x0154U, 0x00C1U, 0x00C2U, 0x0102U, 0x00C4U, 0x0139U, 0x0106U, 0x00C7U,
    0x010CU, 0x00C9U, 0x0118U, 0x00CBU, 0x011AU, 0x00CDU, 0x00CEU, 0x010EU,
    0x0110U, 0x0143U, 0x0147U, 0x00D3U, 0x00D4U, 0x0150U, 0x00D6U, 0x00D7U,
    0x0158U, 0x016EU, 0x00DAU, 0x0170U, 0x00DCU, 0x00DDU, 0x0162U, 0x00DFU,
    0x0155U, 0x00E1U, 0x00E2U, 0x0103U, 0x00E4U, 0x013AU, 0x0107U, 0x00E7U,
    0x010DU, 0x00E9U, 0x0119U, 0x00EBU, 0x011BU, 0x00EDU, 0x00EEU, 0x010FU,
    0x0111U, 0x0144U, 0x0148U, 0x00F3U, 0x00F4U, 0x0151U, 0x00F6U, 0x00F7U,
    0x0159U, 0x016FU, 0x00FAU, 0x0171U, 0x00FCU, 0x00FDU, 0x0163U, 0x02D9U
}};

// Windows-1256 (Arabic) mapping for bytes 0x80..0xFF. 0x0000 marks undefined slots.
constexpr std::array<std::uint16_t, 128U> kCp1256{{
    0x20ACU, 0x067EU, 0x201AU, 0x0192U, 0x201EU, 0x2026U, 0x2020U, 0x2021U,
    0x02C6U, 0x2030U, 0x0679U, 0x2039U, 0x0152U, 0x0686U, 0x0698U, 0x0688U,
    0x06AFU, 0x2018U, 0x2019U, 0x201CU, 0x201DU, 0x2022U, 0x2013U, 0x2014U,
    0x06A9U, 0x2122U, 0x0691U, 0x203AU, 0x0153U, 0x200CU, 0x200DU, 0x06BAU,
    0x00A0U, 0x060CU, 0x00A2U, 0x00A3U, 0x00A4U, 0x00A5U, 0x00A6U, 0x00A7U,
    0x00A8U, 0x00A9U, 0x06BEU, 0x00ABU, 0x00ACU, 0x00ADU, 0x00AEU, 0x00AFU,
    0x00B0U, 0x00B1U, 0x00B2U, 0x00B3U, 0x00B4U, 0x00B5U, 0x00B6U, 0x00B7U,
    0x00B8U, 0x00B9U, 0x061BU, 0x00BBU, 0x00BCU, 0x00BDU, 0x00BEU, 0x061FU,
    0x06C1U, 0x0621U, 0x0622U, 0x0623U, 0x0624U, 0x0625U, 0x0626U, 0x0627U,
    0x0628U, 0x0629U, 0x062AU, 0x062BU, 0x062CU, 0x062DU, 0x062EU, 0x062FU,
    0x0630U, 0x0631U, 0x0632U, 0x0633U, 0x0634U, 0x0635U, 0x0636U, 0x00D7U,
    0x0637U, 0x0638U, 0x0639U, 0x063AU, 0x0640U, 0x0641U, 0x0642U, 0x0643U,
    0x00E0U, 0x0644U, 0x00E2U, 0x0645U, 0x0646U, 0x0647U, 0x0648U, 0x00E7U,
    0x00E8U, 0x00E9U, 0x00EAU, 0x00EBU, 0x0649U, 0x064AU, 0x00EEU, 0x00EFU,
    0x064BU, 0x064CU, 0x064DU, 0x064EU, 0x00F4U, 0x064FU, 0x0650U, 0x00F7U,
    0x0651U, 0x00F9U, 0x0652U, 0x00FBU, 0x00FCU, 0x200EU, 0x200FU, 0x06D2U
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
        } else if (enc == SubtitleEncoding::Windows1251) {
            const std::uint16_t mapped{kCp1251[b - 0x80U]};
            cp = (mapped == 0U) ? 0xFFFDU : static_cast<std::uint32_t>(mapped);
        } else if (enc == SubtitleEncoding::Windows1250) {
            const std::uint16_t mapped{kCp1250[b - 0x80U]};
            cp = (mapped == 0U) ? 0xFFFDU : static_cast<std::uint32_t>(mapped);
        } else if (enc == SubtitleEncoding::Windows1256) {
            const std::uint16_t mapped{kCp1256[b - 0x80U]};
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
    if (tfm::file::equalsIgnoreCase(code, "ru") ||
        tfm::file::equalsIgnoreCase(code, "rus") ||
        tfm::file::equalsIgnoreCase(code, "uk") ||
        tfm::file::equalsIgnoreCase(code, "ukr") ||
        tfm::file::equalsIgnoreCase(code, "bg") ||
        tfm::file::equalsIgnoreCase(code, "bul") ||
        tfm::file::equalsIgnoreCase(code, "be") ||
        tfm::file::equalsIgnoreCase(code, "bel") ||
        tfm::file::equalsIgnoreCase(code, "mk") ||
        tfm::file::equalsIgnoreCase(code, "mkd") ||
        tfm::file::equalsIgnoreCase(code, "sr") ||
        tfm::file::equalsIgnoreCase(code, "srp")) {
        return SubtitleEncoding::Windows1251;
    }
    if (tfm::file::equalsIgnoreCase(code, "pl") ||
        tfm::file::equalsIgnoreCase(code, "pol") ||
        tfm::file::equalsIgnoreCase(code, "cs") ||
        tfm::file::equalsIgnoreCase(code, "ces") ||
        tfm::file::equalsIgnoreCase(code, "cze") ||
        tfm::file::equalsIgnoreCase(code, "sk") ||
        tfm::file::equalsIgnoreCase(code, "slk") ||
        tfm::file::equalsIgnoreCase(code, "slo") ||
        tfm::file::equalsIgnoreCase(code, "hu") ||
        tfm::file::equalsIgnoreCase(code, "hun") ||
        tfm::file::equalsIgnoreCase(code, "ro") ||
        tfm::file::equalsIgnoreCase(code, "ron") ||
        tfm::file::equalsIgnoreCase(code, "rum") ||
        tfm::file::equalsIgnoreCase(code, "hr") ||
        tfm::file::equalsIgnoreCase(code, "hrv") ||
        tfm::file::equalsIgnoreCase(code, "sl") ||
        tfm::file::equalsIgnoreCase(code, "slv")) {
        return SubtitleEncoding::Windows1250;
    }
    if (tfm::file::equalsIgnoreCase(code, "ar") ||
        tfm::file::equalsIgnoreCase(code, "ara")) {
        return SubtitleEncoding::Windows1256;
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

SubtitleEncoding detectEncodingSample(std::string_view bytes,
                                      SubtitleEncoding fallback,
                                      float* outConfidence) noexcept {
    if (outConfidence != nullptr) {
        *outConfidence = 0.0F;
    }
    const SubtitleEncoding safeFb{
        (fallback == SubtitleEncoding::Auto) ? SubtitleEncoding::Windows1252 : fallback};
    if (hasUtf8Bom(bytes)) {
        if (outConfidence != nullptr) {
            *outConfidence = 1.0F;
        }
        return SubtitleEncoding::Utf8;
    }
    if (hasUtf16LeBom(bytes)) {
        if (outConfidence != nullptr) {
            *outConfidence = 1.0F;
        }
        return SubtitleEncoding::Utf16Le;
    }
    if (hasUtf16BeBom(bytes)) {
        if (outConfidence != nullptr) {
            *outConfidence = 1.0F;
        }
        return SubtitleEncoding::Utf16Be;
    }
    if (isValidUtf8(bytes)) {
        if (outConfidence != nullptr) {
            *outConfidence = 1.0F;
        }
        return SubtitleEncoding::Utf8;
    }

#if defined(TFM_HAS_UCHARDET)
    if (uchardet_t ud{::uchardet_new()}) {
        const std::size_t maxLen{(bytes.size() < 65536U) ? bytes.size() : 65536U};
        if (::uchardet_handle_data(ud, bytes.data(), maxLen) == 0) {
            ::uchardet_data_end(ud);
            const char* cs{::uchardet_get_charset(ud)};
            if (cs != nullptr) {
                const std::string_view name{cs};
                SubtitleEncoding mapped{SubtitleEncoding::Auto};
                if (tfm::file::equalsIgnoreCase(name, "WINDOWS-1253")) {
                    mapped = SubtitleEncoding::Windows1253;
                } else if (tfm::file::equalsIgnoreCase(name, "WINDOWS-1251")) {
                    mapped = SubtitleEncoding::Windows1251;
                } else if (tfm::file::equalsIgnoreCase(name, "WINDOWS-1250")) {
                    mapped = SubtitleEncoding::Windows1250;
                } else if (tfm::file::equalsIgnoreCase(name, "WINDOWS-1256")) {
                    mapped = SubtitleEncoding::Windows1256;
                } else if (tfm::file::equalsIgnoreCase(name, "WINDOWS-1252")) {
                    mapped = SubtitleEncoding::Windows1252;
                } else if (tfm::file::equalsIgnoreCase(name, "ISO-8859-1")) {
                    mapped = SubtitleEncoding::Iso88591;
                }
                if (mapped != SubtitleEncoding::Auto) {
                    ::uchardet_delete(ud);
                    if (outConfidence != nullptr) {
                        *outConfidence = 0.85F;
                    }
                    return mapped;
                }
            }
        }
        ::uchardet_delete(ud);
    }
#endif

    constexpr std::size_t kMaxSample{64U * 1024U};
    const std::size_t limit{(bytes.size() < kMaxSample) ? bytes.size() : kMaxSample};
    std::uint32_t highCount{0U};
    std::int32_t s1253{0};
    std::int32_t s1251{0};
    std::int32_t s1256{0};
    std::int32_t s1250{0};
    std::int32_t s1252{0};

    for (std::size_t i{0U}; i < limit; ++i) {
        const std::uint8_t b{u8Byte(bytes[i])};
        if (b < 0x80U) {
            continue;
        }
        ++highCount;
        // Penalize undefined slots in each legacy codepage.
        if (kCp1253[b - 0x80U] == 0U) {
            s1253 -= 6;
        }
        if (kCp1251[b - 0x80U] == 0U) {
            s1251 -= 6;
        }
        if (kCp1250[b - 0x80U] == 0U) {
            s1250 -= 6;
        }
        if (b < 0xA0U && kCp1252Extra[b - 0x80U] == 0U) {
            s1252 -= 6;
        }

        // Greek lowercase alpha..omega (0xE1..0xF9) and accented (0xDC..0xFE).
        if ((b >= 0xDCU && b <= 0xF9U) || b == 0xFEU) {
            s1253 += 2;
        }
        if (b == 0xE1U || b == 0xE5U || b == 0xEFU || b == 0xF4U || b == 0xF3U || b == 0xF1U) {
            s1253 += 1;
        }
        // Cyrillic lowercase a..ya (0xE0..0xFF) + high-frequency letters.
        if (b >= 0xE0U) {
            s1251 += 2;
        }
        if (b == 0xE0U || b == 0xE5U || b == 0xE8U || b == 0xEEU || b == 0xF2U || b == 0xF0U) {
            s1251 += 1;
        }
        // Arabic letters in CP1256 (0xC1..0xDA, 0xDF..0xED) and Arabic punctuation.
        if ((b >= 0xC1U && b <= 0xDAU) || b == 0xDFU || b == 0xE1U || b == 0xE3U || b == 0xE4U ||
            b == 0xE5U || b == 0xE6U || b == 0xECU || b == 0xEDU) {
            s1256 += 2;
        }
        if (b == 0xC7U || b == 0xE1U || b == 0xEDU || b == 0xE3U || b == 0xE6U || b == 0xC8U ||
            b == 0xD1U || b == 0xA1U || b == 0xBAU || b == 0xBFU) {
            s1256 += 2;
        }
        // Central European diacritics in CP1250.
        if (b == 0xA3U || b == 0xA5U || b == 0xAFU || b == 0xB3U || b == 0xB9U || b == 0xBFU ||
            b == 0x8CU || b == 0x8FU || b == 0x9CU || b == 0x9FU || b == 0xE6U || b == 0xEAU ||
            b == 0xF1U || b == 0xF3U || b == 0xE8U || b == 0xECU || b == 0xF8U || b == 0xF9U) {
            s1250 += 3;
        }
        // Western European common accented letters in CP1252.
        if (b == 0xE0U || b == 0xE7U || b == 0xE8U || b == 0xE9U || b == 0xEAU || b == 0xEBU ||
            b == 0xEDU || b == 0xF1U || b == 0xF3U || b == 0xF4U || b == 0xF6U || b == 0xFCU ||
            b == 0xDFU) {
            s1252 += 2;
        }
    }

    if (highCount < 16U) {
        return safeFb;
    }

    struct Cand final {
        SubtitleEncoding enc;
        std::int32_t score;
    };
    const std::array<Cand, 5U> cands{{
        {SubtitleEncoding::Windows1253, s1253},
        {SubtitleEncoding::Windows1251, s1251},
        {SubtitleEncoding::Windows1256, s1256},
        {SubtitleEncoding::Windows1250, s1250},
        {SubtitleEncoding::Windows1252, s1252},
    }};
    Cand best{cands[0]};
    std::int32_t second{-1000000};
    for (std::size_t i{1U}; i < cands.size(); ++i) {
        if (cands[i].score > best.score) {
            second = best.score;
            best = cands[i];
        } else if (cands[i].score > second) {
            second = cands[i].score;
        }
    }
    const std::int32_t margin{best.score - second};
    const float conf{(best.score > 0 && margin > 0)
                         ? static_cast<float>(margin) / static_cast<float>(best.score)
                         : 0.0F};
    if (outConfidence != nullptr) {
        *outConfidence = (conf > 1.0F) ? 1.0F : conf;
    }
    if ((best.score <= 0) || (margin < static_cast<std::int32_t>(highCount / 8U))) {
        return safeFb;
    }
    return best.enc;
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
