/// @file CliParser.h
/// @brief Strict, zero-regex command-line argument parser for tfm-cli.
#pragma once

#include <string>
#include <vector>

#include "CliTypes.h"

namespace tfm::cli {

/// @class CliParser
/// @brief Parses argv slices into validated CliRequest structs with deterministic errors.
class CliParser final {
public:
    /// @brief Parse CLI arguments (excluding argv[0] program name).
    /// @param[in] args Command-line tokens.
    /// @return CliParseResult with CliExitCode::Ok or CliExitCode::UsageError.
    [[nodiscard]] static CliParseResult parse(const std::vector<std::string>& args);

    /// @brief Format concise CLI usage help text.
    /// @return Static usage guide string.
    [[nodiscard]] static std::string usageText();
};

} // namespace tfm::cli
