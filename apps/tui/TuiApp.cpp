/// @file TuiApp.cpp
/// @brief Implementation of TuiApp event loop over ITerminal.
#include "TuiApp.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <string>
#include <utility>

#include "DisplayFormat.h"
#include "ExactDuplicateFinder.h"
#include "MediaDuplicateFinder.h"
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

void TuiApp::loadExactDuplicates(const tfm::file::ExactDupReport& report) {
    state_.items.erase(
        std::remove_if(state_.items.begin(),
                       state_.items.end(),
                       [](const TuiItem& it) { return it.tab == TuiTab::Duplicates; }),
        state_.items.end());

    for (std::size_t g{0U}; g < report.groups.size(); ++g) {
        const tfm::file::ExactDupGroup& grp{report.groups[g]};
        const std::string sizeStr{tfm::file::formatFileSize(grp.fileSize.value())};
        for (std::size_t k{0U}; k < grp.items.size(); ++k) {
            const std::string tag{(k == 0U) ? "[KEEP] " : "[DUP ] "};
            const std::string label{tag + "G" + std::to_string(g + 1U) + " " +
                                    grp.items[k].fullPath};
            const std::string detail{"Exact " + sizeStr + " | Reclaimable: " +
                                     tfm::file::formatFileSize(grp.wastedBytes())};
            state_.items.push_back(TuiItem{label, detail, TuiTab::Duplicates});
        }
    }
    state_.dupSummary = std::to_string(report.groups.size()) + " group(s) | Reclaimable: " +
                        tfm::file::formatFileSize(report.totalWastedBytes);
    state_.selectedIdx = 0U;
}

void TuiApp::loadMediaDuplicates(const tfm::media::MediaDupReport& report) {
    state_.items.erase(
        std::remove_if(state_.items.begin(),
                       state_.items.end(),
                       [](const TuiItem& it) { return it.tab == TuiTab::Duplicates; }),
        state_.items.end());

    for (std::size_t g{0U}; g < report.groups.size(); ++g) {
        const tfm::media::MediaDupGroup& grp{report.groups[g]};
        const int pct{static_cast<int>(grp.confidence * 100.0F)};
        for (const tfm::media::MediaDupItem& it : grp.items) {
            const std::string tag{it.recommendedKeep ? "[KEEP] " : "[DUP ] "};
            const std::string label{tag + "G" + std::to_string(g + 1U) + " " +
                                    it.candidate.fullPath};
            const std::string detail{
                std::to_string(pct) + "% | " +
                tfm::file::formatFileSize(it.candidate.fileSize.value()) +
                " | Reclaimable: " +
                tfm::file::formatFileSize(grp.reclaimableBytes())};
            state_.items.push_back(TuiItem{label, detail, TuiTab::Duplicates});
        }
    }
    state_.dupSummary = std::to_string(report.groups.size()) + " group(s) | Reclaimable: " +
                        tfm::file::formatFileSize(report.totalReclaimableBytes);
    state_.selectedIdx = 0U;
}

} // namespace tfm::tui
