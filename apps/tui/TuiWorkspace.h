/// @file TuiWorkspace.h
/// @brief Zero-Qt multi-source persistence, scanning, indexing, and storage engine for tfm-tui.
#pragma once

#include <cstddef>
#include <cstdint>

#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "DataSourceRegistry.h"
#include "DiskUsageTree.h"
#include "ExactDuplicateFinder.h"
#include "FileScanner.h"
#include "IFileSystem.h"
#include "MediaEntities.h"
#include "MediaScanSettings.h"
#include "ModuleConfigs.h"
#include "ScanSettings.h"
#include "SqliteCatalogStore.h"
#include "TaskScheduler.h"
#include "TaskTracker.h"

namespace tfm::tui {

/// @struct WorkspaceDrainResult
/// @brief Dirty flags and status summary returned by TuiWorkspace::drainCompleted().
struct WorkspaceDrainResult final {
    bool sourcesChanged{false};
    bool catalogChanged{false};
    bool dupsChanged{false};
    bool storageChanged{false};
    std::string statusText{};
};

/// @class TuiWorkspace
/// @brief Manages multi-source config, background scans, media indexing, storage map, and duplicates.
class TuiWorkspace final {
public:
    /// @brief Construct a TuiWorkspace bound to an injectable IFileSystem seam.
    /// @param[in,out] fs Filesystem seam (LocalFileSystem in production, MockFileSystem in tests).
    /// @param[in] configDir Persistence root directory (empty disables disk persistence).
    explicit TuiWorkspace(tfm::file::IFileSystem& fs, std::string configDir = "");

    /// @brief Cancel active tasks, shut down worker pool, and close SQLite cleanly.
    ~TuiWorkspace();

    TuiWorkspace(const TuiWorkspace&) = delete;
    TuiWorkspace& operator=(const TuiWorkspace&) = delete;
    TuiWorkspace(TuiWorkspace&&) = delete;
    TuiWorkspace& operator=(TuiWorkspace&&) = delete;

    /// @brief Load persisted module configs, sources, and cached snapshots from configDir.
    /// @return Summary of loaded state and status message.
    [[nodiscard]] WorkspaceDrainResult loadCatalog();

    /// @brief Validate, add, and persist a new scan data source.
    /// @param[in] rootPath Directory path to add.
    /// @param[in] kind Library type for this source.
    /// @return True if added; false if empty, invalid, or duplicate.
    [[nodiscard]] bool addSource(std::string_view rootPath, tfm::media::DataSourceKind kind);

    /// @brief Remove a configured source by 0-based row index and purge its cached data.
    /// @param[in] index Row index in sources().
    /// @return True if removed.
    [[nodiscard]] bool removeSource(std::size_t index);

    /// @brief Toggle enabled state of a configured source by 0-based row index.
    /// @param[in] index Row index in sources().
    /// @return True if toggled.
    [[nodiscard]] bool toggleSource(std::size_t index);

    /// @brief Submit background scan and media-indexing tasks for all enabled sources.
    /// @return Number of scan tasks submitted.
    [[nodiscard]] std::size_t scanAllSources();

    /// @brief Submit a background exact byte-by-byte duplicate scan across enabled sources.
    /// @param[in] strategy Duplicate comparison strategy.
    /// @return True if a scan task was submitted.
    [[nodiscard]] bool scanExactDups(
        tfm::file::ExactCompareStrategy strategy =
            tfm::file::ExactCompareStrategy::DirectByteByByte);

    /// @brief Request cooperative cancellation of all queued and running tasks.
    void cancelAllTasks();

    /// @brief Block until all queued and running background tasks complete.
    void waitIdle();

    /// @brief Drain completed background results on the UI thread and rebuild merged views.
    /// @return Flags indicating which UI tabs require refresh.
    [[nodiscard]] WorkspaceDrainResult drainCompleted();

    /// @brief Descend into the child directory at childRow under the current DiskUsageTree node.
    /// @param[in] childRow 0-based index in childrenOf(diskUsageRoot()).
    /// @return True if active storage node changed.
    [[nodiscard]] bool drillDownStorage(std::size_t childRow);

    /// @brief Ascend to the parent directory of the current DiskUsageTree node.
    /// @return True if active storage node changed.
    [[nodiscard]] bool drillUpStorage();

