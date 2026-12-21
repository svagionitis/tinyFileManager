/// @file CliOutput.h
/// @brief Safe JSON escaping, TTY-aware TinyFM banner, and status helpers for tfm-cli.
#pragma once

#include <cstdint>

#include <string>
#include <string_view>

namespace tfm::cli {

/// @enum CliStatusKind
/// @brief Semantic status prefix category for human-readable CLI output.
enum class CliStatusKind : std::uint8_t {
    Ok = 0U,
    DryRun,
    Warn,
    Error
};

/// @class CliOutput
/// @brief Deterministic RFC 8259 JSON string escaper and TTY-safe visual helpers.
class CliOutput final {
public:
    /// @brief Escape a UTF-8 string for safe inclusion inside a JSON string literal.
    /// @param[in] raw Unescaped input text.
    /// @return Escaped JSON string (without surrounding quotes).
    [[nodiscard]] static std::string escapeJson(std::string_view raw);

    /// @brief Check whether standard output is attached to an interactive terminal.
    /// @return True if stdout is a TTY.
    [[nodiscard]] static bool isInteractiveTty() noexcept;

    /// @brief Check whether ANSI color output should be enabled (TTY, no NO_COLOR, TERM != dumb).
    /// @return True if ANSI styling is safe to emit.
    [[nodiscard]] static bool shouldUseColor() noexcept;

    /// @brief Check whether the terminal advertises 24-bit TrueColor via COLORTERM.
    /// @return True if COLORTERM contains "truecolor" or "24bit".
    [[nodiscard]] static bool supportsTrueColor() noexcept;

    /// @brief Format the 6-line slanted TinyFM ASCII banner with optional ANSI/TrueColor styling.
    /// @param[in] useColor True to emit ANSI color escapes.
    /// @param[in] useTrueColor True to emit 24-bit RGB escapes when useColor is true.
    /// @return Formatted multi-line banner ending with a newline.
    [[nodiscard]] static std::string formatHeader(bool useColor, bool useTrueColor);

    /// @brief Format a status-prefixed message (`[OK]`, `[DRY]`, `[WARN]`, `[ERR]`).
    /// @param[in] kind Status category.
    /// @param[in] msg Message body.
    /// @param[in] useColor True to colorize the status prefix with ANSI escapes.
    /// @return Formatted status line (without trailing newline).
    [[nodiscard]] static std::string formatStatus(CliStatusKind kind,
                                                  std::string_view msg,
                                                  bool useColor);
};

} // namespace tfm::cli
