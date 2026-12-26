/// @file AsciiUtils.h
/// @brief Locale-independent, zero-heap ASCII character and string_view helpers (CERT STR37-C).
#pragma once

#include <cstdint>

#include <string>
#include <string_view>

namespace tfm::file {

/// @brief Convert an ASCII uppercase byte to lowercase without locale dependence.
/// @param[in] ch Input byte (safe for negative signed char values).
/// @return Lowercase ASCII byte if in ['A', 'Z'], otherwise ch unchanged.
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] constexpr char toLowerAscii(char ch) noexcept {
    if (ch >= 'A' && ch <= 'Z') {
        return static_cast<char>(ch + ('a' - 'A'));
    }
    return ch;
}

/// @brief Convert an ASCII lowercase byte to uppercase without locale dependence.
/// @param[in] ch Input byte (safe for negative signed char values).
/// @return Uppercase ASCII byte if in ['a', 'z'], otherwise ch unchanged.
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] constexpr char toUpperAscii(char ch) noexcept {
    if (ch >= 'a' && ch <= 'z') {
        return static_cast<char>(ch - ('a' - 'A'));
    }
    return ch;
}

/// @brief Check whether a byte is an ASCII decimal digit ['0', '9'].
/// @param[in] ch Input byte.
/// @return True if ch is in ['0', '9']; false otherwise.
[[nodiscard]] constexpr bool isAsciiDigit(char ch) noexcept {
    return (ch >= '0') && (ch <= '9');
}

/// @brief Check whether a byte is an ASCII alphabetic character.
/// @param[in] ch Input byte.
/// @return True if ch is in ['A', 'Z'] or ['a', 'z']; false otherwise.
[[nodiscard]] constexpr bool isAsciiAlpha(char ch) noexcept {
    return ((ch >= 'A') && (ch <= 'Z')) || ((ch >= 'a') && (ch <= 'z'));
}

/// @brief Compare two ASCII string views case-insensitively.
/// @param[in] lhs First view.
/// @param[in] rhs Second view.
/// @return True if both views have identical length and ASCII-lowercase equality.
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] bool equalsIgnoreCase(std::string_view lhs, std::string_view rhs) noexcept;

/// @brief Check whether text ends with suffix using ASCII case-insensitive matching.
/// @param[in] text Input text view.
/// @param[in] suffix Suffix view to test.
/// @return True if text ends with suffix ignoring ASCII case.
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] bool endsWithIgnoreCase(std::string_view text, std::string_view suffix) noexcept;

/// @brief Parse a single ASCII hexadecimal digit into its 4-bit value.
/// @param[in] ch Input ASCII character.
/// @param[out] outNibble Populated with [0, 15] on success.
/// @return True if ch is a valid hex digit; false otherwise.
[[nodiscard]] bool parseHexNibble(char ch, std::uint8_t& outNibble) noexcept;

/// @brief Return a lowercase ASCII copy of text without locale dependence (CERT STR37-C).
/// @param[in] text Input view (safe for negative signed char values).
/// @return New std::string with bytes in ['A', 'Z'] converted to ['a', 'z'].
[[nodiscard]] std::string toLowerAsciiCopy(std::string_view text);

/// @brief Trim leading and trailing ASCII whitespace (' ', '\t', '\r', '\n') as a view.
/// @param[in] text Input view.
/// @return Sub-view without leading/trailing ASCII whitespace (zero-heap, noexcept).
[[nodiscard]] std::string_view trimAsciiView(std::string_view text) noexcept;

/// @brief Trim leading and trailing ASCII whitespace (' ', '\t', '\r', '\n') as a copy.
/// @param[in] text Input view.
/// @return New std::string without leading/trailing ASCII whitespace.
[[nodiscard]] std::string trimAscii(std::string_view text);

} // namespace tfm::file
