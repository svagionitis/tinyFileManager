/// @file RenamerRenderer.cpp
/// @brief Implementation of zero-regex chained token renderers for RenamerEngine.
#include "RenamerRenderer.h"

#include <cstddef>
#include <cstdint>

#include <array>
#include <string>
#include <string_view>

#include "AsciiUtils.h"

namespace tfm::file {

namespace {

[[nodiscard]] bool isSpaceChar(char ch) noexcept {
    return (ch == ' ') || (ch == '\t');
}

[[nodiscard]] bool isWordBoundary(char ch) noexcept {
    return (ch == ' ') || (ch == '\t') || (ch == '-') || (ch == '_') ||
           (ch == '.') || (ch == '/') || (ch == '(') || (ch == '[');
}

void applyLower(std::string& value) {
    for (char& ch : value) {
        ch = toLowerAscii(ch);
    }
}

void applyUpper(std::string& value) {
    for (char& ch : value) {
        ch = toUpperAscii(ch);
    }
}

void applyTitle(std::string& value) {
    bool capNext{true};
    for (char& ch : value) {
        if (isWordBoundary(ch)) {
            capNext = true;
            continue;
        }
        if (isAsciiAlpha(ch)) {
            ch = capNext ? toUpperAscii(ch) : toLowerAscii(ch);
            capNext = false;
        } else if (isAsciiDigit(ch)) {
            capNext = false;
        }
    }
}

void replaceSpacesWith(std::string& value, char replacement) {
    for (char& ch : value) {
        if (ch == ' ') {
            ch = replacement;
        }
    }
}

void applyTrim(std::string& value) {
    std::string out{};
    out.reserve(value.size());

    bool pendingSpace{false};
    for (const char ch : value) {
        if (isSpaceChar(ch)) {
            if (!out.empty()) {
                pendingSpace = true;
            }
            continue;
        }
        if (pendingSpace) {
            out.push_back(' ');
            pendingSpace = false;
        }
        out.push_back(ch);
    }
    value = std::move(out);
}

[[nodiscard]] bool applyReplace(std::string& value, std::string_view spec) {
    // Expect "replace(from,to)" with non-empty "from".
    constexpr std::string_view kPrefix{"replace("};
    if ((spec.size() < (kPrefix.size() + 2U)) ||
        (spec.substr(0U, kPrefix.size()) != kPrefix) ||
        (spec.back() != ')')) {
        return false;
    }

    const std::string_view args{
        spec.substr(kPrefix.size(), spec.size() - kPrefix.size() - 1U)};
    const std::size_t comma{args.find(',')};
    if (comma == std::string_view::npos) {
        return false;
    }

    const std::string_view from{args.substr(0U, comma)};
    const std::string_view to{args.substr(comma + 1U)};
    if (from.empty()) {
        return false;
    }

    std::string out{};
    out.reserve(value.size());
    std::size_t pos{0U};
    while (pos < value.size()) {
        const std::size_t hit{value.find(from, pos)};
        if (hit == std::string::npos) {
            out.append(value.data() + pos, value.size() - pos);
            break;
        }
        out.append(value.data() + pos, hit - pos);
        if ((out.size() + to.size()) > RenamerRenderer::kMaxOutputLen) {
            return false;
        }
        out.append(to);
        pos = hit + from.size();
    }

    if (out.size() > RenamerRenderer::kMaxOutputLen) {
        return false;
    }
    value = std::move(out);
    return true;
}

void applyFirst(std::string& value) {
    if (value.empty()) {
        return;
    }
    for (const char ch : value) {
        if (isAsciiAlpha(ch)) {
            value.assign(1U, toUpperAscii(ch));
            return;
        }
        if (isAsciiDigit(ch)) {
            value = "#";
            return;
        }
    }
    value = "#";
}

[[nodiscard]] std::size_t leadingArticleLen(std::string_view text) noexcept {
    static constexpr std::array<std::string_view, 3U> kArticles{"the ", "an ", "a "};
    for (const std::string_view art : kArticles) {
        if ((text.size() > art.size()) && equalsIgnoreCase(text.substr(0U, art.size()), art)) {
            return art.size();
        }
    }
    return 0U;
}

void applyStripArticle(std::string& value) {
    const std::size_t len{leadingArticleLen(value)};
    if (len > 0U) {
        value.erase(0U, len);
    }
}

void applySortable(std::string& value) {
    const std::size_t len{leadingArticleLen(value)};
    if (len == 0U) {
        return;
    }
    const std::string article{value.substr(0U, len - 1U)};
    std::string out{value.substr(len)};
    out.append(", ");
    out.append(article);
    if (out.size() <= RenamerRenderer::kMaxOutputLen) {
        value = std::move(out);
    }
}

void applyZeroPad(std::string& value, std::size_t width) {
    if (value.empty()) {
        return;
    }
    for (const char ch : value) {
        if (!isAsciiDigit(ch)) {
            return;
        }
    }
    if (value.size() < width) {
        value.insert(0U, width - value.size(), '0');
    }
}

struct LatinFoldEntry final {
    std::uint16_t cp{0U};
    const char* ascii{""};
};

[[nodiscard]] const char* foldLatin1(std::uint32_t cp) noexcept {
    // Common Latin-1 Supplement (U+00C0..U+00FF) transliteration table.
    static constexpr std::array<LatinFoldEntry, 64U> kLatin1{{
        {0x00C0U, "A"}, {0x00C1U, "A"}, {0x00C2U, "A"}, {0x00C3U, "A"},
        {0x00C4U, "A"}, {0x00C5U, "A"}, {0x00C6U, "AE"}, {0x00C7U, "C"},
        {0x00C8U, "E"}, {0x00C9U, "E"}, {0x00CAU, "E"}, {0x00CBU, "E"},
        {0x00CCU, "I"}, {0x00CDU, "I"}, {0x00CEU, "I"}, {0x00CFU, "I"},
        {0x00D0U, "D"}, {0x00D1U, "N"}, {0x00D2U, "O"}, {0x00D3U, "O"},
        {0x00D4U, "O"}, {0x00D5U, "O"}, {0x00D6U, "O"}, {0x00D7U, "x"},
        {0x00D8U, "O"}, {0x00D9U, "U"}, {0x00DAU, "U"}, {0x00DBU, "U"},
        {0x00DCU, "U"}, {0x00DDU, "Y"}, {0x00DEU, "TH"}, {0x00DFU, "ss"},
        {0x00E0U, "a"}, {0x00E1U, "a"}, {0x00E2U, "a"}, {0x00E3U, "a"},
        {0x00E4U, "a"}, {0x00E5U, "a"}, {0x00E6U, "ae"}, {0x00E7U, "c"},
        {0x00E8U, "e"}, {0x00E9U, "e"}, {0x00EAU, "e"}, {0x00EBU, "e"},
        {0x00ECU, "i"}, {0x00EDU, "i"}, {0x00EEU, "i"}, {0x00EFU, "i"},
        {0x00F0U, "d"}, {0x00F1U, "n"}, {0x00F2U, "o"}, {0x00F3U, "o"},
        {0x00F4U, "o"}, {0x00F5U, "o"}, {0x00F6U, "o"}, {0x00F7U, "/"},
        {0x00F8U, "o"}, {0x00F9U, "u"}, {0x00FAU, "u"}, {0x00FBU, "u"},
        {0x00FCU, "u"}, {0x00FDU, "y"}, {0x00FEU, "th"}, {0x00FFU, "y"}
    }};

    if ((cp >= 0x00C0U) && (cp <= 0x00FFU)) {
        return kLatin1[cp - 0x00C0U].ascii;
    }
    if (cp == 0x0152U) {
        return "OE";
    }
    if (cp == 0x0153U) {
        return "oe";
    }
    if ((cp == 0x0141U)) {
        return "L";
    }
    if ((cp == 0x0142U)) {
        return "l";
    }
    return nullptr;
}

[[nodiscard]] bool applyAscii(std::string& value) {
    std::string out{};
    out.reserve(value.size());

    std::size_t i{0U};
    while (i < value.size()) {
        const std::uint8_t b0{static_cast<std::uint8_t>(static_cast<unsigned char>(value[i]))};
        if (b0 < 0x80U) {
            out.push_back(value[i]);
            ++i;
            continue;
        }

        // Decode 2-byte UTF-8 Latin sequences (U+0080..U+07FF).
        if (((b0 & 0xE0U) == 0xC0U) && ((i + 1U) < value.size())) {
            const std::uint8_t b1{
                static_cast<std::uint8_t>(static_cast<unsigned char>(value[i + 1U]))};
            if ((b1 & 0xC0U) == 0x80U) {
                const std::uint32_t cp{
                    (static_cast<std::uint32_t>(b0 & 0x1FU) << 6U) |
                    static_cast<std::uint32_t>(b1 & 0x3FU)};
                const char* folded{foldLatin1(cp)};
                if (folded != nullptr) {
                    out.append(folded);
                }
                i += 2U;
                continue;
            }
        }

        // Skip 3-byte / 4-byte UTF-8 sequences cleanly without emitting raw non-ASCII bytes.
        if (((b0 & 0xF0U) == 0xE0U) && ((i + 2U) < value.size())) {
            i += 3U;
            continue;
        }
        if (((b0 & 0xF8U) == 0xF0U) && ((i + 3U) < value.size())) {
            i += 4U;
            continue;
        }
        ++i;
    }

    if (out.size() > RenamerRenderer::kMaxOutputLen) {
        return false;
    }
    value = std::move(out);
    return true;
}

[[nodiscard]] bool applySingle(std::string& value, std::string_view spec) {
    if (spec.empty()) {
        return false;
    }
    if (spec == "lower") {
        applyLower(value);
        return true;
    }
    if (spec == "upper") {
        applyUpper(value);
        return true;
    }
    if (spec == "title") {
        applyTitle(value);
        return true;
    }
    if (spec == "ascii") {
        return applyAscii(value);
    }
    if (spec == "dot") {
        replaceSpacesWith(value, '.');
        return true;
    }
    if (spec == "underscore") {
        replaceSpacesWith(value, '_');
        return true;
    }
    if (spec == "dash") {
        replaceSpacesWith(value, '-');
        return true;
    }
    if (spec == "first") {
        applyFirst(value);
        return true;
    }
    if (spec == "stripArticle") {
        applyStripArticle(value);
        return true;
    }
    if (spec == "sortable") {
        applySortable(value);
        return true;
    }
    if (spec == "trim") {
        applyTrim(value);
        return true;
    }
    if (spec == "02") {
        applyZeroPad(value, 2U);
        return true;
    }
    if (spec == "03") {
        applyZeroPad(value, 3U);
        return true;
    }
    if (spec.rfind("replace(", 0U) == 0U) {
        return applyReplace(value, spec);
    }
    return false;
}

} // namespace

bool RenamerRenderer::applyChain(std::string& value, std::string_view chain) {
    if (chain.empty()) {
        return false;
    }

    std::size_t pos{0U};
    std::size_t count{0U};
    while (pos <= chain.size()) {
        if (count >= kMaxRenderers) {
            return false;
        }
        const std::size_t semi{chain.find(';', pos)};
        const std::size_t end{(semi == std::string_view::npos) ? chain.size() : semi};
        const std::string_view spec{chain.substr(pos, end - pos)};
        if (!applySingle(value, spec)) {
            return false;
        }
        ++count;
        if (semi == std::string_view::npos) {
            break;
        }
        pos = semi + 1U;
    }
    return true;
}

} // namespace tfm::file
