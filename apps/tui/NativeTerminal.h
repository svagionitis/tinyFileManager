/// @file NativeTerminal.h
/// @brief RAII POSIX termios / Win32 Console VT100 implementation of ITerminal.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string_view>

#include "ITerminal.h"

namespace tfm::tui {

/// @class NativeTerminal
/// @brief Cross-platform native terminal driver with automatic RAII mode restoration.
class NativeTerminal final : public ITerminal {
public:
    /// @brief Construct an inactive NativeTerminal.
    NativeTerminal() noexcept;

    /// @brief Destructor restoring original console/termios state.
    ~NativeTerminal() noexcept override;

    NativeTerminal(const NativeTerminal&) = delete;
    NativeTerminal& operator=(const NativeTerminal&) = delete;

    /// @copydoc ITerminal::enterRawMode
    [[nodiscard]] bool enterRawMode() noexcept override;

    /// @copydoc ITerminal::leaveRawMode
    void leaveRawMode() noexcept override;

    /// @copydoc ITerminal::size
    [[nodiscard]] bool size(std::uint16_t& outCols,
                            std::uint16_t& outRows) const noexcept override;

    /// @copydoc ITerminal::pollKey
    [[nodiscard]] bool pollKey(std::uint32_t timeoutMs,
                               KeyEvent& outEvent) noexcept override;

    /// @copydoc ITerminal::writeAnsi
    [[nodiscard]] bool writeAnsi(std::string_view ansi) override;

    /// @brief Decode one KeyEvent from a POSIX stdin byte buffer without dropping trailing bytes.
    /// @param[in] input Raw byte slice read from stdin.
    /// @param[out] consumed Number of bytes consumed from input (0 if input is empty).
    /// @param[out] outEvent Decoded KeyEvent (KeyKind::None for ignored CSI sequences).
    /// @return True if at least one byte was consumed.
    [[nodiscard]] static bool decodePosixBytes(std::string_view input,
                                               std::size_t& consumed,
                                               KeyEvent& outEvent) noexcept;

    /// @brief Determine UTF-8 terminal support from POSIX TERM/LC_ALL/LC_CTYPE/LANG strings.
    /// @param[in] term TERM environment value.
    /// @param[in] lcAll LC_ALL environment value.
    /// @param[in] lcCtype LC_CTYPE environment value.
    /// @param[in] lang LANG environment value.
    /// @return True if UTF-8 output is supported.
    [[nodiscard]] static bool detectUtf8Locale(std::string_view term,
                                               std::string_view lcAll,
                                               std::string_view lcCtype,
                                               std::string_view lang) noexcept;

    /// @brief Auto-detect whether the current host terminal supports UTF-8 glyphs.
    /// @return True when UTF-8 is supported; false to fall back to 7-bit ASCII.
    [[nodiscard]] static bool supportsUtf8() noexcept;

private:
    bool rawActive_{false};
    std::uint32_t savedInMode_{0U};
    std::uint32_t savedOutMode_{0U};
    std::uint32_t savedInCp_{0U};
    std::uint32_t savedOutCp_{0U};
};

} // namespace tfm::tui
