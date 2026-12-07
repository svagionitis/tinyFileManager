/// @file NativeTerminal.h
/// @brief RAII POSIX termios / Win32 Console VT100 implementation of ITerminal.
#pragma once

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

private:
    bool rawActive_{false};
    std::uint32_t savedInMode_{0U};
    std::uint32_t savedOutMode_{0U};
};

} // namespace tfm::tui
