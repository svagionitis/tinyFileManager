/// @file LibraryWorkspace.cpp
/// @brief Implementation of zero-Qt Tier 1 LibraryWorkspace multi-source coordinator.
#include "LibraryWorkspace.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include <chrono>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "CancelToken.h"
#include "CatalogSnapshotCodec.h"
#include "DisplayFormat.h"
#include "FileTypes.h"
#include "ICatalogStore.h"
#include "MediaLibraryIndexer.h"
#include "MediaValueObjects.h"
#include "RenameJournal.h"
#include "TempFileCleaner.h"

namespace tfm::media {

namespace {

[[nodiscard]] std::string trimAscii(std::string_view text) {
    std::size_t start{0U};
    std::size_t end{text.size()};
    while ((start < end) && ((text[start] == ' ') || (text[start] == '\t'))) {
        ++start;
    }
    while ((end > start) && ((text[end - 1U] == ' ') || (text[end - 1U] == '\t'))) {
        --end;
    }
    return std::string{text.substr(start, end - start)};
}

[[nodiscard]] std::string baseFileName(std::string_view rel) {
    const std::size_t slash{rel.find_last_of("/\\")};
    if (slash == std::string_view::npos) {
        return std::string{rel};
    }
    return std::string{rel.substr(slash + 1U)};
}

[[nodiscard]] std::string resolveHomeDir() {
#if defined(_MSC_VER)
    char* raw{nullptr};
    std::size_t len{0U};
    if ((_dupenv_s(&raw, &len, "USERPROFILE") != 0) || (raw == nullptr)) {
        return {};
    }
    const std::string out{raw};
    std::free(raw);
    return out;
#elif defined(_WIN32)
    const char* const raw{std::getenv("USERPROFILE")};
    if ((raw == nullptr) || (raw[0] == '\0')) {
        return {};
    }
    return std::string{raw};
#else
    const char* const raw{std::getenv("HOME")};
    if ((raw == nullptr) || (raw[0] == '\0')) {
        return {};
    }
    return std::string{raw};
#endif
}

[[nodiscard]] std::int64_t currentUtcEpochMs() noexcept {
    const auto now{std::chrono::system_clock::now().time_since_epoch()};
    return static_cast<std::int64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

[[nodiscard]] std::string_view fileErrorLabel(tfm::file::FileError err) noexcept {
    switch (err) {
        case tfm::file::FileError::Ok:
            return "Ok";
        case tfm::file::FileError::NotFound:
            return "NotFound";
        case tfm::file::FileError::PermissionDenied:
            return "PermissionDenied";
        case tfm::file::FileError::AlreadyExists:
            return "AlreadyExists";
        case tfm::file::FileError::InvalidPath:
            return "InvalidPath";
        case tfm::file::FileError::IoError:
            return "IoError";
        case tfm::file::FileError::SyncFailed:
            return "SyncFailed";
    }
    return "IoError";
}

} // namespace

LibraryWorkspace::LibraryWorkspace(tfm::file::IFileSystem& fs, std::string configDir)
    : fs_{fs}, configDir_{std::move(configDir)} {
    if (!configDir_.empty()) {
        dataDir_ = configDir_ + "/data";
        configPath_ = configDir_ + "/config.json";
        catalogDbPath_ = dataDir_ + "/catalog.sqlite";
    }
}

LibraryWorkspace::~LibraryWorkspace() {
    setEventNotifier(nullptr);
    taskTracker_.setObserver(nullptr);
    taskTracker_.cancelAll();
    scheduler_.shutdown();
    sqliteStore_.close();
}

void LibraryWorkspace::setEventNotifier(EventNotifierFn notifier) {
    std::lock_guard<std::mutex> lock{notifierMutex_};
    eventNotifier_ = std::move(notifier);
}

void LibraryWorkspace::setTaskObserver(tfm::file::TaskTracker::ObserverFn observer) {
    taskTracker_.setObserver(std::move(observer));
}

WorkspaceDrainResult LibraryWorkspace::setDataDir(std::string dirPath) {
    const std::string trimmed{trimAscii(dirPath)};
    configDir_ = trimmed;
    dataDir_ = trimmed;
    if (configDir_.empty()) {
        configPath_.clear();
        catalogDbPath_.clear();
    } else {
        configPath_ = configDir_ + "/config.json";
        catalogDbPath_ = dataDir_ + "/catalog.sqlite";
    }
    return loadCatalog();
}

WorkspaceDrainResult LibraryWorkspace::loadCatalog() {
    WorkspaceDrainResult res{};
    sqliteStore_.close();
    perSourceFiles_.clear();
    perSourceMovies_.clear();
    perSourceShows_.clear();
    perSourceMusic_.clear();
    sourceRegistry_ = DataSourceRegistry{};
    moduleConfigs_ = ModuleConfigBundle{};

    if (configDir_.empty()) {
        rebuildMerged();
        res.sourcesChanged = true;
        res.catalogChanged = true;
        res.storageChanged = true;
        res.statusText = "Ready";
        return res;
    }

    const tfm::file::SweepReport sweep{sweepOrphanTempFiles()};
    res.sweptTempFiles = sweep.removedFiles;
    res.sweptTempBytes = sweep.reclaimedBytes;
    res.pendingRenameJournal = pendingRenameJournalPath();

    const std::string backupDir{dataDir_.empty() ? std::string{} : (dataDir_ + "/backup")};
    ModuleLoadReport report{};
    ModuleConfigStore::loadAll(fs_, configDir_, backupDir, moduleConfigs_, report);
    ModuleConfigStore::rebuildRegistry(moduleConfigs_, sourceRegistry_);
    scanSettings_ = moduleConfigs_.files.scan;
    mediaScanSettings_ = moduleConfigs_.movies.toMediaScanSettings();
    mediaScanSettings_.musicLayout = moduleConfigs_.music.musicLayout;
    mediaScanSettings_.minAudioSizeBytes = moduleConfigs_.music.minAudioSizeBytes;
    mediaScanSettings_.attachMusicSidecars = moduleConfigs_.music.attachMusicSidecars;

    if (!catalogDbPath_.empty() && !dataDir_.empty()) {
        static_cast<void>(fs_.createDirs(dataDir_));
        static_cast<void>(sqliteStore_.open(catalogDbPath_));
    }

    for (const ManagedDataSource& src : sourceRegistry_.sources()) {
        const std::uint64_t sid{src.source.id.value()};
        SourceCatalogSnapshot snap{};
        bool loaded{false};
        if (sqliteStore_.isOpen()) {
            loaded = (sqliteStore_.loadSourceScan(src.source.id, snap) == CatalogError::Ok);
        }
        if (!loaded) {
            const std::string snapPath{dataDir_ + "/scans/source_" + std::to_string(sid) +
                                       ".tfmsnap"};
            loaded =
                (CatalogSnapshotCodec::load(fs_, snapPath, snap) == tfm::file::FileError::Ok);
        }
        if (!loaded) {
            continue;
        }
        perSourceFiles_[sid] = std::move(snap.files);
        if (!snap.movies.empty()) {
            perSourceMovies_[sid] = std::move(snap.movies);
        }
        if (!snap.shows.empty()) {
            perSourceShows_[sid] = std::move(snap.shows);
        }
        if (!snap.songs.empty()) {
            perSourceMusic_[sid] = std::move(snap.songs);
        }
    }

    rebuildMerged();
    res.sourcesChanged = true;
    res.catalogChanged = true;
    res.storageChanged = true;
    res.recoveredConfigs = std::move(report.recoveredFiles);
    if (!res.pendingRenameJournal.empty() && !res.recoveredConfigs.empty()) {
        res.statusText = "Recovered corrupt config(s); pending rename journal requires recovery";
    } else if (!res.pendingRenameJournal.empty()) {
        res.statusText = "Pending rename journal detected - recover before renaming";
    } else if (!res.recoveredConfigs.empty()) {
        res.statusText = "Recovered corrupt config(s) to defaults";
    } else if (!sourceRegistry_.sources().empty()) {
        res.statusText = "Loaded " + std::to_string(sourceRegistry_.sources().size()) +
                         " source(s), " + std::to_string(mergedFiles_.size()) + " item(s)";
    } else {
        res.statusText = "Ready (press 'o' to add sources)";
    }
    return res;
}

std::string LibraryWorkspace::pendingRenameJournalPath() const {
    const std::string path{tfm::file::RenameJournalStore::defaultPath(dataDir_)};
    if (path.empty() || !fs_.exists(path)) {
        return {};
    }
    return path;
}

tfm::file::RecoveryReport LibraryWorkspace::recoverRenameJournal(
    tfm::file::JournalRecoveryMode mode) {
    const std::string path{pendingRenameJournalPath()};
    if (path.empty()) {
        return tfm::file::RecoveryReport{};
    }
    return tfm::file::RenameJournalStore::recover(fs_, path, mode);
}

tfm::file::SweepReport LibraryWorkspace::sweepOrphanTempFiles(std::int64_t nowEpochMs,
                                                              std::int64_t minAgeMs) {
    tfm::file::SweepReport total{};
    if (configDir_.empty() && dataDir_.empty()) {
        return total;
    }
    const std::int64_t nowMs{(nowEpochMs > 0) ? nowEpochMs : currentUtcEpochMs()};
    tfm::file::SweepOptions opts{};
    opts.minAgeMs = minAgeMs;
    opts.recursive = true;
    opts.includePartFiles = true;
    opts.includeCaseTmp = true;
    auto mergeDir = [this, nowMs, &opts, &total](std::string_view dir) {
        if (dir.empty() || !fs_.exists(dir)) {
            return;
        }
        const tfm::file::SweepReport part{
            tfm::file::TempFileCleaner::sweepWithOptions(fs_, dir, nowMs, opts)};
        total.removedFiles += part.removedFiles;
        total.skippedActive += part.skippedActive;
        total.reclaimedBytes += part.reclaimedBytes;
    };
    mergeDir(dataDir_);
    if (configDir_ != dataDir_) {
        tfm::file::SweepOptions cfgOpts{opts};
        cfgOpts.recursive = false;
        const tfm::file::SweepReport part{
            tfm::file::TempFileCleaner::sweepWithOptions(fs_, configDir_, nowMs, cfgOpts)};
        total.removedFiles += part.removedFiles;
        total.skippedActive += part.skippedActive;
        total.reclaimedBytes += part.reclaimedBytes;
    }
    return total;
}

std::string LibraryWorkspace::expandHomePath(std::string_view path, std::string_view homeDir) {
    if (path.empty() || homeDir.empty() || (path[0U] != '~')) {
        return std::string{path};
    }
    if (path.size() == 1U) {
        return std::string{homeDir};
    }
    if ((path[1U] == '/') || (path[1U] == '\\')) {
        std::string out{homeDir};
        if (!out.empty() && ((out.back() == '/') || (out.back() == '\\'))) {
            out.pop_back();
        }
        out.append(path.substr(1U));
        return out;
    }
    return std::string{path};
}

bool LibraryWorkspace::addSource(std::string_view rootPath, DataSourceKind kind) {
    if (rootPath.find('\0') != std::string_view::npos) {
        return false;
    }
    const std::string trimmed{trimAscii(rootPath)};
    if (trimmed.empty()) {
        return false;
    }
    const std::string expanded{expandHomePath(trimmed, resolveHomeDir())};
    const MediaId id{sourceRegistry_.addSource(expanded, kind)};
    if (!id.isValid()) {
        return false;
    }
    if (sqliteStore_.isOpen()) {
        for (const ManagedDataSource& src : sourceRegistry_.sources()) {
            if (src.source.id == id) {
                DataSource copy{src.source};
                static_cast<void>(sqliteStore_.upsertSource(copy));
                break;
            }
        }
    }
    saveSources();
    return true;
}

bool LibraryWorkspace::removeSource(std::size_t index) {
    const auto& list{sourceRegistry_.sources()};
    if (index >= list.size()) {
        return false;
    }
    const MediaId id{list[index].source.id};
    if (!id.isValid() || !sourceRegistry_.removeSource(id)) {
        return false;
    }
    perSourceFiles_.erase(id.value());
    perSourceMovies_.erase(id.value());
    perSourceShows_.erase(id.value());
    perSourceMusic_.erase(id.value());
    if (sqliteStore_.isOpen()) {
        static_cast<void>(sqliteStore_.removeSourceData(id));
    }
    if (!dataDir_.empty()) {
        const std::string snapPath{dataDir_ + "/scans/source_" + std::to_string(id.value()) +
                                   ".tfmsnap"};
        static_cast<void>(fs_.removeFile(snapPath));
    }
    rebuildMerged();
    saveSources();
    return true;
}

bool LibraryWorkspace::toggleSource(std::size_t index) {
    const auto& list{sourceRegistry_.sources()};
    if (index >= list.size()) {
        return false;
    }
    const MediaId id{list[index].source.id};
    const bool nextEnabled{!list[index].enabled};
    if (!sourceRegistry_.setEnabled(id, nextEnabled)) {
        return false;
    }
    saveSources();
    return true;
}

std::size_t LibraryWorkspace::scanAllSources() {
    const std::vector<ManagedDataSource> enabled{sourceRegistry_.enabledSources()};
    if (enabled.empty()) {
        return 0U;
    }

    const tfm::file::ScanSettings settingsCopy{scanSettings_};
    const MediaScanSettings moviesCfg{moduleConfigs_.movies.toMediaScanSettings()};
    const MediaScanSettings tvCfg{moduleConfigs_.tvShows.toMediaScanSettings()};
    const MediaScanSettings musicCfg{moduleConfigs_.music.toMediaScanSettings()};
    const MediaScanSettings autoCfg{mediaScanSettings_};
    const bool autoIndexMedia{moduleConfigs_.files.autoIndexMedia};

    std::size_t submitted{0U};
    for (const ManagedDataSource& src : enabled) {
        const std::uint64_t srcId{src.source.id.value()};
        const DataSourceKind srcKind{src.source.kind};
        const std::string rootStd{src.source.rootPath};
        const std::uint64_t estFiles{static_cast<std::uint64_t>(src.lastItemCount)};
        const tfm::file::TrackedHandle job{
            taskTracker_.createTask("Scan " + rootStd, (estFiles > 0U) ? estFiles : 1U)};

        PriorMediaFileMap priorFiles{};
        if (const auto mIt{perSourceMovies_.find(srcId)}; mIt != perSourceMovies_.end()) {
            for (const Movie& m : mIt->second) {
                for (const MediaFile& mf : m.files) {
                    if (!mf.relativePath.empty()) {
                        priorFiles[mf.relativePath] = mf;
                    }
                }
            }
        }
        if (const auto sIt{perSourceShows_.find(srcId)}; sIt != perSourceShows_.end()) {
            for (const TvShow& sh : sIt->second) {
                for (const Season& sea : sh.seasons) {
                    for (const Episode& ep : sea.episodes) {
                        for (const MediaFile& mf : ep.files) {
                            if (!mf.relativePath.empty()) {
                                priorFiles[mf.relativePath] = mf;
                            }
                        }
                    }
                }
            }
        }
        if (const auto muIt{perSourceMusic_.find(srcId)}; muIt != perSourceMusic_.end()) {
            for (const Song& sg : muIt->second) {
                if (!sg.file.relativePath.empty()) {
                    priorFiles[sg.file.relativePath] = sg.file;
                }
            }
        }

        const auto status{scheduler_.submit(
            [this,
             srcId,
             srcKind,
             rootStd,
             estFiles,
             settingsCopy,
             moviesCfg,
             tvCfg,
             musicCfg,
             autoCfg,
             autoIndexMedia,
             priorFiles = std::move(priorFiles),
             jobId = job.id](const tfm::file::CancelToken& cancel) {
                taskTracker_.markRunning(jobId);
                taskTracker_.updateProgress(jobId, 0U, (estFiles > 0U) ? estFiles : 1U, rootStd);

                std::vector<tfm::file::ScannedEntry> entries{};
                const tfm::file::FileError err{tfm::file::FileScanner::scanWithSettings(
                    fs_,
                    rootStd,
                    settingsCopy,
                    cancel,
                    entries,
                    [this, jobId, estFiles](const tfm::file::ScanProgress& prog) {
                        const std::string& active{prog.currentFile.empty() ? prog.currentDir
                                                                           : prog.currentFile};
                        std::uint64_t done{prog.dirsVisited};
                        std::uint64_t total{(prog.dirsDiscovered > 0U) ? prog.dirsDiscovered : 1U};
                        if (estFiles > 0U) {
                            total = estFiles;
                            const bool finishedDirs{(prog.dirsDiscovered > 0U) &&
                                                    (prog.dirsVisited >= prog.dirsDiscovered)};
                            if (prog.filesFound >= estFiles) {
                                done = finishedDirs ? estFiles : (estFiles - 1U);
                            } else {
                                done = prog.filesFound;
                            }
                        }
                        taskTracker_.updateProgress(jobId, done, total, active);
                    })};

                if (cancel.isCanceled()) {
                    taskTracker_.markFinished(jobId, tfm::file::TaskState::Cancelled);
                    return;
                }
                if (err != tfm::file::FileError::Ok) {
                    CompletedScan failedScan{};
                    failedScan.sourceId = srcId;
                    failedScan.kind = srcKind;
                    failedScan.error = err;
                    failedScan.rootPath = rootStd;
                    {
                        std::lock_guard<std::mutex> lock{queueMutex_};
                        completedScans_.push_back(std::move(failedScan));
                    }
                    taskTracker_.markFinished(jobId, tfm::file::TaskState::Failed);
                    notifyEventReady();
                    return;
                }

                auto lastReport{std::chrono::steady_clock::now() - std::chrono::milliseconds{100}};
                IndexProbeOptions probeOpts{};
                probeOpts.cancel = &cancel;
                probeOpts.priorFiles = priorFiles.empty() ? nullptr : &priorFiles;
                probeOpts.onProgress = [this, jobId, &lastReport](const IndexProgress& prog) {
                    const auto now{std::chrono::steady_clock::now()};
                    const bool isEdge{(prog.completed <= 1U) || (prog.completed >= prog.total)};
                    if (!isEdge && ((now - lastReport) < std::chrono::milliseconds{50})) {
                        return;
                    }
                    lastReport = now;
                    const std::uint64_t tot{(prog.total > 0U) ? prog.total : 1U};
                    taskTracker_.updateProgress(
                        jobId, prog.completed, tot, "Probing: " + baseFileName(prog.currentFile));
                };

                CompletedScan doneScan{};
                doneScan.sourceId = srcId;
                doneScan.kind = srcKind;
                if (srcKind == DataSourceKind::Movies) {
                    doneScan.movies = MediaLibraryIndexer::indexMovies(
                        fs_, MediaId{srcId}, rootStd, entries, moviesCfg, probeOpts);
                } else if (srcKind == DataSourceKind::TvShows) {
                    doneScan.shows = MediaLibraryIndexer::indexTvShows(
                        fs_, MediaId{srcId}, rootStd, entries, tvCfg, probeOpts);
                } else if (srcKind == DataSourceKind::Music) {
                    MusicIndexResult musicRes{MediaLibraryIndexer::indexMusic(
                        fs_, MediaId{srcId}, rootStd, entries, musicCfg, probeOpts)};
                    doneScan.songs = std::move(musicRes.songs);
                } else if (autoIndexMedia) {
                    AutoIndexResult autoRes{MediaLibraryIndexer::indexAuto(
                        fs_, MediaId{srcId}, rootStd, entries, autoCfg, probeOpts)};
                    doneScan.movies = std::move(autoRes.movies);
                    doneScan.shows = std::move(autoRes.shows);
                    doneScan.songs = std::move(autoRes.songs);
                }

                if (cancel.isCanceled()) {
                    taskTracker_.markFinished(jobId, tfm::file::TaskState::Cancelled);
                    return;
                }

                const std::uint64_t finalCount{
                    entries.empty() ? 1U : static_cast<std::uint64_t>(entries.size())};
                doneScan.entries = std::move(entries);
                {
                    std::lock_guard<std::mutex> lock{queueMutex_};
                    completedScans_.push_back(std::move(doneScan));
                }
                taskTracker_.updateProgress(jobId, finalCount, finalCount, "Done");
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Completed);
                notifyEventReady();
            },
            job.cancel)};

        if (status == tfm::file::SubmitStatus::Accepted) {
            ++submitted;
        } else {
            taskTracker_.markFinished(job.id, tfm::file::TaskState::Failed);
        }
    }
    return submitted;
}

bool LibraryWorkspace::scanExactDups(tfm::file::ExactCompareStrategy strategy) {
    std::vector<std::string> roots{};
    for (const ManagedDataSource& src : sourceRegistry_.sources()) {
        if (src.enabled && !src.source.rootPath.empty()) {
            roots.push_back(src.source.rootPath);
        }
    }
    if (roots.empty()) {
        return false;
    }

    const tfm::file::ScanSettings settingsCopy{scanSettings_};
    const tfm::file::TrackedHandle job{taskTracker_.createTask("Exact Duplicate Scan", 1U)};

    const auto status{scheduler_.submit(
        [this, roots = std::move(roots), settingsCopy, strategy, jobId = job.id](
            const tfm::file::CancelToken& cancel) {
            taskTracker_.markRunning(jobId);
            std::vector<tfm::file::ScanRootResult> scanResults{};
            const tfm::file::FileError scanErr{tfm::file::FileScanner::scanMulti(
                fs_, roots, settingsCopy, cancel, scanResults)};

            tfm::file::ExactDupReport report{};
            tfm::file::FileError dupErr{scanErr};
            if (scanErr == tfm::file::FileError::Ok) {
                const auto inputs{tfm::file::ExactDuplicateFinder::fromScanResults(scanResults)};
                tfm::file::ExactDupOptions opts{};
                opts.strategy = strategy;
                dupErr = tfm::file::ExactDuplicateFinder::find(
                    fs_,
                    inputs,
                    opts,
                    cancel,
                    report,
                    [this, jobId](const tfm::file::ExactDupProgress& prog) {
                        const std::uint64_t tot{(prog.total > 0U) ? prog.total : 1U};
                        taskTracker_.updateProgress(jobId, prog.completed, tot, "Comparing");
                    });
            }

            if (cancel.isCanceled()) {
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Cancelled);
                return;
            }
            const bool ok{dupErr == tfm::file::FileError::Ok};
            {
                std::lock_guard<std::mutex> lock{queueMutex_};
                completedDups_.push_back(CompletedDupScan{std::move(report), ok});
            }
            taskTracker_.markFinished(
                jobId, ok ? tfm::file::TaskState::Completed : tfm::file::TaskState::Failed);
            notifyEventReady();
        },
        job.cancel)};

