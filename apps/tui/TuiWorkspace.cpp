/// @file TuiWorkspace.cpp
/// @brief Implementation of zero-Qt TuiWorkspace multi-source engine.
#include "TuiWorkspace.h"

#include <cstddef>
#include <cstdint>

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

namespace tfm::tui {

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

[[nodiscard]] std::string_view kindTag(tfm::media::DataSourceKind kind) noexcept {
    switch (kind) {
        case tfm::media::DataSourceKind::GenericFiles:
            return "Files";
        case tfm::media::DataSourceKind::Movies:
            return "Movies";
        case tfm::media::DataSourceKind::TvShows:
            return "TV";
        case tfm::media::DataSourceKind::Music:
            return "Music";
    }
    return "Files";
}

} // namespace

TuiWorkspace::TuiWorkspace(tfm::file::IFileSystem& fs, std::string configDir)
    : fs_{fs}, configDir_{std::move(configDir)} {
    if (!configDir_.empty()) {
        dataDir_ = configDir_ + "/data";
        catalogDbPath_ = dataDir_ + "/catalog.sqlite";
    }
}

TuiWorkspace::~TuiWorkspace() {
    taskTracker_.cancelAll();
    scheduler_.shutdown();
    sqliteStore_.close();
}

WorkspaceDrainResult TuiWorkspace::loadCatalog() {
    WorkspaceDrainResult res{};
    sqliteStore_.close();
    perSourceFiles_.clear();
    perSourceMovies_.clear();
    perSourceShows_.clear();
    perSourceMusic_.clear();
    sourceRegistry_ = tfm::media::DataSourceRegistry{};
    moduleConfigs_ = tfm::media::ModuleConfigBundle{};

    if (configDir_.empty()) {
        rebuildMerged();
        res.sourcesChanged = true;
        res.catalogChanged = true;
        res.storageChanged = true;
        res.statusText = "Ready";
        return res;
    }

    const std::string backupDir{dataDir_.empty() ? std::string{} : (dataDir_ + "/backup")};
    tfm::media::ModuleLoadReport report{};
    tfm::media::ModuleConfigStore::loadAll(fs_, configDir_, backupDir, moduleConfigs_, report);
    tfm::media::ModuleConfigStore::rebuildRegistry(moduleConfigs_, sourceRegistry_);
    scanSettings_ = moduleConfigs_.files.scan;
    mediaScanSettings_ = moduleConfigs_.movies.toMediaScanSettings();
    mediaScanSettings_.musicLayout = moduleConfigs_.music.musicLayout;
    mediaScanSettings_.minAudioSizeBytes = moduleConfigs_.music.minAudioSizeBytes;
    mediaScanSettings_.attachMusicSidecars = moduleConfigs_.music.attachMusicSidecars;

    if (!catalogDbPath_.empty() && !dataDir_.empty()) {
        static_cast<void>(fs_.createDirs(dataDir_));
        static_cast<void>(sqliteStore_.open(catalogDbPath_));
    }

    for (const tfm::media::ManagedDataSource& src : sourceRegistry_.sources()) {
        const std::uint64_t sid{src.source.id.value()};
        tfm::media::SourceCatalogSnapshot snap{};
        bool loaded{false};
        if (sqliteStore_.isOpen()) {
            loaded = (sqliteStore_.loadSourceScan(src.source.id, snap) ==
                      tfm::media::CatalogError::Ok);
        }
        if (!loaded) {
            const std::string snapPath{dataDir_ + "/scans/source_" + std::to_string(sid) +
                                       ".tfmsnap"};
            loaded = (tfm::media::CatalogSnapshotCodec::load(fs_, snapPath, snap) ==
                      tfm::file::FileError::Ok);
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
    if (!report.recoveredFiles.empty()) {
        res.statusText = "Recovered corrupt config(s) to defaults";
    } else if (!sourceRegistry_.sources().empty()) {
        res.statusText = "Loaded " + std::to_string(sourceRegistry_.sources().size()) +
                         " source(s), " + std::to_string(mergedFiles_.size()) + " item(s)";
    } else {
        res.statusText = "Ready (press 'o' to add sources)";
    }
    return res;
}

bool TuiWorkspace::addSource(std::string_view rootPath, tfm::media::DataSourceKind kind) {
    if (rootPath.find('\0') != std::string_view::npos) {
        return false;
    }
    const std::string trimmed{trimAscii(rootPath)};
    if (trimmed.empty()) {
        return false;
    }
    const tfm::media::MediaId id{sourceRegistry_.addSource(trimmed, kind)};
    if (!id.isValid()) {
        return false;
    }
    if (sqliteStore_.isOpen()) {
        for (const tfm::media::ManagedDataSource& src : sourceRegistry_.sources()) {
            if (src.source.id == id) {
                tfm::media::DataSource copy{src.source};
                static_cast<void>(sqliteStore_.upsertSource(copy));
                break;
            }
        }
    }
    saveSources();
    return true;
}

bool TuiWorkspace::removeSource(std::size_t index) {
    const auto& list{sourceRegistry_.sources()};
    if (index >= list.size()) {
        return false;
    }
    const tfm::media::MediaId id{list[index].source.id};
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

bool TuiWorkspace::toggleSource(std::size_t index) {
    const auto& list{sourceRegistry_.sources()};
    if (index >= list.size()) {
        return false;
    }
    const tfm::media::MediaId id{list[index].source.id};
    const bool nextEnabled{!list[index].enabled};
    if (!sourceRegistry_.setEnabled(id, nextEnabled)) {
        return false;
    }
    saveSources();
    return true;
}

std::size_t TuiWorkspace::scanAllSources() {
    const std::vector<tfm::media::ManagedDataSource> enabled{sourceRegistry_.enabledSources()};
    if (enabled.empty()) {
        return 0U;
    }

    const tfm::file::ScanSettings settingsCopy{scanSettings_};
    const tfm::media::MediaScanSettings moviesCfg{moduleConfigs_.movies.toMediaScanSettings()};
    const tfm::media::MediaScanSettings tvCfg{moduleConfigs_.tvShows.toMediaScanSettings()};
    const tfm::media::MediaScanSettings musicCfg{moduleConfigs_.music.toMediaScanSettings()};
    const tfm::media::MediaScanSettings autoCfg{mediaScanSettings_};
    const bool autoIndexMedia{moduleConfigs_.files.autoIndexMedia};

    std::size_t submitted{0U};
    for (const tfm::media::ManagedDataSource& src : enabled) {
        const std::uint64_t srcId{src.source.id.value()};
        const tfm::media::DataSourceKind srcKind{src.source.kind};
        const std::string rootStd{src.source.rootPath};
        const std::uint64_t estFiles{static_cast<std::uint64_t>(src.lastItemCount)};
        const tfm::file::TrackedHandle job{
            taskTracker_.createTask("Scan " + rootStd, (estFiles > 0U) ? estFiles : 1U)};

        tfm::media::PriorMediaFileMap priorFiles{};
        if (const auto mIt{perSourceMovies_.find(srcId)}; mIt != perSourceMovies_.end()) {
            for (const tfm::media::Movie& m : mIt->second) {
                for (const tfm::media::MediaFile& mf : m.files) {
                    if (!mf.relativePath.empty()) {
                        priorFiles[mf.relativePath] = mf;
                    }
                }
            }
        }
        if (const auto sIt{perSourceShows_.find(srcId)}; sIt != perSourceShows_.end()) {
            for (const tfm::media::TvShow& sh : sIt->second) {
                for (const tfm::media::Season& sea : sh.seasons) {
                    for (const tfm::media::Episode& ep : sea.episodes) {
                        for (const tfm::media::MediaFile& mf : ep.files) {
                            if (!mf.relativePath.empty()) {
                                priorFiles[mf.relativePath] = mf;
                            }
                        }
                    }
                }
            }
        }
        if (const auto muIt{perSourceMusic_.find(srcId)}; muIt != perSourceMusic_.end()) {
            for (const tfm::media::Song& sg : muIt->second) {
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
                    taskTracker_.markFinished(jobId, tfm::file::TaskState::Failed);
                    return;
                }

                auto lastReport{std::chrono::steady_clock::now() - std::chrono::milliseconds{100}};
                tfm::media::IndexProbeOptions probeOpts{};
                probeOpts.cancel = &cancel;
                probeOpts.priorFiles = priorFiles.empty() ? nullptr : &priorFiles;
                probeOpts.onProgress = [this, jobId, &lastReport](
                                           const tfm::media::IndexProgress& prog) {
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
                if (srcKind == tfm::media::DataSourceKind::Movies) {
                    doneScan.movies = tfm::media::MediaLibraryIndexer::indexMovies(
                        fs_, tfm::media::MediaId{srcId}, rootStd, entries, moviesCfg, probeOpts);
                } else if (srcKind == tfm::media::DataSourceKind::TvShows) {
                    doneScan.shows = tfm::media::MediaLibraryIndexer::indexTvShows(
                        fs_, tfm::media::MediaId{srcId}, rootStd, entries, tvCfg, probeOpts);
                } else if (srcKind == tfm::media::DataSourceKind::Music) {
                    tfm::media::MusicIndexResult musicRes{
                        tfm::media::MediaLibraryIndexer::indexMusic(
                            fs_, tfm::media::MediaId{srcId}, rootStd, entries, musicCfg, probeOpts)};
                    doneScan.songs = std::move(musicRes.songs);
                } else if (autoIndexMedia) {
                    tfm::media::AutoIndexResult autoRes{
                        tfm::media::MediaLibraryIndexer::indexAuto(
                            fs_, tfm::media::MediaId{srcId}, rootStd, entries, autoCfg, probeOpts)};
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

bool TuiWorkspace::scanExactDups(tfm::file::ExactCompareStrategy strategy) {
    std::vector<std::string> roots{};
    for (const tfm::media::ManagedDataSource& src : sourceRegistry_.sources()) {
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
        },
        job.cancel)};

    if (status != tfm::file::SubmitStatus::Accepted) {
        taskTracker_.markFinished(job.id, tfm::file::TaskState::Failed);
        return false;
    }
    return true;
}

void TuiWorkspace::cancelAllTasks() {
    taskTracker_.cancelAll();
}

void TuiWorkspace::waitIdle() {
    scheduler_.waitIdle();
}

WorkspaceDrainResult TuiWorkspace::drainCompleted() {
    std::vector<CompletedScan> scans{};
    std::vector<CompletedDupScan> dups{};
    {
        std::lock_guard<std::mutex> lock{queueMutex_};
        scans.swap(completedScans_);
        dups.swap(completedDups_);
    }

    WorkspaceDrainResult res{};
    for (CompletedScan& done : scans) {
        sourceRegistry_.setLastCount(tfm::media::MediaId{done.sourceId}, done.entries.size());
        perSourceFiles_[done.sourceId] = std::move(done.entries);

        const bool wantMovies{(done.kind == tfm::media::DataSourceKind::Movies) ||
                              (done.kind == tfm::media::DataSourceKind::GenericFiles)};
        const bool wantShows{(done.kind == tfm::media::DataSourceKind::TvShows) ||
                             (done.kind == tfm::media::DataSourceKind::GenericFiles)};
        const bool wantMusic{(done.kind == tfm::media::DataSourceKind::Music) ||
                             (done.kind == tfm::media::DataSourceKind::GenericFiles)};
        if (wantMovies) {
            const auto prevIt{perSourceMovies_.find(done.sourceId)};
            if (prevIt != perSourceMovies_.end()) {
                tfm::media::CatalogSnapshotCodec::mergeMovies(prevIt->second, done.movies);
            }
            perSourceMovies_[done.sourceId] = std::move(done.movies);
        }
        if (wantShows) {
            const auto prevIt{perSourceShows_.find(done.sourceId)};
            if (prevIt != perSourceShows_.end()) {
                tfm::media::CatalogSnapshotCodec::mergeShows(prevIt->second, done.shows);
            }
            perSourceShows_[done.sourceId] = std::move(done.shows);
        }
        if (wantMusic) {
            const auto prevIt{perSourceMusic_.find(done.sourceId)};
            if (prevIt != perSourceMusic_.end()) {
                tfm::media::CatalogSnapshotCodec::mergeSongs(prevIt->second, done.songs);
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

bool TuiWorkspace::drillDownStorage(std::size_t childRow) {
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

bool TuiWorkspace::drillUpStorage() {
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

void TuiWorkspace::setScanSettings(const tfm::file::ScanSettings& settings) {
    scanSettings_ = settings;
    moduleConfigs_.files.scan = settings;
    if (!configDir_.empty() && !dataDir_.empty()) {
        static_cast<void>(fs_.createDirs(dataDir_));
        static_cast<void>(tfm::media::ModuleConfigStore::saveFiles(
            fs_, configDir_, dataDir_ + "/backup", moduleConfigs_.files));
    }
}

std::vector<std::string> TuiWorkspace::formatSourceLines() const {
    std::vector<std::string> lines{};
    lines.reserve(sourceRegistry_.sources().size());
    for (const tfm::media::ManagedDataSource& src : sourceRegistry_.sources()) {
        std::string line{src.enabled ? "[x] [" : "[ ] ["};
        line.append(kindTag(src.source.kind));
        line.append("] ");
        line.append(src.source.rootPath);
        line.append(" (");
        line.append(std::to_string(src.lastItemCount));
        line.push_back(')');
        lines.push_back(std::move(line));
    }
    return lines;
}

void TuiWorkspace::rebuildMerged() {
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
    for (const tfm::media::ManagedDataSource& src : sourceRegistry_.sources()) {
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

void TuiWorkspace::saveSources() {
    if (configDir_.empty() || dataDir_.empty()) {
        return;
    }
    static_cast<void>(fs_.createDirs(dataDir_));
    moduleConfigs_.files.scan = scanSettings_;
    tfm::media::ModuleConfigStore::syncFromRegistry(sourceRegistry_, moduleConfigs_);
    static_cast<void>(tfm::media::ModuleConfigStore::saveAll(
        fs_, configDir_, dataDir_ + "/backup", moduleConfigs_));
}

void TuiWorkspace::saveSnapshot(std::uint64_t srcId) {
    if (dataDir_.empty()) {
        return;
    }
    tfm::media::SourceCatalogSnapshot snap{};
    snap.sourceId = tfm::media::MediaId{srcId};
    tfm::media::DataSource srcRecord{};
    for (const tfm::media::ManagedDataSource& src : sourceRegistry_.sources()) {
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
        static_cast<void>(tfm::media::CatalogSnapshotCodec::save(fs_, snapPath, snap));
    }
}

} // namespace tfm::tui
