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

private:
    bool rawActive_{false};
    std::uint32_t savedInMode_{0U};
    std::uint32_t savedOutMode_{0U};
};

} // namespace tfm::tui
