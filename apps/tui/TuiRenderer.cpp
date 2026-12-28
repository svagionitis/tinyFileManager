/// @file TuiRenderer.cpp
/// @brief Implementation of split-pane TuiRenderer over VirtualScreen.
#include "TuiRenderer.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "TuiState.h"
#include "UtfSymbols.h"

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
        case TuiModalKind::DataSources:
            return "Scan Data Sources";
        case TuiModalKind::AddSource:
            return "Add Scan Data Source";
        case TuiModalKind::BulkEdit:
            return "Bulk Metadata Editor";
        case TuiModalKind::ExportCatalog:
            return "Export Catalog";
        case TuiModalKind::NfoView:
            return "NFO Preview & Convert (Tab:Dialect w:Write)";
        case TuiModalKind::Doctor:
            return "External Tool Diagnostics";
        case TuiModalKind::ConfirmDelete:
            return "Confirm Duplicate Delete";
        case TuiModalKind::MovieSets:
            return "Movie Sets";
        case TuiModalKind::None:
            return "";
    }
    return "";
}

[[nodiscard]] std::string_view sourceKindLabel(tfm::media::DataSourceKind kind) noexcept {
    switch (kind) {
        case tfm::media::DataSourceKind::GenericFiles:
            return "Files";
        case tfm::media::DataSourceKind::Movies:
            return "Movies";
        case tfm::media::DataSourceKind::TvShows:
            return "TV Shows";
        case tfm::media::DataSourceKind::Music:
            return "Music";
    }
    return "Files";
}

} // namespace

