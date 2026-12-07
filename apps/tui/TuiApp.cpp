/// @file TuiApp.cpp
/// @brief Implementation of TuiApp event loop over ITerminal.
#include "TuiApp.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <utility>

#include "TuiRenderer.h"
#include "TuiState.h"

namespace tfm::tui {

TuiApp::TuiApp(ITerminal& terminal, TuiState initialState)
    : terminal_{terminal}, state_{std::move(initialState)} {}

int TuiApp::run(std::size_t maxIterations) {
    static_cast<void>(terminal_.enterRawMode());

    std::uint16_t cols{80U};
    std::uint16_t rows{24U};
    static_cast<void>(terminal_.size(cols, rows));
    screen_.resize(cols, rows);

    std::size_t iter{0U};
    while (!state_.quitRequested) {
        TuiRenderer::render(state_, screen_);
        const std::string diff{screen_.toAnsiDiff()};
        if (!diff.empty()) {
            static_cast<void>(terminal_.writeAnsi(diff));
        }

        if ((maxIterations > 0U) && (iter >= maxIterations)) {
            break;
        }
        ++iter;

        KeyEvent ev{};
        if (!terminal_.pollKey(50U, ev)) {
            break;
        }
        if (ev.kind == KeyKind::Resize) {
            static_cast<void>(terminal_.size(cols, rows));
            screen_.resize(cols, rows);
            continue;
        }
        if (ev.kind != KeyKind::None) {
            TuiController::handleKey(state_, ev);
        }
    }

    terminal_.leaveRawMode();
    return 0;
}

} // namespace tfm::tui