    if (status != tfm::file::SubmitStatus::Accepted) {
        taskTracker_.markFinished(job.id, tfm::file::TaskState::Failed);
        return false;
    }
    return true;
}

bool LibraryWorkspace::cancelTask(std::uint64_t taskId) {
    return taskTracker_.cancelTask(taskId);
}

void LibraryWorkspace::cancelAllTasks() {
    taskTracker_.cancelAll();
}

void LibraryWorkspace::pruneFinishedTasks() {
    taskTracker_.pruneFinished();
}

void LibraryWorkspace::waitIdle() {
    scheduler_.waitIdle();
}

WorkspaceDrainResult LibraryWorkspace::drainCompleted() {
    std::vector<CompletedScan> scans{};
    std::vector<CompletedDupScan> dups{};
    {
        std::lock_guard<std::mutex> lock{queueMutex_};
        scans.swap(completedScans_);
        dups.swap(completedDups_);
    }

    WorkspaceDrainResult res{};
    std::string lastErrorStatus{};
    for (CompletedScan& done : scans) {
        if (done.error != tfm::file::FileError::Ok) {
            lastErrorStatus = "Scan failed (" + done.rootPath + "): " +
                              std::string{fileErrorLabel(done.error)};
            continue;
        }
        sourceRegistry_.setLastCount(MediaId{done.sourceId}, done.entries.size());
        perSourceFiles_[done.sourceId] = std::move(done.entries);

        const bool wantMovies{(done.kind == DataSourceKind::Movies) ||
                              (done.kind == DataSourceKind::GenericFiles)};
        const bool wantShows{(done.kind == DataSourceKind::TvShows) ||
                             (done.kind == DataSourceKind::GenericFiles)};
        const bool wantMusic{(done.kind == DataSourceKind::Music) ||
                             (done.kind == DataSourceKind::GenericFiles)};
        if (wantMovies) {
            const auto prevIt{perSourceMovies_.find(done.sourceId)};
            if (prevIt != perSourceMovies_.end()) {
                CatalogSnapshotCodec::mergeMovies(prevIt->second, done.movies);
            }
            perSourceMovies_[done.sourceId] = std::move(done.movies);
        }
        if (wantShows) {
            const auto prevIt{perSourceShows_.find(done.sourceId)};
            if (prevIt != perSourceShows_.end()) {
                CatalogSnapshotCodec::mergeShows(prevIt->second, done.shows);
            }
            perSourceShows_[done.sourceId] = std::move(done.shows);
        }
        if (wantMusic) {
            const auto prevIt{perSourceMusic_.find(done.sourceId)};
            if (prevIt != perSourceMusic_.end()) {
                CatalogSnapshotCodec::mergeSongs(prevIt->second, done.songs);
            }
            perSourceMusic_[done.sourceId] = std::move(done.songs);
        }

        saveSnapshot(done.sourceId);
        res.sourcesChanged = true;
        res.catalogChanged = true;
        res.storageChanged = true;
    }

    if (res.catalogChanged) {
        rebuildMerged();
        saveSources();
        res.statusText =
            "Scan complete (" + std::to_string(mergedFiles_.size()) + " total item(s))";
    }
    if (!lastErrorStatus.empty()) {
        res.statusText = lastErrorStatus;
    }

    for (CompletedDupScan& dup : dups) {
        if (dup.ok) {
            exactDupReport_ = std::move(dup.report);
            res.dupsChanged = true;
            res.statusText = "Exact duplicates: " +
                             std::to_string(exactDupReport_.groups.size()) +
                             " group(s), reclaimable " +
                             tfm::file::formatFileSize(exactDupReport_.totalWastedBytes);
        } else {
            res.statusText = "Duplicate scan failed";
        }
    }

    return res;
}

