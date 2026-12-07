/// @file CliOutput.cpp
/// @brief Implementation of CliOutput JSON escaper.
#include "CliOutput.h"

#include <cstdint>

#include <string>
#include <string_view>

namespace tfm::cli {

std::string CliOutput::escapeJson(std::string_view raw) {
    static constexpr char kHex[]{"0123456789abcdef"};
    std::string out{};
    out.reserve(raw.size() + 8U);

    for (const char ch : raw) {
        switch (ch) {
            case '"':
                out.append("\\\"");
                break;
            case '\\':
                out.append("\\\\");
                break;
            case '\b':
                out.append("\\b");
                break;
            case '\f':
                out.append("\\f");
                break;
            case '\n':
                out.append("\\n");
                break;
            case '\r':
                out.append("\\r");
                break;
            case '\t':
                out.append("\\t");
                break;
            default: {
                const std::uint8_t byte{static_cast<std::uint8_t>(static_cast<unsigned char>(ch))};
                if (byte < 0x20U) {
                    out.append("\\u00");
                    out.push_back(kHex[(byte >> 4U) & 0x0FU]);
                    out.push_back(kHex[byte & 0x0FU]);
                } else {
                    out.push_back(ch);
                }
                break;
            }
        }
    }
    return out;
}

} // namespace tfm::cli
