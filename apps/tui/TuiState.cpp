/// @file TuiState.cpp
/// @brief Implementation of deterministic TuiController keyboard state machine.
#include "TuiState.h"

#include <cstddef>
#include <cstdint>

#include <string_view>
#include <string>
#include <vector>

#include "AsciiUtils.h"

namespace tfm::tui {

namespace {

[[nodiscard]] bool containsIgnoreCase(std::string_view haystack,
                                      std::string_view needle) noexcept {
    if (needle.empty()) {
        return true;
    }
    if (needle.size() > haystack.size()) {
        return false;
    }
    for (std::size_t i{0U}; i + needle.size() <= haystack.size(); ++i) {
        bool match{true};
        for (std::size_t j{0U}; j < needle.size(); ++j) {
            if (tfm::file::toLowerAscii(haystack[i + j]) !=
                tfm::file::toLowerAscii(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

void clampSelection(TuiState& state) {
    const std::vector<std::size_t> vis{TuiController::visibleIndices(state)};
    if (vis.empty()) {
        state.selectedIdx = 0U;
    } else if (state.selectedIdx >= vis.size()) {
        state.selectedIdx = vis.size() - 1U;
    }
}

void handleFilterKey(TuiState& state, const KeyEvent& ev) {
    if ((ev.kind == KeyKind::Escape) || (ev.kind == KeyKind::Enter)) {
        state.modal = TuiModalKind::None;
        state.statusText = state.filterText.empty()
            ? "Filter cleared"
            : ("Filter: " + state.filterText);
        clampSelection(state);
        state.pendingAction = TuiPendingAction::ApplyFilter;
        return;
    }
    if (ev.kind == KeyKind::Backspace) {
        if (!state.filterText.empty()) {
            state.filterText.pop_back();
            clampSelection(state);
        }
        return;
    }
    if ((ev.kind == KeyKind::Char) && (ev.ch >= 32) && (ev.ch <= 126)) {
        if (state.filterText.size() < 128U) {
            state.filterText.push_back(ev.ch);
            clampSelection(state);
        }
    }
}

void handleAddSourceKey(TuiState& state, const KeyEvent& ev) {
    if (ev.kind == KeyKind::Escape) {
        state.modal = TuiModalKind::DataSources;
        state.statusText = "Add source cancelled";
        return;
    }
    if (ev.kind == KeyKind::Tab) {
        const std::uint8_t next{
            static_cast<std::uint8_t>((static_cast<std::uint8_t>(state.inputKind) + 1U) % 4U)};
        state.inputKind = static_cast<tfm::media::DataSourceKind>(next);
        return;
    }
    if (ev.kind == KeyKind::Backspace) {
        if (!state.inputPath.empty()) {
            state.inputPath.pop_back();
        }
        return;
    }
    if (ev.kind == KeyKind::Enter) {
        state.pendingAction = TuiPendingAction::AddSource;
        state.modal = TuiModalKind::DataSources;
        return;
    }
    if ((ev.kind == KeyKind::Char) && (ev.ch >= 32) && (ev.ch <= 126)) {
        if (state.inputPath.size() < 256U) {
            state.inputPath.push_back(ev.ch);
        }
    }
}

void handleDataSourcesKey(TuiState& state, const KeyEvent& ev) {
    if (ev.kind == KeyKind::Escape) {
        state.modal = TuiModalKind::None;
        state.statusText = "Ready";
        return;
    }
    if ((ev.kind == KeyKind::Up) && (state.modalIdx > 0U)) {
        --state.modalIdx;
        return;
    }
    if ((ev.kind == KeyKind::Down) && (state.modalIdx + 1U < state.sourceLines.size())) {
        ++state.modalIdx;
        return;
    }
    if (ev.kind == KeyKind::Enter) {
        state.modal = TuiModalKind::None;
        state.pendingAction = TuiPendingAction::ScanAllSources;
        state.statusText = "Scanning enabled sources...";
        return;
    }
    if (ev.kind == KeyKind::Backspace) {
        if (!state.sourceLines.empty() && (state.modalIdx < state.sourceLines.size())) {
            state.actionIndex = state.modalIdx;
            state.pendingAction = TuiPendingAction::RemoveSource;
        }
        return;
    }
    if (ev.kind != KeyKind::Char) {
        return;
    }
    const char low{tfm::file::toLowerAscii(ev.ch)};
    if (low == 'a') {
        state.modal = TuiModalKind::AddSource;
        state.inputPath.clear();
        state.inputKind = tfm::media::DataSourceKind::GenericFiles;
        state.statusText = "Add source (Tab:Kind Enter:Add Esc:Back)";
    } else if (ev.ch == ' ') {
        if (!state.sourceLines.empty() && (state.modalIdx < state.sourceLines.size())) {
            state.actionIndex = state.modalIdx;
            state.pendingAction = TuiPendingAction::ToggleSource;
        }
    } else if (low == 'd') {
        if (!state.sourceLines.empty() && (state.modalIdx < state.sourceLines.size())) {
            state.actionIndex = state.modalIdx;
            state.pendingAction = TuiPendingAction::RemoveSource;
        }
    }
}

void refreshScrapeSearchLines(TuiState& state) {
    state.modalLines = {
        "Provider (Tab): " + state.scrapeProvider,
        "Query: " + state.scrapeQuery + "_",
        "Enter=Search  Tab=Provider  Esc=Cancel"
    };
    state.modalIdx = 1U;
}

void updateScrapeFieldPrefix(TuiState& state, std::size_t idx) {
    if ((idx >= state.modalLines.size()) || (idx >= state.scrapeFieldChecked.size())) {
        return;
    }
    std::string& line{state.modalLines[idx]};
    if (line.size() >= 4U && line[0U] == '[' && line[2U] == ']') {
        line[1U] = (state.scrapeFieldChecked[idx] != 0U) ? 'x' : ' ';
    }
}

void handleScrapeModalKey(TuiState& state, const KeyEvent& ev) {
    if (ev.kind == KeyKind::Escape) {
        state.modal = TuiModalKind::None;
        state.statusText = "Cancelled";
        return;
    }

    if (state.scrapeStage == TuiScrapeStage::Search) {
        if (ev.kind == KeyKind::Enter) {
            state.pendingAction = TuiPendingAction::ScrapeSearch;
            state.statusText = "Searching " + state.scrapeProvider + "...";
            return;
        }
        if (ev.kind == KeyKind::Tab) {
            if (!state.scrapeProviders.empty()) {
                state.scrapeProviderIdx = (state.scrapeProviderIdx + 1U) % state.scrapeProviders.size();
                state.scrapeProvider = state.scrapeProviders[state.scrapeProviderIdx];
            }
            refreshScrapeSearchLines(state);
            return;
        }
        if (ev.kind == KeyKind::Backspace) {
            if (!state.scrapeQuery.empty()) {
                state.scrapeQuery.pop_back();
            }
            refreshScrapeSearchLines(state);
            return;
        }
        if ((ev.kind == KeyKind::Char) && (ev.ch >= 0x20) && (ev.ch <= 0x7E) &&
            (state.scrapeQuery.size() < 128U)) {
            state.scrapeQuery.push_back(ev.ch);
            refreshScrapeSearchLines(state);
        }
        return;
    }

    if (state.scrapeStage == TuiScrapeStage::Candidates) {
        if ((ev.kind == KeyKind::Up) && (state.modalIdx > 0U)) {
            --state.modalIdx;
            return;
        }
        if ((ev.kind == KeyKind::Down) && (state.modalIdx + 1U < state.modalLines.size())) {
            ++state.modalIdx;
            return;
        }
        if (ev.kind == KeyKind::Backspace) {
            state.scrapeStage = TuiScrapeStage::Search;
            refreshScrapeSearchLines(state);
            return;
        }
        if (ev.kind == KeyKind::Enter) {
            state.actionIndex = state.modalIdx;
            state.pendingAction = TuiPendingAction::ScrapeFetch;
            state.statusText = "Fetching candidate details...";
        }
        return;
    }

    // Stage 3: Fields checklist.
    if ((ev.kind == KeyKind::Up) && (state.modalIdx > 0U)) {
        --state.modalIdx;
        return;
    }
    if ((ev.kind == KeyKind::Down) && (state.modalIdx + 1U < state.modalLines.size())) {
        ++state.modalIdx;
        return;
    }
    if (ev.kind == KeyKind::Backspace) {
        state.scrapeStage = TuiScrapeStage::Candidates;
        state.modalIdx = 0U;
        return;
    }
    if (ev.kind == KeyKind::Enter) {
        state.pendingAction = TuiPendingAction::ScrapeApply;
        state.statusText = "Applying scraped fields...";
        return;
    }
    if (ev.kind != KeyKind::Char) {
        return;
    }
    if (ev.ch == ' ') {
        if (state.modalIdx < state.scrapeFieldChecked.size()) {
            state.scrapeFieldChecked[state.modalIdx] =
                (state.scrapeFieldChecked[state.modalIdx] == 0U) ? 1U : 0U;
            updateScrapeFieldPrefix(state, state.modalIdx);
        }
        return;
    }
    const char low{tfm::file::toLowerAscii(ev.ch)};
    if (low == 'o') {
        state.scrapeOverwriteMode =
            (state.scrapeOverwriteMode == tfm::scraper::OverwriteMode::OverwriteAll)
                ? tfm::scraper::OverwriteMode::FillEmptyOnly
                : tfm::scraper::OverwriteMode::OverwriteAll;
        state.statusText =
            (state.scrapeOverwriteMode == tfm::scraper::OverwriteMode::OverwriteAll)
                ? "Mode: Overwrite selected fields (Space:Toggle Enter:Apply)"
                : "Mode: Fill empty fields only (Space:Toggle Enter:Apply)";
    } else if (low == 'a') {
        for (std::size_t i{0U}; i < state.scrapeFieldChecked.size(); ++i) {
            state.scrapeFieldChecked[i] = 1U;
            updateScrapeFieldPrefix(state, i);
        }
    } else if (low == 'n') {
        for (std::size_t i{0U}; i < state.scrapeFieldChecked.size(); ++i) {
            state.scrapeFieldChecked[i] = 0U;
            updateScrapeFieldPrefix(state, i);
        }
    }
}

void refreshExportLines(TuiState& state) {
    const char* fmtName{"CSV"};
    if (state.exportFormat == tfm::media::ExportFormat::Html) {
        fmtName = "HTML";
    } else if (state.exportFormat == tfm::media::ExportFormat::Markdown) {
        fmtName = "Markdown";
    } else if (state.exportFormat == tfm::media::ExportFormat::Json) {
        fmtName = "JSON";
    }
    state.modalLines = {
        std::string{"Format (Tab): "} + fmtName,
        "Output: " + state.exportPath + "_",
        "Enter=Export  Tab=Format  Esc=Cancel"
    };
    state.modalIdx = 1U;
}

void refreshBulkLines(TuiState& state) {
    const char* watchLabel{"NoChange"};
    if (state.bulkWatchedMode == 1U) {
        watchLabel = "MarkWatched";
    } else if (state.bulkWatchedMode == 2U) {
        watchLabel = "MarkUnwatched";
    }
    state.modalLines = {
        std::string{"Watched (Tab): "} + watchLabel,
        "Add Tag/Genre: " + state.bulkTagInput + "_",
        "Enter=Apply  Tab=Watched  Esc=Cancel"
    };
    state.modalIdx = 1U;
}

void handleModalKey(TuiState& state, const KeyEvent& ev) {
    if (state.modal == TuiModalKind::ScrapePicker) {
        handleScrapeModalKey(state, ev);
        return;
    }
    if (state.modal == TuiModalKind::ExportCatalog) {
        if (ev.kind == KeyKind::Escape) {
            state.modal = TuiModalKind::None;
            state.statusText = "Cancelled";
            return;
        }
        if (ev.kind == KeyKind::Tab) {
            const std::uint8_t next{
                static_cast<std::uint8_t>((static_cast<std::uint8_t>(state.exportFormat) + 1U) % 4U)};
            state.exportFormat = static_cast<tfm::media::ExportFormat>(next);
            refreshExportLines(state);
            return;
        }
        if (ev.kind == KeyKind::Backspace) {
            if (!state.exportPath.empty()) {
                state.exportPath.pop_back();
            }
            refreshExportLines(state);
            return;
        }
        if (ev.kind == KeyKind::Enter) {
            state.modal = TuiModalKind::None;
            state.pendingAction = TuiPendingAction::ExportRun;
            return;
        }
        if ((ev.kind == KeyKind::Char) && (ev.ch >= 0x20) && (ev.ch <= 0x7E) &&
            (state.exportPath.size() < 256U)) {
            state.exportPath.push_back(ev.ch);
            refreshExportLines(state);
        }
        return;
    }
    if (state.modal == TuiModalKind::BulkEdit) {
        if (ev.kind == KeyKind::Escape) {
            state.modal = TuiModalKind::None;
            state.statusText = "Cancelled";
            return;
        }
        if (ev.kind == KeyKind::Tab) {
            state.bulkWatchedMode = static_cast<std::uint8_t>((state.bulkWatchedMode + 1U) % 3U);
            refreshBulkLines(state);
            return;
        }
        if (ev.kind == KeyKind::Backspace) {
            if (!state.bulkTagInput.empty()) {
                state.bulkTagInput.pop_back();
            }
            refreshBulkLines(state);
            return;
        }
        if (ev.kind == KeyKind::Enter) {
            state.modal = TuiModalKind::None;
            state.pendingAction = TuiPendingAction::BulkApply;
            return;
        }
        if ((ev.kind == KeyKind::Char) && (ev.ch >= 0x20) && (ev.ch <= 0x7E) &&
            (state.bulkTagInput.size() < 64U)) {
            state.bulkTagInput.push_back(ev.ch);
            refreshBulkLines(state);
        }
        return;
    }
    if (state.modal == TuiModalKind::ConfirmDelete) {
        if (ev.kind == KeyKind::Escape) {
            state.modal = TuiModalKind::None;
            state.statusText = "Delete cancelled";
            return;
        }
        if ((ev.kind == KeyKind::Enter) ||
            ((ev.kind == KeyKind::Char) && (tfm::file::toLowerAscii(ev.ch) == 'y'))) {
            state.modal = TuiModalKind::None;
            state.pendingAction = TuiPendingAction::DeleteDups;
            return;
        }
        if ((ev.kind == KeyKind::Char) && (tfm::file::toLowerAscii(ev.ch) == 'n')) {
            state.modal = TuiModalKind::None;
            state.statusText = "Delete cancelled";
        }
        return;
    }
    if (state.modal == TuiModalKind::NfoView) {
        if (ev.kind == KeyKind::Escape || ev.kind == KeyKind::Enter) {
            state.modal = TuiModalKind::None;
            return;
        }
        if (ev.kind == KeyKind::Tab) {
            const std::uint8_t next{
                static_cast<std::uint8_t>((static_cast<std::uint8_t>(state.nfoDialect) + 1U) % 5U)};
            state.nfoDialect = static_cast<tfm::media::NfoDialect>(next);
            state.pendingAction = TuiPendingAction::NfoLoad;
            return;
        }
        if ((ev.kind == KeyKind::Char) && (tfm::file::toLowerAscii(ev.ch) == 'w')) {
            state.pendingAction = TuiPendingAction::NfoWrite;
            return;
        }
        if ((ev.kind == KeyKind::Up) && (state.modalIdx > 0U)) {
            --state.modalIdx;
        } else if ((ev.kind == KeyKind::Down) && (state.modalIdx + 1U < state.modalLines.size())) {
            ++state.modalIdx;
        }
        return;
    }
    if (state.modal == TuiModalKind::Doctor) {
        if (ev.kind == KeyKind::Escape || ev.kind == KeyKind::Enter) {
            state.modal = TuiModalKind::None;
        } else if ((ev.kind == KeyKind::Char) && (ev.ch == 'r')) {
            state.pendingAction = TuiPendingAction::RecoverRollback;
        } else if ((ev.kind == KeyKind::Char) && (ev.ch == 'R')) {
            state.pendingAction = TuiPendingAction::RecoverResume;
        } else if ((ev.kind == KeyKind::Char) && (tfm::file::toLowerAscii(ev.ch) == 'c')) {
            state.pendingAction = TuiPendingAction::CleanTempFiles;
        }
        return;
    }
    if ((state.modal == TuiModalKind::SubtitlePicker) &&
        (ev.kind == KeyKind::Char) && (ev.ch == 'G')) {
        state.modal = TuiModalKind::None;
        state.pendingAction = TuiPendingAction::SubGenerate;
        return;
    }
    if ((state.modal == TuiModalKind::ConflictResolver) &&
        (ev.kind == KeyKind::Char) && (ev.ch == ' ')) {
        if (state.modalIdx < state.syncRowSkipped.size()) {
            state.syncRowSkipped[state.modalIdx] =
                (state.syncRowSkipped[state.modalIdx] == 0U) ? 1U : 0U;
            if (state.modalIdx < state.modalLines.size() && state.modalLines[state.modalIdx].size() >= 4U) {
                state.modalLines[state.modalIdx][1U] =
                    (state.syncRowSkipped[state.modalIdx] != 0U) ? 'S' : 'x';
            }
        }
        return;
    }
    if (ev.kind == KeyKind::Escape) {
        state.modal = TuiModalKind::None;
        state.statusText = "Cancelled";
        return;
    }
    if ((ev.kind == KeyKind::Up) && (state.modalIdx > 0U)) {
        --state.modalIdx;
        return;
    }
    if ((ev.kind == KeyKind::Down) && (state.modalIdx + 1U < state.modalLines.size())) {
        ++state.modalIdx;
        return;
    }
    if (ev.kind == KeyKind::Enter) {
        if (state.modal == TuiModalKind::RenamePreview) {
            state.pendingAction = TuiPendingAction::RenameApply;
            state.statusText = "Rename applied";
        } else if (state.modal == TuiModalKind::ScrapePicker) {
            state.statusText = "Scrape candidate selected";
        } else if (state.modal == TuiModalKind::ConflictResolver) {
            state.actionIndex = state.modalIdx;
            state.pendingAction = TuiPendingAction::SyncApply;
            state.statusText = "Conflict policy applied";
        } else if (state.modal == TuiModalKind::SubtitlePicker) {
            state.actionIndex = state.modalIdx;
            state.pendingAction = TuiPendingAction::SubDownload;
            state.statusText = "Subtitle candidate selected";
        } else if (state.modal == TuiModalKind::ArtworkPicker) {
            state.actionIndex = state.modalIdx;
            state.pendingAction = TuiPendingAction::ArtSave;
            state.statusText = "Artwork/trailer candidate selected";
        } else if (state.modal == TuiModalKind::ScanSettings) {
            if (state.modalIdx == 0U) {
                state.scanSettings.compareVariant = tfm::file::CompareVariant::FileTimeAndSize;
                state.statusText = "Scan compare: Time+Size";
            } else if (state.modalIdx == 1U) {
                state.scanSettings.compareVariant = tfm::file::CompareVariant::FileSize;
                state.statusText = "Scan compare: Size";
            } else if (state.modalIdx == 2U) {
                state.scanSettings.compareVariant = tfm::file::CompareVariant::FileContent;
                state.statusText = "Scan compare: Content";
            } else if (state.modalIdx == 3U) {
                state.scanSettings.concurrencyMode = tfm::file::ConcurrencyMode::AutoByDevice;
                state.statusText = "Scan threads: AutoByDevice";
            } else if (state.modalIdx == 4U) {
                state.scanSettings.concurrencyMode = tfm::file::ConcurrencyMode::Fixed;
                state.statusText = "Scan threads: Fixed";
            } else if (state.modalIdx == 5U) {
                state.mediaScanSettings.probeMediaOnScan = !state.mediaScanSettings.probeMediaOnScan;
                state.statusText = state.mediaScanSettings.probeMediaOnScan
                                       ? "Probe on scan: ON"
                                       : "Probe on scan: OFF";
            } else if (state.modalIdx == 6U) {
                const std::uint8_t next{static_cast<std::uint8_t>(
                    (static_cast<std::uint8_t>(state.nfoDialect) + 1U) % 5U)};
                state.nfoDialect = static_cast<tfm::media::NfoDialect>(next);
                state.statusText = "NFO dialect updated";
            } else if (state.modalIdx == 7U) {
                const std::uint8_t next{static_cast<std::uint8_t>(
                    (static_cast<std::uint8_t>(state.overwritePolicy) + 1U) % 3U)};
                state.overwritePolicy = static_cast<tfm::media::ScrapeOverwritePolicy>(next);
                const char* slug{"keep_existing"};
                if (state.overwritePolicy ==
                    tfm::media::ScrapeOverwritePolicy::OverwriteSelected) {
                    slug = "overwrite_selected";
                } else if (state.overwritePolicy ==
                           tfm::media::ScrapeOverwritePolicy::ForceOverwrite) {
                    slug = "force_overwrite";
                }
                state.statusText = std::string{"Overwrite policy: "} + slug;
            } else if (state.modalIdx == 8U) {
                static constexpr const char* kLangs[]{"en", "de", "fr", "es", "it", "ja", "el"};
                std::size_t nextIdx{0U};
                for (std::size_t i{0U}; i < 7U; ++i) {
                    if (state.scrapeLanguage == kLangs[i]) {
                        nextIdx = (i + 1U) % 7U;
                        break;
                    }
                }
                state.scrapeLanguage = kLangs[nextIdx];
                state.statusText = "Scrape language: " + state.scrapeLanguage;
            } else {
                state.pendingAction = TuiPendingAction::ShowScrapers;
                state.modal = TuiModalKind::None;
                return;
            }
            state.pendingAction = TuiPendingAction::SaveSettings;
        }
        state.modal = TuiModalKind::None;
    }
}

} // namespace

std::vector<std::size_t> TuiController::visibleIndices(const TuiState& state) {
    std::vector<std::size_t> out{};
    out.reserve(state.items.size());
    for (std::size_t i{0U}; i < state.items.size(); ++i) {
        if (state.items[i].tab != state.activeTab) {
            continue;
        }
        if (containsIgnoreCase(state.items[i].label, state.filterText) ||
            containsIgnoreCase(state.items[i].detail, state.filterText) ||
            containsIgnoreCase(state.items[i].badges, state.filterText)) {
            out.push_back(i);
        }
    }
    return out;
}

void TuiController::handleKey(TuiState& state, const KeyEvent& ev) {
    if (state.modal == TuiModalKind::FilterInput) {
        handleFilterKey(state, ev);
        return;
    }
    if (state.modal == TuiModalKind::AddSource) {
        handleAddSourceKey(state, ev);
        return;
    }
    if (state.modal == TuiModalKind::DataSources) {
        handleDataSourcesKey(state, ev);
        return;
    }
    if (state.modal == TuiModalKind::MovieSets) {
        if ((ev.kind == KeyKind::Escape) || (ev.kind == KeyKind::Enter)) {
            state.modal = TuiModalKind::None;
            state.statusText = "Ready";
        } else if ((ev.kind == KeyKind::Up) && (state.modalIdx > 0U)) {
            --state.modalIdx;
        } else if ((ev.kind == KeyKind::Down) && (state.modalIdx + 1U < state.modalLines.size())) {
            ++state.modalIdx;
        }
        return;
    }
    if (state.modal != TuiModalKind::None) {
        handleModalKey(state, ev);
        return;
    }

    if (ev.kind == KeyKind::Tab) {
        const std::uint8_t next{
            static_cast<std::uint8_t>((static_cast<std::uint8_t>(state.activeTab) + 1U) % 8U)};
        state.activeTab = static_cast<TuiTab>(next);
        state.selectedIdx = 0U;
        clampSelection(state);
        return;
    }

    if ((ev.kind == KeyKind::Up) && (state.selectedIdx > 0U)) {
        --state.selectedIdx;
        return;
    }
    if (ev.kind == KeyKind::Down) {
        const std::vector<std::size_t> vis{visibleIndices(state)};
        if (state.selectedIdx + 1U < vis.size()) {
            ++state.selectedIdx;
        }
        return;
    }
    if ((ev.kind == KeyKind::Enter) && (state.activeTab == TuiTab::Storage)) {
        state.actionIndex = state.selectedIdx;
        state.pendingAction = TuiPendingAction::DrillDownStorage;
        return;
    }
    if ((ev.kind == KeyKind::Backspace) && (state.activeTab == TuiTab::Storage)) {
        state.pendingAction = TuiPendingAction::DrillUpStorage;
        return;
    }

    if (ev.kind != KeyKind::Char) {
        return;
    }

    if ((ev.ch >= '1') && (ev.ch <= '8')) {
        const std::uint8_t tabIdx{static_cast<std::uint8_t>(ev.ch - '1')};
        state.activeTab = static_cast<TuiTab>(tabIdx);
        state.selectedIdx = 0U;
        clampSelection(state);
        return;
    }

    const char low{tfm::file::toLowerAscii(ev.ch)};
    if (low == 'q') {
        state.quitRequested = true;
    } else if (ev.ch == '/') {
        state.modal = TuiModalKind::FilterInput;
        state.statusText = "Filter mode (Enter/Esc to finish)";
    } else if (low == 'o') {
        state.modal = TuiModalKind::DataSources;
        if (!state.sourceLines.empty() && (state.modalIdx >= state.sourceLines.size())) {
            state.modalIdx = state.sourceLines.size() - 1U;
        } else if (state.sourceLines.empty()) {
            state.modalIdx = 0U;
        }
        state.statusText = "Sources: a:Add Space:Toggle d:Del Enter:Scan Esc:Close";
    } else if (ev.ch == 'R') {
        state.pendingAction = TuiPendingAction::ScanAllSources;
        state.statusText = "Scanning enabled sources...";
    } else if (low == 'v') {
        state.glyphMode = (state.glyphMode == TuiGlyphMode::Utf8) ? TuiGlyphMode::Ascii
                                                                  : TuiGlyphMode::Utf8;
        state.statusText =
            (state.glyphMode == TuiGlyphMode::Utf8) ? "UI mode: UTF-8" : "UI mode: ASCII";
    } else if (ev.ch == ' ') {
        if (state.activeTab == TuiTab::Duplicates) {
            if (state.selectedIdx < state.dupMarked.size()) {
                state.dupMarked[state.selectedIdx] =
                    (state.dupMarked[state.selectedIdx] == 0U) ? 1U : 0U;
                state.statusText = "Toggled duplicate deletion mark";
            }
        } else if ((state.activeTab == TuiTab::Movies) ||
                   (state.activeTab == TuiTab::TvShows) ||
                   (state.activeTab == TuiTab::Music)) {
            const std::vector<std::size_t> vis{visibleIndices(state)};
            if (state.multiSelected.size() < vis.size()) {
                state.multiSelected.resize(vis.size(), 0U);
            }
            if (state.selectedIdx < state.multiSelected.size()) {
                state.multiSelected[state.selectedIdx] =
                    (state.multiSelected[state.selectedIdx] == 0U) ? 1U : 0U;
                state.statusText = "Toggled selection";
            }
        }
    } else if (ev.ch == 'M') {
        state.modal = TuiModalKind::MovieSets;
        state.modalIdx = 0U;
        state.modalLines = {"Loading movie sets..."};
        state.pendingAction = TuiPendingAction::ListMovieSets;
        state.statusText = "Movie Sets (Up/Down:Browse Esc/Enter:Close)";
    } else if (ev.ch == 'S') {
        state.pendingAction = TuiPendingAction::ToggleApiServer;
    } else if ((low == 'x') && (state.activeTab == TuiTab::Duplicates)) {
        state.pendingAction = TuiPendingAction::ScanExactDups;
        state.statusText = "Scanning exact duplicates...";
    } else if ((low == 'm') && (state.activeTab == TuiTab::Duplicates)) {
        state.pendingAction = TuiPendingAction::ScanMediaDups;
        state.statusText = "Scanning perceptual media duplicates...";
    } else if ((low == 'd') && (state.activeTab == TuiTab::Duplicates)) {
        state.modal = TuiModalKind::ConfirmDelete;
        state.modalIdx = 0U;
        state.modalLines = {"Delete marked duplicate file(s)?", "y/Enter=Confirm  n/Esc=Cancel"};
    } else if ((low == 'k') && (state.activeTab == TuiTab::Tasks)) {
        state.pendingAction = TuiPendingAction::CancelTasks;
        state.statusText = "Cancelling active tasks...";
    } else if (low == 'b') {
        state.modal = TuiModalKind::BulkEdit;
        state.bulkWatchedMode = 0U;
        state.bulkTagInput.clear();
        refreshBulkLines(state);
        state.statusText = "Bulk Edit (Tab:Watched Enter:Apply Esc:Cancel)";
    } else if (low == 'e') {
        state.modal = TuiModalKind::ExportCatalog;
        refreshExportLines(state);
        state.statusText = "Export Catalog (Tab:Format Enter:Export Esc:Cancel)";
    } else if (low == 'p') {
        state.pendingAction = TuiPendingAction::ReprobeItem;
        state.statusText = "Probing selected media...";
    } else if (low == 'n') {
        state.modal = TuiModalKind::NfoView;
        state.modalIdx = 0U;
        state.modalLines = {"Loading NFO preview..."};
        state.pendingAction = TuiPendingAction::NfoLoad;
    } else if (low == 'w') {
        state.pendingAction = TuiPendingAction::ToggleAutoWatch;
    } else if (ev.ch == 'D') {
        state.modal = TuiModalKind::Doctor;
        state.modalIdx = 0U;
        state.modalLines = {"Checking external tools..."};
        state.pendingAction = TuiPendingAction::RunDoctor;
    } else if (low == 'r') {
        state.modal = TuiModalKind::RenamePreview;
        state.modalIdx = 0U;
        state.modalLines = {"Dry-run preview: Enter=Apply, Esc=Cancel"};
    } else if (low == 's') {
        state.modal = TuiModalKind::ScrapePicker;
        state.scrapeStage = TuiScrapeStage::Search;
        state.scrapeTargetRow = state.selectedIdx;
        state.scrapeQuery.clear();
        const std::vector<std::size_t> vis{TuiController::visibleIndices(state)};
        if (state.selectedIdx < vis.size()) {
            state.scrapeQuery = state.items[vis[state.selectedIdx]].label;
        }
        refreshScrapeSearchLines(state);
        state.statusText = "Scrape & Match (Tab:Provider Enter:Search Esc:Cancel)";
    } else if (low == 'y') {
        state.modal = TuiModalKind::ConflictResolver;
        state.modalIdx = 0U;
        state.modalLines = {"KeepBoth (safe default)", "LocalWins", "RemoteWins"};
    } else if (low == 'u') {
        state.modal = TuiModalKind::SubtitlePicker;
        state.modalIdx = 0U;
        state.modalLines = {
            "[HASH] [en] 4200 dl | Exact Hash Match (.srt)",
            "[NAME] [en] [HI] 850 dl | Title + S/E Fallback (.srt)"};
    } else if ((ev.ch == 'A') &&
               ((state.activeTab == TuiTab::Movies) || (state.activeTab == TuiTab::TvShows))) {
        state.pendingAction = TuiPendingAction::DetectAspect;
        state.statusText = "Detecting visual aspect ratio...";
    } else if ((low == 'g') &&
               ((state.activeTab == TuiTab::Movies) || (state.activeTab == TuiTab::TvShows))) {
        state.pendingAction = TuiPendingAction::GrabStill;
        state.statusText = "Grabbing video still...";
    } else if (low == 'a') {
        state.modal = TuiModalKind::ArtworkPicker;
        state.modalIdx = 0U;
        state.modalLines = {
            "[POSTER] 2000x3000 [en] TMDb -> poster.jpg",
            "[CLEARLOGO] 800x300 [en] Fanart.tv -> clearlogo.png",
            "[TRAILER] 1080p Official YouTube -> trailer.strm"};
    } else if (low == 'c') {
        state.modal = TuiModalKind::ScanSettings;
        state.modalIdx = 0U;
        const char* owSlug{"keep_existing"};
        if (state.overwritePolicy == tfm::media::ScrapeOverwritePolicy::OverwriteSelected) {
            owSlug = "overwrite_selected";
        } else if (state.overwritePolicy == tfm::media::ScrapeOverwritePolicy::ForceOverwrite) {
            owSlug = "force_overwrite";
        }
        state.modalLines = {
            "Compare: File Time and Size",
            "Compare: File Size Only",
            "Compare: File Content (SHA-256)",
            "Threads: Auto by Device",
            "Threads: Fixed",
            std::string{"Probe Media on Scan: "} +
                (state.mediaScanSettings.probeMediaOnScan ? "ON" : "OFF"),
            "Cycle NFO Dialect (Kodi17/Kodi16/Jellyfin/Plex/MediaPortal)",
            std::string{"Cycle Overwrite Policy: "} + owSlug,
            "Cycle Scrape Language: " + state.scrapeLanguage,
            "Provider Config Summary (read-only)"};
    }
}

} // namespace tfm::tui