bool LibraryWorkspace::drillDownStorage(std::size_t childRow) {
    if (diskUsageTree_.empty()) {
        return false;
    }
    const std::vector<std::uint32_t> children{diskUsageTree_.childrenOf(diskUsageRoot_)};
    if (childRow >= children.size()) {
        return false;
    }
    const tfm::file::DiskNode* const target{diskUsageTree_.nodeAt(children[childRow])};
    if ((target == nullptr) || !target->isDirectory) {
        return false;
    }
    diskUsageRoot_ = children[childRow];
    return true;
}

bool LibraryWorkspace::drillUpStorage() {
    if (diskUsageTree_.empty()) {
        return false;
    }
    const tfm::file::DiskNode* const cur{diskUsageTree_.nodeAt(diskUsageRoot_)};
    if ((cur == nullptr) || (cur->parentIdx == tfm::file::kInvalidDiskNode)) {
        return false;
    }
    diskUsageRoot_ = cur->parentIdx;
    return true;
}

void LibraryWorkspace::setScanSettings(const tfm::file::ScanSettings& settings) {
    scanSettings_ = settings;
    moduleConfigs_.files.scan = settings;
    if (!configDir_.empty() && !dataDir_.empty()) {
        static_cast<void>(fs_.createDirs(dataDir_));
        static_cast<void>(ModuleConfigStore::saveFiles(
            fs_, configDir_, dataDir_ + "/backup", moduleConfigs_.files));
    }
}

