/// @file TuiRenderer.h
/// @brief Split-pane VT100 layout renderer writing TuiState into VirtualScreen.
#pragma once

#include "TuiTypes.h"
#include "VirtualScreen.h"

namespace tfm::tui {

/// @class TuiRenderer
/// @brief Renders tab bar, split list/inspector panes, modals, and status bar.
class TuiRenderer final {
public:
    /// @brief Render the complete TuiState into a VirtualScreen buffer.
    /// @param[in] state Current UI state.
    /// @param[in,out] screen Target virtual screen buffer.
    static void render(const TuiState& state, VirtualScreen& screen);
};

} // namespace tfm::tui
