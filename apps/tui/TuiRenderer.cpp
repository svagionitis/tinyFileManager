/// @file TuiRenderer.cpp
/// @brief Implementation of split-pane TuiRenderer over VirtualScreen.
#include "TuiRenderer.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "TuiState.h"

namespace tfm::tui {

namespace {

[[nodiscard]] std::string_view tabLabel(TuiTab tab) noexcept {
    switch (tab) {
        case TuiTab::Files:
            return "Files";
        case TuiTab::Movies:
            return "Movies";
        case TuiTab::TvShows:
            return "TV Shows";
        case TuiTab::Music:
            return "Music";
        case TuiTab::Sync:
            return "Sync";
        case TuiTab::Tasks:
            return "Tasks";
        case TuiTab::Duplicates:
            return "Dups";
        case TuiTab::Storage:
            return "Map";
    }
    return "Files";
}

[[nodiscard]] std::string_view modalTitle(TuiModalKind modal) noexcept {
    switch (modal) {
        case TuiModalKind::FilterInput:
            return "Filter";
        case TuiModalKind::RenamePreview:
            return "Renamer Dry-Run Diff";
        case TuiModalKind::ScrapePicker:
            return "Scrape Candidate Picker";
        case TuiModalKind::ConflictResolver:
            return "Sync Conflict Resolver";
        case TuiModalKind::ScanSettings:
            return "Scan Settings";
        case TuiModalKind::SubtitlePicker:
            return "Subtitle Picker (OpenSubtitles)";
        case TuiModalKind::ArtworkPicker:
            return "Artwork & Trailer Chooser";
        case TuiModalKind::None:
            return "";
    }
    return "";
}

} // namespace

void TuiRenderer::render(const TuiState& state, VirtualScreen& screen) {
    screen.clear();
    const std::uint16_t cols{screen.cols()};
    const std::uint16_t rows{screen.rows()};
    if ((cols < 20U) || (rows < 6U)) {
        screen.drawText(0U, 0U, "tfm-tui (resize)");
        return;
    }

    // Row 0: Top navigation tab bar.
    std::string tabs{" tfm-tui |"};
    for (std::uint8_t t{0U}; t < 8U; ++t) {
        const TuiTab cur{static_cast<TuiTab>(t)};
        if (cur == state.activeTab) {
            tabs.append(" [");
            tabs.append(tabLabel(cur));
            tabs.append("]");
        } else {
            tabs.push_back(' ');
            tabs.append(tabLabel(cur));
            tabs.push_back(' ');
        }
    }
    screen.drawText(0U, 0U, tabs);

    // Split body panes (rows 1 .. rows - 2).
    const std::uint16_t bodyHeight{static_cast<std::uint16_t>(rows - 2U)};
    const std::uint16_t leftW{static_cast<std::uint16_t>(cols / 2U)};
    const std::uint16_t rightW{static_cast<std::uint16_t>(cols - leftW)};

    screen.drawBox(0U, 1U, leftW, bodyHeight, tabLabel(state.activeTab));
    screen.drawBox(leftW, 1U, rightW, bodyHeight, "Inspector");

    const std::vector<std::size_t> visible{TuiController::visibleIndices(state)};
    const std::size_t maxRows{(bodyHeight > 2U) ? static_cast<std::size_t>(bodyHeight - 2U) : 0U};

    for (std::size_t row{0U}; (row < visible.size()) && (row < maxRows); ++row) {
        const TuiItem& item{state.items[visible[row]]};
        const std::string line{(row == state.selectedIdx ? "> " : "  ") + item.label};
        screen.drawText(2U, static_cast<std::uint16_t>(2U + row), line);
    }

    if (!visible.empty() && (state.selectedIdx < visible.size())) {
        const TuiItem& sel{state.items[visible[state.selectedIdx]]};
        const std::uint16_t inspX{static_cast<std::uint16_t>(leftW + 2U)};
        const std::size_t maxInspCols{(rightW > 3U) ? static_cast<std::size_t>(rightW - 3U) : 0U};
        const std::uint16_t maxInspRow{static_cast<std::uint16_t>(rows - 2U)};

        auto drawClipped = [&](std::uint16_t y, const std::string& text) {
            if (y >= maxInspRow || maxInspCols == 0U) {
                return;
            }
            if (text.size() > maxInspCols) {
                screen.drawText(inspX, y, text.substr(0U, maxInspCols));
            } else {
                screen.drawText(inspX, y, text);
            }
        };

        drawClipped(2U, "Item: " + sel.label);
        drawClipped(4U, sel.detail);
        std::uint16_t nextY{6U};
        if (!sel.badges.empty() && (nextY < maxInspRow)) {
            drawClipped(nextY, "Badges: " + sel.badges);
            nextY = static_cast<std::uint16_t>(nextY + 2U);
        }
        for (const std::string& tl : sel.techLines) {
            if (nextY >= maxInspRow) {
                break;
            }
            drawClipped(nextY, tl);
            ++nextY;
        }
    } else {
        screen.drawText(static_cast<std::uint16_t>(leftW + 2U), 2U, "(No matching items)");
    }
    if ((state.activeTab == TuiTab::Duplicates) && !state.dupSummary.empty() && (bodyHeight > 6U)) {
        screen.drawText(static_cast<std::uint16_t>(leftW + 2U), 6U, state.dupSummary);
    } else if ((state.activeTab == TuiTab::Storage) && !state.storageSummary.empty() &&
               (bodyHeight > 6U)) {
        screen.drawText(static_cast<std::uint16_t>(leftW + 2U), 6U, state.storageSummary);
    }

    // Active modal overlay.
    if (state.modal != TuiModalKind::None) {
        const std::uint16_t modW{static_cast<std::uint16_t>(cols > 8U ? cols - 8U : cols)};
        const std::uint16_t modH{static_cast<std::uint16_t>(rows > 8U ? 7U : rows - 2U)};
        const std::uint16_t modX{static_cast<std::uint16_t>((cols - modW) / 2U)};
        const std::uint16_t modY{static_cast<std::uint16_t>((rows - modH) / 2U)};
        screen.drawBox(modX, modY, modW, modH, modalTitle(state.modal));

        if (state.modal == TuiModalKind::FilterInput) {
            screen.drawText(static_cast<std::uint16_t>(modX + 2U),
                            static_cast<std::uint16_t>(modY + 2U),
                            "/" + state.filterText + "_");
        } else {
            for (std::size_t i{0U};
                 (i < state.modalLines.size()) && (i + 2U < static_cast<std::size_t>(modH));
                 ++i) {
                const std::string line{
                    (i == state.modalIdx ? "> " : "  ") + state.modalLines[i]};
                screen.drawText(static_cast<std::uint16_t>(modX + 2U),
                                static_cast<std::uint16_t>(modY + 1U + i),
                                line);
            }
        }
    }

    // Bottom status bar.
    const bool isVideoTab{
        (state.activeTab == TuiTab::Movies) || (state.activeTab == TuiTab::TvShows)};
    const std::string mediaHints{isVideoTab ? " A:Aspect G:Still" : ""};
    const std::string footer{
        " [" + state.syncStatus + "] " + state.statusText +
        " | Tab:View /:Filter s:Scrape r:Rename y:Sync" + mediaHints + " q:Quit"};
    screen.drawText(0U, static_cast<std::uint16_t>(rows - 1U), footer);
}

} // namespace tfm::tui
