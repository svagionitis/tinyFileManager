/// @file AsciiUtils.cpp
/// @brief Implementation of zero-heap ASCII comparison and hex helpers.
#include "AsciiUtils.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>

namespace tfm::file {

bool equalsIgnoreCase(std::string_view lhs, std::string_view rhs) noexcept {
    if (lhs.size() != rhs.size()) {
        return false;
    }

    for (std::size_t idx{0U}; idx < lhs.size(); ++idx) {
        if (toLowerAscii(lhs[idx]) != toLowerAscii(rhs[idx])) {
            return false;
        }
    }
    return true;
}

bool endsWithIgnoreCase(std::string_view text, std::string_view suffix) noexcept {
    if (suffix.size() > text.size()) {
        return false;
    }
    const std::string_view tail{text.substr(text.size() - suffix.size())};
    return equalsIgnoreCase(tail, suffix);
}

bool parseHexNibble(char ch, std::uint8_t& outNibble) noexcept {
    if (ch >= '0' && ch <= '9') {
        outNibble = static_cast<std::uint8_t>(ch - '0');
        return true;
    }
    if (ch >= 'a' && ch <= 'f') {
        outNibble = static_cast<std::uint8_t>(10 + (ch - 'a'));
        return true;
    }
    if (ch >= 'A' && ch <= 'F') {
        outNibble = static_cast<std::uint8_t>(10 + (ch - 'A'));
        return true;
    }
    return false;
}

std::string toLowerAsciiCopy(std::string_view text) {
    std::string out{};
    out.reserve(text.size());
    for (const char ch : text) {
        out.push_back(toLowerAscii(ch));
    }
    return out;
}

std::string_view trimAsciiView(std::string_view text) noexcept {
    std::size_t lo{0U};
    while ((lo < text.size()) &&
           ((text[lo] == ' ') || (text[lo] == '\t') || (text[lo] == '\r') || (text[lo] == '\n'))) {
        ++lo;
    }
    std::size_t hi{text.size()};
    while ((hi > lo) &&
           ((text[hi - 1U] == ' ') || (text[hi - 1U] == '\t') ||
            (text[hi - 1U] == '\r') || (text[hi - 1U] == '\n'))) {
        --hi;
    }
    return text.substr(lo, hi - lo);
}

std::string trimAscii(std::string_view text) {
    return std::string{trimAsciiView(text)};
}

} // namespace tfm::file
