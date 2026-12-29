/// @file TuiApp.h
/// @brief Interactive TUI event loop over injectable ITerminal and VirtualScreen.
#pragma once

#include <cstddef>
#include <cstdint>

#include <atomic>
#include <string>
#include <vector>

#include "DiskUsageTree.h"
#include "ExactDuplicateFinder.h"
#include "FileScanner.h"
#include "FolderWatchService.h"
#include "MatchPinStore.h"
#include "IFileSystem.h"
#include "IHttpClient.h"
#include "ITerminal.h"
#include "MediaDuplicateFinder.h"
#include "MediaEntities.h"
#include "OsFileWatcher.h"
#include "ScraperTypes.h"
#include "SyncTypes.h"
#include "TaskTracker.h"
#include "TuiActions.h"
#include "TuiTypes.h"
#include "VirtualScreen.h"

namespace tfm::media {
class LibraryWorkspace;
} // namespace tfm::media

namespace tfm::scraper {
class ScraperRegistry;
} // namespace tfm::scraper

namespace tfm::tui {

/// @class TuiApp
/// @brief Runs the interactive tfm-tui event loop over any ITerminal seam.
class TuiApp final {
public:
    /// @brief Construct a TuiApp bound to an ITerminal seam and initial TuiState.
    /// @param[in] terminal Non-owning reference to ITerminal.
    /// @param[in] initialState Starting UI state.
    TuiApp(ITerminal& terminal, TuiState initialState);

    /// @brief Construct a TuiApp bound to an ITerminal seam, initial TuiState, and LibraryWorkspace.
    /// @param[in] terminal Non-owning reference to ITerminal.
    /// @param[in] initialState Starting UI state.
    /// @param[in] workspace Optional non-owning pointer to LibraryWorkspace for live multi-source sync.
    TuiApp(ITerminal& terminal, TuiState initialState, tfm::media::LibraryWorkspace* workspace);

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

    /// @brief Populate the Files tab from scanned file entries.
    /// @param[in] entries Scanned file entries across configured sources.
    void loadFiles(const std::vector<tfm::file::ScannedEntry>& entries);

    /// @brief Populate the Movies tab with titles, badges, and full probed TechInfo lines.
    /// @param[in] movies Movie entities to display.
    void loadMovies(const std::vector<tfm::media::Movie>& movies);

    /// @brief Populate the TV Shows tab with show titles, season/episode counts, and details.
    /// @param[in] shows TV show entities to display.
    void loadTvShows(const std::vector<tfm::media::TvShow>& shows);

    /// @brief Populate the Music tab with songs, audio badges, and probed TechInfo lines.
    /// @param[in] songs Song entities to display.
    void loadSongs(const std::vector<tfm::media::Song>& songs);

    /// @brief Populate the Tasks tab from TaskTracker snapshots.
    /// @param[in] tasks Ordered TaskInfo records.
    void loadTasks(const std::vector<tfm::file::TaskInfo>& tasks);

    /// @brief Inject an optional non-owning ScraperRegistry for interactive ScrapePicker modals.
    /// @param[in] registry Registry pointer (nullptr disables network scraping).
    void setScraperRegistry(tfm::scraper::ScraperRegistry* registry);

    /// @brief Inject an optional non-owning IFileSystem seam (defaults to LocalFileSystem).
    void setFileSystem(tfm::file::IFileSystem* fs) noexcept { actionCtx_.fs = fs; }

    /// @brief Inject an optional non-owning IHttpClient seam for artwork downloads.
    void setHttpClient(tfm::scraper::IHttpClient* http) noexcept { actionCtx_.http = http; }

    /// @brief Inject an optional non-owning ResponseCache seam (nullptr disables caching).
    void setResponseCache(tfm::scraper::ResponseCache* cache) noexcept {
        actionCtx_.responseCache = cache;
    }

    /// @brief Configure local and remote directories for interactive Sync tab & modal.
    void setSyncRoots(std::string localDir,
                      std::string remoteDir,
                      tfm::sync::SyncVariant variant = tfm::sync::SyncVariant::TwoWay,
                      tfm::sync::ConflictPolicy policy = tfm::sync::ConflictPolicy::ManualQueue);

private:
    void executePendingAction();
    void executeScrapeAction(TuiPendingAction action);
    void executeParityAction(TuiPendingAction action);
    void toggleAutoWatch();
    void executeWorkspaceAction(TuiPendingAction action);
    void syncWorkspace();
    void refreshAllTabs();

    ITerminal& terminal_;
    TuiState state_{};
    VirtualScreen screen_{80U, 24U};
    tfm::media::LibraryWorkspace* workspace_{nullptr};
    tfm::scraper::ScraperRegistry* scraperRegistry_{nullptr};
    tfm::scraper::MatchPinStore matchPinStore_{};
    TuiActionContext actionCtx_{};
    std::vector<tfm::scraper::SearchResult> scrapeCandidates_{};
    tfm::media::Movie scrapeMovie_{};
    tfm::media::TvShow scrapeShow_{};
    tfm::media::Song scrapeSong_{};
    std::atomic<bool> autoWatchDirty_{false};
    tfm::file::OsFileWatcher osWatcher_{};
    tfm::file::FolderWatchService watchService_{osWatcher_};
};

} // namespace tfm::tui