void LibraryWorkspace::setMediaScanSettings(const MediaScanSettings& settings) {
    mediaScanSettings_ = settings;
    moduleConfigs_.movies.applyMediaScanSettings(settings);
    moduleConfigs_.tvShows.applyMediaScanSettings(settings);
    moduleConfigs_.music.applyMediaScanSettings(settings);
    if (!configDir_.empty() && !dataDir_.empty()) {
        static_cast<void>(fs_.createDirs(dataDir_));
        const std::string bdir{dataDir_ + "/backup"};
        static_cast<void>(
            ModuleConfigStore::saveMovies(fs_, configDir_, bdir, moduleConfigs_.movies));
        static_cast<void>(
            ModuleConfigStore::saveTvShows(fs_, configDir_, bdir, moduleConfigs_.tvShows));
        static_cast<void>(
            ModuleConfigStore::saveMusic(fs_, configDir_, bdir, moduleConfigs_.music));
    }
}

void LibraryWorkspace::setFilesConfig(const FilesConfig& cfg) {
    moduleConfigs_.files = cfg;
    scanSettings_ = cfg.scan;
    ModuleConfigStore::rebuildRegistry(moduleConfigs_, sourceRegistry_);
    if (!configDir_.empty() && !dataDir_.empty()) {
        static_cast<void>(fs_.createDirs(dataDir_));
        static_cast<void>(ModuleConfigStore::saveFiles(
            fs_, configDir_, dataDir_ + "/backup", moduleConfigs_.files));
    }
}

