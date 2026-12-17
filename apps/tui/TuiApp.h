/// @file TuiApp.h
/// @brief Interactive TUI event loop over injectable ITerminal and VirtualScreen.
#pragma once

#include <cstddef>
#include <cstdint>

#include <vector>

#include "DiskUsageTree.h"
#include "ExactDuplicateFinder.h"
#include "ITerminal.h"
#include "MediaDuplicateFinder.h"
#include "MediaEntities.h"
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

    /// @brief Populate the Duplicates tab from an ExactDupReport.
    /// @param[in] report Completed exact byte-by-byte duplicate report.
    void loadExactDuplicates(const tfm::file::ExactDupReport& report);

    /// @brief Populate the Duplicates tab from a MediaDupReport.
    /// @param[in] report Completed perceptual/metadata media duplicate report.
    void loadMediaDuplicates(const tfm::media::MediaDupReport& report);

    /// @brief Populate the Storage tab with ncdu-style proportional disk-usage bars.
    /// @param[in] tree Populated DiskUsageTree.
    /// @param[in] rootIdx Active directory node index (0 for root).
    void loadDiskUsage(const tfm::file::DiskUsageTree& tree, std::uint32_t rootIdx = 0U);

    /// @brief Populate the Movies tab with titles, badges, and full probed TechInfo lines.
    /// @param[in] movies Movie entities to display.
    void loadMovies(const std::vector<tfm::media::Movie>& movies);

    /// @brief Populate the Music tab with songs, audio badges, and probed TechInfo lines.
    /// @param[in] songs Song entities to display.
    void loadSongs(const std::vector<tfm::media::Song>& songs);

private:
    void executePendingAction();

    ITerminal& terminal_;
    TuiState state_{};
    VirtualScreen screen_{80U, 24U};
};

} // namespace tfm::tui
