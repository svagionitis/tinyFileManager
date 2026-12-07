/// @file TuiState.h
/// @brief Pure state transitions and ASCII case-insensitive filtering for tfm-tui.
#pragma once

#include <cstddef>

#include <vector>

#include "ITerminal.h"
#include "TuiTypes.h"

namespace tfm::tui {

/// @class TuiController
/// @brief Deterministic keyboard event handler mutating TuiState.
class TuiController final {
public:
    /// @brief Return indices into state.items matching activeTab and filterText.
    /// @param[in] state Current TUI state.
    /// @return Filtered indices in display order.
    [[nodiscard]] static std::vector<std::size_t> visibleIndices(const TuiState& state);

    /// @brief Apply a single KeyEvent to state.
    /// @param[in,out] state State to update.
    /// @param[in] ev Normalized input event.
    static void handleKey(TuiState& state, const KeyEvent& ev);
};

} // namespace tfm::tui