void LibraryWorkspace::setMoviesConfig(const MoviesConfig& cfg) {
    moduleConfigs_.movies = cfg;
    mediaScanSettings_ = cfg.toMediaScanSettings();
    ModuleConfigStore::rebuildRegistry(moduleConfigs_, sourceRegistry_);
    if (!configDir_.empty() && !dataDir_.empty()) {
        static_cast<void>(fs_.createDirs(dataDir_));
        static_cast<void>(ModuleConfigStore::saveMovies(
            fs_, configDir_, dataDir_ + "/backup", moduleConfigs_.movies));
    }
}

void LibraryWorkspace::setTvShowsConfig(const TvShowsConfig& cfg) {
    moduleConfigs_.tvShows = cfg;
    ModuleConfigStore::rebuildRegistry(moduleConfigs_, sourceRegistry_);
    if (!configDir_.empty() && !dataDir_.empty()) {
        static_cast<void>(fs_.createDirs(dataDir_));
        static_cast<void>(ModuleConfigStore::saveTvShows(
            fs_, configDir_, dataDir_ + "/backup", moduleConfigs_.tvShows));
    }
}

void LibraryWorkspace::setMusicConfig(const MusicConfig& cfg) {
    moduleConfigs_.music = cfg;
    mediaScanSettings_.musicLayout = cfg.musicLayout;
    mediaScanSettings_.minAudioSizeBytes = cfg.minAudioSizeBytes;
    mediaScanSettings_.attachMusicSidecars = cfg.attachMusicSidecars;
    ModuleConfigStore::rebuildRegistry(moduleConfigs_, sourceRegistry_);
    if (!configDir_.empty() && !dataDir_.empty()) {
        static_cast<void>(fs_.createDirs(dataDir_));
        static_cast<void>(ModuleConfigStore::saveMusic(
            fs_, configDir_, dataDir_ + "/backup", moduleConfigs_.music));
    }
}

