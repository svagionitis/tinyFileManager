/// @file LibraryWorkspace.h
/// @brief Zero-Qt Tier 1 multi-source workspace coordinator for MediaCore.
#pragma once

#include <cstddef>
#include <cstdint>

#include <functional>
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
#include "RenameJournal.h"
#include "ScanSettings.h"
#include "SqliteCatalogStore.h"
#include "TaskScheduler.h"
#include "TaskTracker.h"
#include "TempFileCleaner.h"

namespace tfm::media {

/// @struct WorkspaceDrainResult
/// @brief Dirty flags, recovery info, and status summary returned by LibraryWorkspace.
struct WorkspaceDrainResult final {
    bool sourcesChanged{false};
    bool catalogChanged{false};
    bool dupsChanged{false};
    bool storageChanged{false};
    std::string statusText{};
    std::vector<std::string> recoveredConfigs{};
    std::string pendingRenameJournal{};
    std::size_t sweptTempFiles{0U};
    std::uint64_t sweptTempBytes{0U};
};

/// @class LibraryWorkspace
/// @brief Shared zero-Qt multi-source persistence, scan, indexing, storage, and duplicate engine.
class LibraryWorkspace final {
public:
    using EventNotifierFn = std::function<void()>;

    /// @brief Construct a LibraryWorkspace bound to an injectable IFileSystem seam.
    /// @param[in,out] fs Filesystem seam (LocalFileSystem in production, MockFileSystem in tests).
    /// @param[in] configDir Persistence root directory (empty disables disk persistence).
    explicit LibraryWorkspace(tfm::file::IFileSystem& fs, std::string configDir = "");

    /// @brief Clear observers, cancel active tasks, join worker pool, and close SQLite cleanly.
    ~LibraryWorkspace();

    LibraryWorkspace(const LibraryWorkspace&) = delete;
    LibraryWorkspace& operator=(const LibraryWorkspace&) = delete;
    LibraryWorkspace(LibraryWorkspace&&) = delete;
    LibraryWorkspace& operator=(LibraryWorkspace&&) = delete;

    /// @brief Register an optional callback invoked outside locks when worker results are queued.
    /// @param[in] notifier Wakeup callback (e.g. Qt::QueuedConnection bridge); nullptr disables.
    void setEventNotifier(EventNotifierFn notifier);

    /// @brief Register an optional observer invoked on TaskTracker progress or state updates.
    /// @param[in] observer Task progress callback; nullptr disables.
    void setTaskObserver(tfm::file::TaskTracker::ObserverFn observer);

    /// @brief Switch persistence root directory and reload catalog state from the new directory.
    /// @param[in] dirPath New config/data root directory (empty disables disk persistence).
    /// @return Loaded catalog summary.
    [[nodiscard]] WorkspaceDrainResult setDataDir(std::string dirPath);

    /// @brief Load persisted module configs, sources, and cached snapshots from configDir.
    /// @return Summary of loaded state, recovered configs, and status message.
    [[nodiscard]] WorkspaceDrainResult loadCatalog();

    /// @brief Expand a leading '~' or '~/' segment using homeDir (no-op for '~user' or empty home).
    /// @param[in] path Input path string.
    /// @param[in] homeDir Resolved home directory path.
    /// @return Expanded path string.
    [[nodiscard]] static std::string expandHomePath(std::string_view path,
                                                    std::string_view homeDir);

    /// @brief Validate, add, and persist a new scan data source.
    /// @param[in] rootPath Directory path to add.
    /// @param[in] kind Library type for this source.
    /// @return True if added; false if empty, NUL-containing, or duplicate.
    [[nodiscard]] bool addSource(std::string_view rootPath, DataSourceKind kind);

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

    /// @brief Request cooperative cancellation of a single task by ID.
    /// @param[in] taskId Task identifier.
    /// @return True if task was found and active.
    [[nodiscard]] bool cancelTask(std::uint64_t taskId);

    /// @brief Request cooperative cancellation of all queued and running tasks.
    void cancelAllTasks();

    /// @brief Remove completed, cancelled, and failed tasks from the tracker list.
    void pruneFinishedTasks();

    /// @brief Block until all queued and running background tasks complete.
    void waitIdle();

    /// @brief Drain completed background results on the caller thread and rebuild merged views.
    /// @return Flags indicating which views require refresh.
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

    /// @brief Update media scan settings across Movies, TV Shows, and Music configs.
    /// @param[in] settings Updated media scan settings.
    void setMediaScanSettings(const MediaScanSettings& settings);

    /// @brief Update FilesConfig, rebuild source registry, and persist files.json.
    /// @param[in] cfg Updated FilesConfig.
    void setFilesConfig(const FilesConfig& cfg);

    /// @brief Update MoviesConfig, rebuild source registry, and persist movies.json.
    /// @param[in] cfg Updated MoviesConfig.
    void setMoviesConfig(const MoviesConfig& cfg);

    /// @brief Update TvShowsConfig, rebuild source registry, and persist tvShows.json.
    /// @param[in] cfg Updated TvShowsConfig.
    void setTvShowsConfig(const TvShowsConfig& cfg);

    /// @brief Update MusicConfig, rebuild source registry, and persist music.json.
    /// @param[in] cfg Updated MusicConfig.
    void setMusicConfig(const MusicConfig& cfg);

    /// @brief Replace cached movies regrouped by sourceId and persist affected snapshots.
    /// @param[in] movies Full updated movie list.
    void replaceMovies(const std::vector<Movie>& movies);

