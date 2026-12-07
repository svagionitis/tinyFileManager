/// @file CliOutput.h
/// @brief Safe JSON escaping and table formatting helpers for tfm-cli.
#pragma once

#include <string>
#include <string_view>

namespace tfm::cli {

/// @class CliOutput
/// @brief Deterministic RFC 8259 JSON string escaper and label helpers.
class CliOutput final {
public:
    /// @brief Escape a UTF-8 string for safe inclusion inside a JSON string literal.
    /// @param[in] raw Unescaped input text.
    /// @return Escaped JSON string (without surrounding quotes).
    [[nodiscard]] static std::string escapeJson(std::string_view raw);
};

} // namespace tfm::cli