void LibraryWorkspace::replaceMovies(const std::vector<Movie>& movies) {
    std::map<std::uint64_t, std::vector<Movie>> regrouped{};
    for (const Movie& m : movies) {
        regrouped[m.sourceId.value()].push_back(m);
    }
    for (auto& kv : perSourceMovies_) {
        kv.second = std::move(regrouped[kv.first]);
        saveSnapshot(kv.first);
    }
    for (auto& kv : regrouped) {
        if ((perSourceMovies_.find(kv.first) == perSourceMovies_.end()) && !kv.second.empty()) {
            perSourceMovies_[kv.first] = std::move(kv.second);
            saveSnapshot(kv.first);
        }
    }
    rebuildMerged();
}

void LibraryWorkspace::replaceShows(const std::vector<TvShow>& shows) {
    std::map<std::uint64_t, std::vector<TvShow>> regrouped{};
    for (const TvShow& sh : shows) {
        regrouped[sh.sourceId.value()].push_back(sh);
    }
    for (auto& kv : perSourceShows_) {
        kv.second = std::move(regrouped[kv.first]);
        saveSnapshot(kv.first);
    }
    for (auto& kv : regrouped) {
        if ((perSourceShows_.find(kv.first) == perSourceShows_.end()) && !kv.second.empty()) {
            perSourceShows_[kv.first] = std::move(kv.second);
            saveSnapshot(kv.first);
        }
    }
    rebuildMerged();
}