    /// @brief Update active file scan settings and persist them when configDir is set.
    /// @param[in] settings Updated scan settings.
    void setScanSettings(const tfm::file::ScanSettings& settings);

    /// @brief Format human-readable lines for the Data Sources modal.
    /// @return Ordered display lines matching sources().
    [[nodiscard]] std::vector<std::string> formatSourceLines() const;

    /// @brief Return configured data sources.
    [[nodiscard]] const std::vector<tfm::media::ManagedDataSource>& sources() const noexcept {
        return sourceRegistry_.sources();
    }

    /// @brief Return merged scanned files across all sources.
    [[nodiscard]] const std::vector<tfm::file::ScannedEntry>& files() const noexcept {
        return mergedFiles_;
    }

    /// @brief Return merged movies across all sources.
    [[nodiscard]] const std::vector<tfm::media::Movie>& movies() const noexcept {
        return mergedMovies_;
    }

    /// @brief Return merged TV shows across all sources.
    [[nodiscard]] const std::vector<tfm::media::TvShow>& shows() const noexcept {
        return mergedShows_;
    }

    /// @brief Return merged songs across all sources.
    [[nodiscard]] const std::vector<tfm::media::Song>& songs() const noexcept {
        return mergedSongs_;
    }

    /// @brief Return current multi-root DiskUsageTree.
    [[nodiscard]] const tfm::file::DiskUsageTree& diskUsageTree() const noexcept {
        return diskUsageTree_;
    }

    /// @brief Return active directory node index in diskUsageTree().
    [[nodiscard]] std::uint32_t diskUsageRoot() const noexcept { return diskUsageRoot_; }

    /// @brief Return last completed exact duplicate report.
    [[nodiscard]] const tfm::file::ExactDupReport& exactDupReport() const noexcept {
        return exactDupReport_;
    }

    /// @brief Return current task snapshots from TaskTracker.
    [[nodiscard]] std::vector<tfm::file::TaskInfo> tasksSnapshot() const {
        return taskTracker_.snapshot();
    }

    /// @brief Return active ScanSettings.
    [[nodiscard]] const tfm::file::ScanSettings& scanSettings() const noexcept {
        return scanSettings_;
    }

private:
    struct CompletedScan final {
        std::uint64_t sourceId{0U};
        tfm::media::DataSourceKind kind{tfm::media::DataSourceKind::GenericFiles};
        std::vector<tfm::file::ScannedEntry> entries{};
        std::vector<tfm::media::Movie> movies{};
        std::vector<tfm::media::TvShow> shows{};
        std::vector<tfm::media::Song> songs{};
    };

    struct CompletedDupScan final {
        tfm::file::ExactDupReport report{};
        bool ok{false};
    };

    void rebuildMerged();
    void saveSources();
    void saveSnapshot(std::uint64_t srcId);

    tfm::file::IFileSystem& fs_;
    std::string configDir_{};
    std::string dataDir_{};
    std::string catalogDbPath_{};

    tfm::media::ModuleConfigBundle moduleConfigs_{};
    tfm::media::DataSourceRegistry sourceRegistry_{};
    tfm::media::SqliteCatalogStore sqliteStore_{};
    tfm::file::ScanSettings scanSettings_{};
    tfm::media::MediaScanSettings mediaScanSettings_{};

    std::map<std::uint64_t, std::vector<tfm::file::ScannedEntry>> perSourceFiles_{};
    std::map<std::uint64_t, std::vector<tfm::media::Movie>> perSourceMovies_{};
    std::map<std::uint64_t, std::vector<tfm::media::TvShow>> perSourceShows_{};
    std::map<std::uint64_t, std::vector<tfm::media::Song>> perSourceMusic_{};

    std::vector<tfm::file::ScannedEntry> mergedFiles_{};
    std::vector<tfm::media::Movie> mergedMovies_{};
    std::vector<tfm::media::TvShow> mergedShows_{};
    std::vector<tfm::media::Song> mergedSongs_{};
    tfm::file::DiskUsageTree diskUsageTree_{};
    std::uint32_t diskUsageRoot_{0U};
    tfm::file::ExactDupReport exactDupReport_{};

    std::mutex queueMutex_{};
    std::vector<CompletedScan> completedScans_{};
    std::vector<CompletedDupScan> completedDups_{};

    tfm::file::TaskTracker taskTracker_{};
    tfm::file::TaskScheduler scheduler_{2U, 64U};
};

} // namespace tfm::tui