void TuiRenderer::render(const TuiState& state, VirtualScreen& screen) {
    screen.setGlyphMode(state.glyphMode);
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
            tabs.push_back(' ');
            if (state.glyphMode == TuiGlyphMode::Utf8) {
                tabs.append(symbols::tabGlyph(t, state.glyphMode));
            }
            tabs.push_back('[');
            tabs.append(tabLabel(cur));
            tabs.push_back(']');
        } else {
            tabs.push_back(' ');
            tabs.append(tabLabel(cur));
            tabs.push_back(' ');
        }
    }
    screen.drawText(0U, 0U, tabs);

    // Split body panes (rows 1 .. rows - 2, or rows - 3 when progress bar is visible).
    const bool showProgress{(state.activeTaskCount > 0U) && (rows >= 7U)};
    const std::uint16_t bottomReserved{
        showProgress ? static_cast<std::uint16_t>(3U) : static_cast<std::uint16_t>(2U)};
    const std::uint16_t bodyHeight{static_cast<std::uint16_t>(rows - bottomReserved)};
    const std::uint16_t leftW{static_cast<std::uint16_t>(cols / 2U)};
    const std::uint16_t rightW{static_cast<std::uint16_t>(cols - leftW)};

    screen.drawBox(0U, 1U, leftW, bodyHeight, tabLabel(state.activeTab));
    screen.drawBox(leftW, 1U, rightW, bodyHeight, "Inspector");

    const std::vector<std::size_t> visible{TuiController::visibleIndices(state)};
    const std::size_t maxRows{(bodyHeight > 2U) ? static_cast<std::size_t>(bodyHeight - 2U) : 0U};

    const std::string cursor{symbols::cursorPrefix(state.glyphMode)};
    for (std::size_t row{0U}; (row < visible.size()) && (row < maxRows); ++row) {
        const TuiItem& item{state.items[visible[row]]};
        const std::string line{(row == state.selectedIdx ? cursor : std::string{"  "}) +
                               item.label};
        screen.drawText(2U, static_cast<std::uint16_t>(2U + row), line);
    }

    if (!visible.empty() && (state.selectedIdx < visible.size())) {
        const TuiItem& sel{state.items[visible[state.selectedIdx]]};
        const std::uint16_t inspX{static_cast<std::uint16_t>(leftW + 2U)};
        const std::size_t maxInspCols{(rightW > 3U) ? static_cast<std::size_t>(rightW - 3U) : 0U};
        const std::uint16_t maxInspRow{static_cast<std::uint16_t>(bodyHeight)};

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
        std::uint16_t modH{static_cast<std::uint16_t>(rows > 8U ? 7U : rows - 2U)};
        if (((state.modal == TuiModalKind::DataSources) ||
             (state.modal == TuiModalKind::NfoView) ||
             (state.modal == TuiModalKind::Doctor) ||
             (state.modal == TuiModalKind::ScrapePicker) ||
             (state.modal == TuiModalKind::ScanSettings)) &&
            (rows > 10U)) {
            const std::uint16_t maxH{static_cast<std::uint16_t>(rows - 4U)};
            modH = (maxH < 12U) ? maxH : 12U;
        }
        const std::uint16_t modX{static_cast<std::uint16_t>((cols - modW) / 2U)};
        const std::uint16_t modY{static_cast<std::uint16_t>((rows - modH) / 2U)};
        screen.drawBox(modX, modY, modW, modH, modalTitle(state.modal));

        if (state.modal == TuiModalKind::FilterInput) {
            screen.drawText(static_cast<std::uint16_t>(modX + 2U),
                            static_cast<std::uint16_t>(modY + 2U),
                            "/" + state.filterText + "_");
            if (modH > 5U) {
                screen.drawText(static_cast<std::uint16_t>(modX + 2U),
                                static_cast<std::uint16_t>(modY + 4U),
                                "genre: tag: cert: studio: source: set: missing:trailer");
            }
        } else if (state.modal == TuiModalKind::AddSource) {
            screen.drawText(static_cast<std::uint16_t>(modX + 2U),
                            static_cast<std::uint16_t>(modY + 2U),
                            "Path: " + state.inputPath + "_");
            std::string kindLine{"Kind: ["};
            kindLine.append(sourceKindLabel(state.inputKind));
            kindLine.append("] (Tab to switch)");
            screen.drawText(static_cast<std::uint16_t>(modX + 2U),
                            static_cast<std::uint16_t>(modY + 3U),
                            kindLine);
            if (modH > 5U) {
                screen.drawText(static_cast<std::uint16_t>(modX + 2U),
                                static_cast<std::uint16_t>(modY + modH - 2U),
                                "Enter:Add  Esc:Back");
            }
        } else if (state.modal == TuiModalKind::DataSources) {
            if (state.sourceLines.empty()) {
                screen.drawText(static_cast<std::uint16_t>(modX + 2U),
                                static_cast<std::uint16_t>(modY + 2U),
                                "(No sources configured - press 'a' to add)");
            } else {
                const std::size_t maxSrcRows{
                    (modH > 4U) ? static_cast<std::size_t>(modH - 3U) : 1U};
                for (std::size_t i{0U};
                     (i < state.sourceLines.size()) && (i < maxSrcRows);
                     ++i) {
                    const std::string line{
                        (i == state.modalIdx ? "> " : "  ") + state.sourceLines[i]};
                    screen.drawText(static_cast<std::uint16_t>(modX + 2U),
                                    static_cast<std::uint16_t>(modY + 1U + i),
                                    line);
                }
            }
            if (modH > 3U) {
                screen.drawText(static_cast<std::uint16_t>(modX + 2U),
                                static_cast<std::uint16_t>(modY + modH - 2U),
                                "a:Add Space:Toggle d:Del Enter:Scan Esc:Close");
            }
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

    // Live task progress bar row above status bar when background jobs are active.
    if (showProgress) {
        const bool isUtf8{state.glyphMode == TuiGlyphMode::Utf8};
        const std::string_view spin{symbols::spinnerFrame(state.glyphMode, state.spinnerTick)};
        std::string bar{};
        std::string pctText{};
        if (state.activeTaskPercent < 0) {
            bar = isUtf8 ? "\xE2\x94\x81\xE2\x94\x81\xE2\x94\x81\xE2\x95\xB8      "
                         : "<===>     ";
            pctText = "...";
        } else {
            const int clamped{(state.activeTaskPercent > 100) ? 100 : state.activeTaskPercent};
            const double ratio{static_cast<double>(clamped) / 100.0};
            bar = isUtf8 ? symbols::renderProgressBar(ratio, 10U)
                         : symbols::renderAsciiBar(ratio, 10U);
            pctText = std::to_string(clamped) + "%";
        }
        const std::string taskWord{(state.activeTaskCount == 1U) ? "task" : "tasks"};
        std::string progLine{" "};
        progLine.append(spin);
        progLine.append(" [");
        progLine.append(bar);
        progLine.append("] ");
        progLine.append(pctText);
        progLine.append(" (");
        progLine.append(std::to_string(state.activeTaskCount));
        progLine.push_back(' ');
        progLine.append(taskWord);
        progLine.push_back(')');
        if (!state.activeTaskLabel.empty()) {
            progLine.append(" " + state.activeTaskLabel);
        }
        screen.drawText(0U, static_cast<std::uint16_t>(rows - 2U), progLine);
    }

    // Bottom status bar.
    const bool isVideoTab{
        (state.activeTab == TuiTab::Movies) || (state.activeTab == TuiTab::TvShows)};
    std::string ctxHints{};
    if (isVideoTab) {
        ctxHints = " A:Aspect G:Still";
    } else if (state.activeTab == TuiTab::Duplicates) {
        ctxHints = " x:ScanDups";
    } else if (state.activeTab == TuiTab::Storage) {
        ctxHints = " Enter:In Bksp:Up";
    } else if (state.activeTab == TuiTab::Tasks) {
        ctxHints = " k:Cancel";
    }
    const std::string footer{
        " [" + state.syncStatus + "] " + state.statusText +
        " | Tab:View o:Sources R:Scan /:Filter" + ctxHints + " q:Quit"};
    screen.drawText(0U, static_cast<std::uint16_t>(rows - 1U), footer);
}

} // namespace tfm::tui