void LibraryWorkspace::replaceSongs(const std::vector<Song>& songs) {
    std::map<std::uint64_t, std::vector<Song>> regrouped{};
    for (const Song& sg : songs) {
        regrouped[sg.sourceId.value()].push_back(sg);
    }
    for (auto& kv : perSourceMusic_) {
        kv.second = std::move(regrouped[kv.first]);
        saveSnapshot(kv.first);
    }
    for (auto& kv : regrouped) {
        if ((perSourceMusic_.find(kv.first) == perSourceMusic_.end()) && !kv.second.empty()) {
            perSourceMusic_[kv.first] = std::move(kv.second);
            saveSnapshot(kv.first);
        }
    }
    rebuildMerged();
}

void LibraryWorkspace::notifyEventReady() {
    EventNotifierFn cb{};
    {
        std::lock_guard<std::mutex> lock{notifierMutex_};
        cb = eventNotifier_;
    }
    if (cb) {
        cb();
    }
}

void LibraryWorkspace::rebuildMerged() {
    mergedFiles_.clear();
    for (const auto& kv : perSourceFiles_) {
        mergedFiles_.insert(mergedFiles_.end(), kv.second.begin(), kv.second.end());
    }

    mergedMovies_.clear();
    for (const auto& kv : perSourceMovies_) {
        mergedMovies_.insert(mergedMovies_.end(), kv.second.begin(), kv.second.end());
    }

    mergedShows_.clear();
    for (const auto& kv : perSourceShows_) {
        mergedShows_.insert(mergedShows_.end(), kv.second.begin(), kv.second.end());
    }

    mergedSongs_.clear();
    for (const auto& kv : perSourceMusic_) {
        mergedSongs_.insert(mergedSongs_.end(), kv.second.begin(), kv.second.end());
    }

    std::vector<tfm::file::ScanRootResult> rootResults{};
    for (const ManagedDataSource& src : sourceRegistry_.sources()) {
        const auto it{perSourceFiles_.find(src.source.id.value())};
        if (it == perSourceFiles_.end()) {
            continue;
        }
        tfm::file::ScanRootResult rr{};
        rr.rootDir = src.source.rootPath;
        rr.error = tfm::file::FileError::Ok;
        rr.entries = it->second;
        rootResults.push_back(std::move(rr));
    }

    if (rootResults.empty()) {
        diskUsageTree_ = tfm::file::DiskUsageTree{};
    } else {
        diskUsageTree_ = tfm::file::DiskUsageTree::build(rootResults);
    }
    diskUsageRoot_ = 0U;
}