    /// @brief Replace cached TV shows regrouped by sourceId and persist affected snapshots.
    /// @param[in] shows Full updated TV show list.
    void replaceShows(const std::vector<TvShow>& shows);

    /// @brief Replace cached songs regrouped by sourceId and persist affected snapshots.
    /// @param[in] songs Full updated song list.
    void replaceSongs(const std::vector<Song>& songs);

    /// @brief Return configured data sources.
    [[nodiscard]] const std::vector<ManagedDataSource>& sources() const noexcept {
        return sourceRegistry_.sources();
    }

    /// @brief Return merged scanned files across all sources.
    [[nodiscard]] const std::vector<tfm::file::ScannedEntry>& files() const noexcept {
        return mergedFiles_;
    }

    /// @brief Return merged movies across all sources.
    [[nodiscard]] const std::vector<Movie>& movies() const noexcept { return mergedMovies_; }

    /// @brief Return merged TV shows across all sources.
    [[nodiscard]] const std::vector<TvShow>& shows() const noexcept { return mergedShows_; }

    /// @brief Return merged songs across all sources.
    [[nodiscard]] const std::vector<Song>& songs() const noexcept { return mergedSongs_; }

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

    /// @brief Return active MediaScanSettings.
    [[nodiscard]] const MediaScanSettings& mediaScanSettings() const noexcept {
        return mediaScanSettings_;
    }

    /// @brief Return active ModuleConfigBundle.
    [[nodiscard]] const ModuleConfigBundle& moduleConfigs() const noexcept {
        return moduleConfigs_;
    }

    /// @brief Return path to data directory (empty if persistence disabled).
    [[nodiscard]] const std::string& dataDir() const noexcept { return dataDir_; }

    /// @brief Return path to config.json (empty if persistence disabled).
    [[nodiscard]] const std::string& configPath() const noexcept { return configPath_; }

    /// @brief Return path to catalog.sqlite (empty if persistence disabled).
    [[nodiscard]] const std::string& catalogDbPath() const noexcept { return catalogDbPath_; }

    /// @brief Return canonical rename_journal.json path if an unrecovered journal exists on disk.
    /// @return Journal path when present in dataDir; empty string otherwise.
    [[nodiscard]] std::string pendingRenameJournalPath() const;

    /// @brief Recover an interrupted batch rename journal in dataDir via Rollback or Resume.
    /// @param[in] mode Recovery direction (Rollback or Resume).
    /// @return Deterministic RecoveryReport (foundJournal=false if no journal exists).
    [[nodiscard]] tfm::file::RecoveryReport recoverRenameJournal(
        tfm::file::JournalRecoveryMode mode);

    /// @brief Sweep orphaned `.tfm-tmp-*` files in dataDir (and distinct configDir).
    /// @param[in] nowEpochMs Reference UTC epoch ms (<= 0 uses current system clock).
    /// @param[in] minAgeMs Minimum age in ms before a temp file is eligible for removal.
    /// @return Aggregated SweepReport across swept directories.
    [[nodiscard]] tfm::file::SweepReport sweepOrphanTempFiles(
        std::int64_t nowEpochMs = 0,
        std::int64_t minAgeMs = tfm::file::TempFileCleaner::kDefaultMinAgeMs);

private:
    struct CompletedScan final {
        std::uint64_t sourceId{0U};
        DataSourceKind kind{DataSourceKind::GenericFiles};
        tfm::file::FileError error{tfm::file::FileError::Ok};
        std::string rootPath{};
        std::vector<tfm::file::ScannedEntry> entries{};
        std::vector<Movie> movies{};
        std::vector<TvShow> shows{};
        std::vector<Song> songs{};
    };

    struct CompletedDupScan final {
        tfm::file::ExactDupReport report{};
        bool ok{false};
    };

    void notifyEventReady();
    void rebuildMerged();
    void saveSources();
    void saveSnapshot(std::uint64_t srcId);

    tfm::file::IFileSystem& fs_;
    std::string configDir_{};
    std::string dataDir_{};
    std::string configPath_{};
    std::string catalogDbPath_{};

    ModuleConfigBundle moduleConfigs_{};
    DataSourceRegistry sourceRegistry_{};
    SqliteCatalogStore sqliteStore_{};
    tfm::file::ScanSettings scanSettings_{};
    MediaScanSettings mediaScanSettings_{};

    std::map<std::uint64_t, std::vector<tfm::file::ScannedEntry>> perSourceFiles_{};
    std::map<std::uint64_t, std::vector<Movie>> perSourceMovies_{};
    std::map<std::uint64_t, std::vector<TvShow>> perSourceShows_{};
    std::map<std::uint64_t, std::vector<Song>> perSourceMusic_{};

    std::vector<tfm::file::ScannedEntry> mergedFiles_{};
    std::vector<Movie> mergedMovies_{};
    std::vector<TvShow> mergedShows_{};
    std::vector<Song> mergedSongs_{};
    tfm::file::DiskUsageTree diskUsageTree_{};
    std::uint32_t diskUsageRoot_{0U};
    tfm::file::ExactDupReport exactDupReport_{};

    std::mutex queueMutex_{};
    std::vector<CompletedScan> completedScans_{};
    std::vector<CompletedDupScan> completedDups_{};

    std::mutex notifierMutex_{};
    EventNotifierFn eventNotifier_{};

    tfm::file::TaskTracker taskTracker_{};
    tfm::file::TaskScheduler scheduler_{2U, 64U};
};

} // namespace tfm::media
