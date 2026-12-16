/// @file LogRedactor.cpp
/// @brief Implementation of zero-regex, zero-heap ASCII secret redactor.
#include "LogRedactor.h"

#include <cstddef>

#include <string_view>

#include "AsciiUtils.h"

namespace tfm::log {

namespace {

constexpr std::string_view kRedacted{"[REDACTED]"};

constexpr std::string_view kKeyPrefixes[]{
    "api_key=",
    "apikey=",
    "token=",
    "password=",
    "passwd=",
    "secret=",
    "bearer "
};

bool isDelimiter(char ch) noexcept {
    return (ch == ' ') || (ch == '\t') || (ch == '&') || (ch == ';') ||
           (ch == ',') || (ch == '"') || (ch == '\'') || (ch == ')') ||
           (ch == ']') || (ch == '}') || (ch == '\r') || (ch == '\n');
}

bool matchPrefixIgnoreCase(std::string_view text,
                           std::size_t pos,
                           std::string_view prefix) noexcept {
    if (pos + prefix.size() > text.size()) {
        return false;
    }
    for (std::size_t i{0U}; i < prefix.size(); ++i) {
        if (tfm::file::toLowerAscii(text[pos + i]) != prefix[i]) {
            return false;
        }
    }
    return true;
}

std::size_t findMatchingPrefixLen(std::string_view text, std::size_t pos) noexcept {
    for (const std::string_view prefix : kKeyPrefixes) {
        if (matchPrefixIgnoreCase(text, pos, prefix)) {
            return prefix.size();
        }
    }
    return 0U;
}

} // namespace

bool LogRedactor::redactInPlace(LogRecord& rec) noexcept {
    const std::string_view input{rec.messageView()};
    if (input.empty()) {
        return false;
    }

    char out[LogRecord::kMaxMessage]{};
    constexpr std::size_t kMaxOut{LogRecord::kMaxMessage - 1U};
    std::size_t outPos{0U};
    std::size_t inPos{0U};
    bool redacted{false};

    while (inPos < input.size() && outPos < kMaxOut) {
        const std::size_t prefLen{findMatchingPrefixLen(input, inPos)};
        if (prefLen > 0U) {
            // Preserve the matched key prefix verbatim.
            for (std::size_t k{0U}; k < prefLen && outPos < kMaxOut; ++k) {
                out[outPos] = input[inPos + k];
                ++outPos;
            }
            inPos += prefLen;

            // Skip optional opening quote around secret value.
            const bool quoted{(inPos < input.size()) &&
                              (input[inPos] == '"' || input[inPos] == '\'')};
            const char quoteChar{quoted ? input[inPos] : '\0'};
            if (quoted && outPos < kMaxOut) {
                out[outPos] = quoteChar;
                ++outPos;
                ++inPos;
            }

            // Consume secret value bytes until delimiter or matching quote.
            const std::size_t valStart{inPos};
            while (inPos < input.size()) {
                if (quoted) {
                    if (input[inPos] == quoteChar) {
                        break;
                    }
                } else if (isDelimiter(input[inPos])) {
                    break;
                }
                ++inPos;
            }

            if (inPos > valStart) {
                redacted = true;
                for (std::size_t r{0U}; r < kRedacted.size() && outPos < kMaxOut; ++r) {
                    out[outPos] = kRedacted[r];
                    ++outPos;
                }
            }

            if (quoted && inPos < input.size() && input[inPos] == quoteChar && outPos < kMaxOut) {
                out[outPos] = quoteChar;
                ++outPos;
                ++inPos;
            }
            continue;
        }

        out[outPos] = input[inPos];
        ++outPos;
        ++inPos;
    }

    if (!redacted) {
        return false;
    }

    if (inPos < input.size()) {
        rec.truncated = 1U;
    }
    out[outPos] = '\0';
    for (std::size_t i{0U}; i <= outPos; ++i) {
        rec.message[i] = out[i];
    }
    return true;
}

} // namespace tfm::log