void LibraryWorkspace::saveSources() {
    if (configDir_.empty() || dataDir_.empty()) {
        return;
    }
    static_cast<void>(fs_.createDirs(dataDir_));
    moduleConfigs_.files.scan = scanSettings_;
    ModuleConfigStore::syncFromRegistry(sourceRegistry_, moduleConfigs_);
    static_cast<void>(
        ModuleConfigStore::saveAll(fs_, configDir_, dataDir_ + "/backup", moduleConfigs_));
}

void LibraryWorkspace::saveSnapshot(std::uint64_t srcId) {
    if (dataDir_.empty()) {
        return;
    }
    SourceCatalogSnapshot snap{};
    snap.sourceId = MediaId{srcId};
    DataSource srcRecord{};
    for (const ManagedDataSource& src : sourceRegistry_.sources()) {
        if (src.source.id.value() == srcId) {
            snap.kind = src.source.kind;
            srcRecord = src.source;
            break;
        }
    }
    if (const auto fIt{perSourceFiles_.find(srcId)}; fIt != perSourceFiles_.end()) {
        snap.files = fIt->second;
    }
    if (const auto mIt{perSourceMovies_.find(srcId)}; mIt != perSourceMovies_.end()) {
        snap.movies = mIt->second;
    }
    if (const auto sIt{perSourceShows_.find(srcId)}; sIt != perSourceShows_.end()) {
        snap.shows = sIt->second;
    }
    if (const auto muIt{perSourceMusic_.find(srcId)}; muIt != perSourceMusic_.end()) {
        snap.songs = muIt->second;
    }
    if (sqliteStore_.isOpen()) {
        if (srcRecord.id.isValid()) {
            static_cast<void>(sqliteStore_.upsertSource(srcRecord));
        }
        static_cast<void>(sqliteStore_.replaceSourceScan(snap));
    } else {
        const std::string snapPath{dataDir_ + "/scans/source_" + std::to_string(srcId) +
                                   ".tfmsnap"};
        static_cast<void>(CatalogSnapshotCodec::save(fs_, snapPath, snap));
    }
}

} // namespace tfm::media
