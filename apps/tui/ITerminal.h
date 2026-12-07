/// @file ITerminal.h
/// @brief Cross-platform raw terminal seam enabling offline deterministic TUI tests.
#pragma once

#include <cstdint>

#include <string_view>

namespace tfm::tui {

/// @enum KeyKind
/// @brief Normalized keyboard and terminal control events.
enum class KeyKind : std::uint8_t {
    None = 0U,
    Char,
    Up,
    Down,
    Left,
    Right,
    Tab,
    Enter,
    Escape,
    Backspace,
    Resize
};

/// @struct KeyEvent
/// @brief Single keyboard or resize input event returned by ITerminal::pollKey().
struct KeyEvent final {
    KeyKind kind{KeyKind::None};
    char ch{'\0'};
};

/// @class ITerminal
/// @brief Abstract terminal I/O seam (POSIX termios, Win32 Console VT100, or MockTerminal).
class ITerminal {
public:
    /// @brief Virtual destructor for polymorphic ownership.
    virtual ~ITerminal() = default;

    /// @brief Switch terminal into raw VT100 mode.
    /// @return True on success.
    [[nodiscard]] virtual bool enterRawMode() noexcept = 0;

    /// @brief Restore original terminal state.
    virtual void leaveRawMode() noexcept = 0;

    /// @brief Query current terminal dimensions in character cells.
    /// @param[out] outCols Number of columns.
    /// @param[out] outRows Number of rows.
    /// @return True if dimensions were retrieved.
    [[nodiscard]] virtual bool size(std::uint16_t& outCols,
                                    std::uint16_t& outRows) const noexcept = 0;

    /// @brief Poll for the next key event up to timeoutMs.
    /// @param[in] timeoutMs Maximum wait time in milliseconds.
    /// @param[out] outEvent Populated with normalized KeyEvent (KeyKind::None on timeout).
    /// @return True if terminal is still open; false on EOF/fatal error.
    [[nodiscard]] virtual bool pollKey(std::uint32_t timeoutMs,
                                       KeyEvent& outEvent) noexcept = 0;

    /// @brief Write raw ANSI/VT100 bytes to the terminal output.
    /// @param[in] ansi Sequence bytes to flush.
    /// @return True on success.
    [[nodiscard]] virtual bool writeAnsi(std::string_view ansi) = 0;
};

} // namespace tfm::tui
