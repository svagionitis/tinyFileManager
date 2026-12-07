/// @file TuiApp.h
/// @brief Interactive TUI event loop over injectable ITerminal and VirtualScreen.
#pragma once

#include <cstddef>
#include <cstdint>

#include "ITerminal.h"
#include "TuiTypes.h"
#include "VirtualScreen.h"

namespace tfm::tui {

/// @class TuiApp
/// @brief Runs the interactive tfm-tui event loop over any ITerminal seam.
class TuiApp final {
public:
    /// @brief Construct a TuiApp bound to an ITerminal seam and initial TuiState.
    /// @param[in] terminal Non-owning reference to ITerminal.
    /// @param[in] initialState Starting UI state.
    TuiApp(ITerminal& terminal, TuiState initialState);

    /// @brief Run the event loop until quit ('q'), EOF, or maxIterations reached.
    /// @param[in] maxIterations Safety cap (0 = unlimited for live interactive use).
    /// @return 0 on clean exit.
    [[nodiscard]] int run(std::size_t maxIterations = 0U);

    /// @brief Inspect the last rendered VirtualScreen (ideal for deterministic unit tests).
    /// @return Const reference to VirtualScreen.
    [[nodiscard]] const VirtualScreen& screen() const noexcept { return screen_; }

    /// @brief Inspect current TuiState.
    /// @return Const reference to TuiState.
    [[nodiscard]] const TuiState& state() const noexcept { return state_; }

private:
    ITerminal& terminal_;
    TuiState state_{};
    VirtualScreen screen_{80U, 24U};
};

} // namespace tfm::tui
