/// @file FileScanner.cpp
/// @brief Implementation of iterative and parallel FileScanner, glob matching, sidecar grouping, and diffs.
#include "FileScanner.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "CancelToken.h"
#include "ContentHasher.h"
#include "FileClassifier.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "IFileSystem.h"
#include "LogEngine.h"
#include "ScanSettings.h"

namespace tfm::file {

namespace {

constexpr std::size_t kMaxQueuedDirs{65536U};
constexpr std::uint64_t kProgressDirStride{4U};
constexpr std::uint64_t kProgressFileBatch{16U};

bool isIgnored(std::string_view name,
               bool includeHidden,
               const std::vector<std::string>& ignoreGlobs) noexcept {
    if (!includeHidden && !name.empty() && name[0] == '.') {
        return true;
    }
    for (const std::string& pattern : ignoreGlobs) {
        if (FileScanner::matchesGlob(name, pattern)) {
            return true;
        }
    }
    return false;
}

std::string joinFsPath(std::string_view root, std::string_view rel) {
    if (rel.empty()) {
        return std::string{root};
    }
    std::string out{root};
    if (!out.empty() && out.back() != '/' && out.back() != '\\') {
        out.push_back('/');
    }
    out.append(rel);
    return out;
}

bool isSidecarKind(MediaFileKind kind) noexcept {
    return (kind == MediaFileKind::Nfo) ||
           (kind == MediaFileKind::Subtitle) ||
           (kind == MediaFileKind::Artwork) ||
           (kind == MediaFileKind::Trailer);
}

bool sidecarMatchesPrimary(std::string_view primaryStem,
                           std::string_view sidecarName,
                           MediaFileKind sidecarKind) noexcept {
    const std::string_view sideStem{FileClassifier::stemOf(sidecarName)};
    if (equalsIgnoreCase(sideStem, primaryStem)) {
        return true;
    }

    // Match prefixed sidecars such as "<movie>.en.srt" or "<movie>-poster.jpg".
    if (sideStem.size() > primaryStem.size()) {
        const std::string_view prefix{sideStem.substr(0U, primaryStem.size())};
        const char sep{sideStem[primaryStem.size()]};
        if (equalsIgnoreCase(prefix, primaryStem) && (sep == '.' || sep == '-' || sep == '_')) {
            return true;
        }
    }

    // Standard folder-level Kodi sidecars (movie.nfo, poster.jpg, fanart.jpg, etc.).
    if (sidecarKind == MediaFileKind::Nfo && equalsIgnoreCase(sideStem, "movie")) {
        return true;
    }
    if (sidecarKind == MediaFileKind::Artwork) {
        return equalsIgnoreCase(sideStem, "poster") ||
               equalsIgnoreCase(sideStem, "fanart") ||
               equalsIgnoreCase(sideStem, "banner") ||
               equalsIgnoreCase(sideStem, "clearlogo") ||
               equalsIgnoreCase(sideStem, "thumb");
    }
    return false;
}

std::uint64_t absDiffInt64(std::int64_t a, std::int64_t b) noexcept {
    if (a >= b) {
        return static_cast<std::uint64_t>(a) - static_cast<std::uint64_t>(b);
    }
    return static_cast<std::uint64_t>(b) - static_cast<std::uint64_t>(a);
}

struct DirWorkItem final {
    std::size_t localRootIdx{0U};
    std::string relDir{};
    std::size_t depth{0U};
};

struct ProgressState final {
    std::atomic<std::uint64_t> dirsVisited{0U};
    std::atomic<std::uint64_t> dirsDiscovered{0U};
    std::atomic<std::uint64_t> filesFound{0U};
    std::mutex cbMutex{};
    const ScanProgressFn* callback{nullptr};

    void addDiscoveredDirs(std::uint64_t count) noexcept {
        if (count > 0U) {
            dirsDiscovered.fetch_add(count, std::memory_order_relaxed);
        }
    }

    void reportDir(std::uint64_t addedFiles,
                   std::string_view dirPath,
                   std::string_view lastFile,
                   bool force = false) {
        const std::uint64_t dirs{dirsVisited.fetch_add(1U, std::memory_order_relaxed) + 1U};
        const std::uint64_t files{
            filesFound.fetch_add(addedFiles, std::memory_order_relaxed) + addedFiles};
        if (callback == nullptr || !(*callback)) {
            return;
        }
        const std::uint64_t discovered{dirsDiscovered.load(std::memory_order_relaxed)};
        const bool isComplete{(discovered > 0U) && (dirs >= discovered)};
        if (force || dirs == 1U || isComplete || (dirs % kProgressDirStride) == 0U ||
            addedFiles >= kProgressFileBatch) {
            const std::lock_guard<std::mutex> lock{cbMutex};
            (*callback)(ScanProgress{
                dirs,
                (discovered >= dirs) ? discovered : dirs,
                files,
                std::string{dirPath},
                std::string{lastFile}});
        }
    }
};

bool hasIgnoreMarker(const std::vector<DirEntry>& children,
                     const std::vector<std::string>& markers) noexcept {
    if (markers.empty()) {
        return false;
    }
    for (const DirEntry& child : children) {
        if (child.stat.isDirectory) {
            continue;
        }
        for (const std::string& marker : markers) {
            if (equalsIgnoreCase(child.name, marker)) {
                return true;
            }
        }
    }
    return false;
}

bool isExcludedFolder(std::string_view name,
                      const std::vector<std::string>& excluded) noexcept {
    for (const std::string& folder : excluded) {
        if (equalsIgnoreCase(name, folder)) {
            return true;
        }
    }
    return false;
}

void processOneDir(const IFileSystem& fs,
                   std::string_view rootDir,
                   const DirWorkItem& item,
                   const ScanSettings& settings,
                   std::size_t maxDepth,
                   std::vector<ScannedEntry>& outShard,
                   std::vector<DirWorkItem>& outSubdirs,
                   ProgressState& progress) {
    outSubdirs.clear();
    const std::string fullDir{joinFsPath(rootDir, item.relDir)};
    std::vector<DirEntry> children{};
    const FileError listErr{
        fs.listDirFast(fullDir, ListOrder::Unsorted, settings.symlinkPolicy, children)};
    if (listErr != FileError::Ok) {
        progress.reportDir(0U, fullDir, std::string_view{});
        return;
    }

    // Skip entire subtree if a marker file (.tfmignore, .tmmignore, .nomedia) is present.
    if (hasIgnoreMarker(children, settings.ignoreMarkerFiles)) {
        progress.reportDir(0U, fullDir, std::string_view{});
        return;
    }

    std::uint64_t acceptedFiles{0U};
    std::string lastFile{};
    for (const DirEntry& child : children) {
        if (child.stat.isDirectory && isExcludedFolder(child.name, settings.excludeFolderNames)) {
            continue;
        }
        if (isIgnored(child.name, settings.includeHidden, settings.ignoreGlobs)) {
            continue;
        }

        const std::string relStr{
            item.relDir.empty() ? child.name : (item.relDir + "/" + child.name)};

        if (child.stat.isDirectory) {
            if (item.depth < maxDepth) {
                outSubdirs.push_back(DirWorkItem{item.localRootIdx, relStr, item.depth + 1U});
            }
            continue;
        }

        std::optional<RelativePath> relPath{RelativePath::create(relStr)};
        if (!relPath.has_value()) {
            continue;
        }

        lastFile = joinFsPath(rootDir, relStr);
        outShard.push_back(ScannedEntry{
            std::move(*relPath),
            child.stat,
            FileClassifier::classify(child.name)});
        ++acceptedFiles;
    }

    progress.addDiscoveredDirs(static_cast<std::uint64_t>(outSubdirs.size()));
    progress.reportDir(acceptedFiles, fullDir, lastFile);
}

void scanDeviceGroup(const IFileSystem& fs,
                     const std::vector<std::size_t>& globalIndices,
                     const DeviceRootInfo& device,
                     const ScanSettings& settings,
                     const CancelToken& cancel,
                     std::vector<ScanRootResult>& outResults,
                     ProgressState& progress,
                     tfm::log::LogEngine* logger) {
    const tfm::log::ScanActivityGuard activityGuard{logger, device.deviceId};
    const std::size_t rootCount{globalIndices.size()};
    const std::size_t maxDepth{ScanSettings::clampMaxDepth(settings.maxDepth)};
    std::deque<DirWorkItem> initialQueue{};

    for (std::size_t localIdx{0U}; localIdx < rootCount; ++localIdx) {
        ScanRootResult& res{outResults[globalIndices[localIdx]]};
        if (cancel.isCanceled()) {
            res.error = FileError::IoError;
            continue;
        }
        FileStat rootStat{};
        const FileError rootErr{fs.stat(res.rootDir, rootStat)};
        if (rootErr != FileError::Ok) {
            res.error = rootErr;
            if (logger != nullptr) {
                (void)logger->logDevice(
                    tfm::log::LogLevel::Warn,
                    tfm::log::LogCategory::Scanner,
                    device,
                    "Scan root stat failed: " + std::string{fileErrorName(rootErr)});
            }
            continue;
        }
        if (!rootStat.isDirectory) {
            res.error = FileError::InvalidPath;
            if (logger != nullptr) {
                (void)logger->logDevice(
                    tfm::log::LogLevel::Warn,
                    tfm::log::LogCategory::Scanner,
                    device,
                    "Scan root is not a directory");
            }
            continue;
        }
        res.error = FileError::Ok;
        initialQueue.push_back(DirWorkItem{localIdx, std::string{}, 0U});
    }

    if (initialQueue.empty()) {
        return;
    }
    progress.addDiscoveredDirs(static_cast<std::uint64_t>(initialQueue.size()));

    const std::uint32_t workerCount{settings.resolveOpsForDevice(device)};
    if (logger != nullptr) {
        (void)logger->logDevice(
            tfm::log::LogLevel::Info,
            tfm::log::LogCategory::Scanner,
            device,
            "Scan started: roots=" + std::to_string(initialQueue.size()) +
                " workers=" + std::to_string(workerCount));
    }
    if (workerCount <= 1U) {
        std::vector<DirWorkItem> subdirs{};
        while (!initialQueue.empty()) {
            if (cancel.isCanceled()) {
                for (std::size_t gIdx : globalIndices) {
                    if (outResults[gIdx].error == FileError::Ok) {
                        outResults[gIdx].error = FileError::IoError;
                    }
                }
                return;
            }
            const DirWorkItem item{std::move(initialQueue.back())};
            initialQueue.pop_back();
            ScanRootResult& res{outResults[globalIndices[item.localRootIdx]]};
            processOneDir(fs, res.rootDir, item, settings, maxDepth, res.entries, subdirs, progress);
            for (DirWorkItem& sub : subdirs) {
                initialQueue.push_back(std::move(sub));
            }
        }
        for (std::size_t gIdx : globalIndices) {
            auto& entries{outResults[gIdx].entries};
            std::sort(entries.begin(), entries.end(),
                      [](const ScannedEntry& a, const ScannedEntry& b) {
                          return a.path < b.path;
                      });
        }
        if (logger != nullptr) {
            std::size_t totalFound{0U};
            for (std::size_t gIdx : globalIndices) {
                totalFound += outResults[gIdx].entries.size();
            }
            (void)logger->logDevice(
                tfm::log::LogLevel::Info,
                tfm::log::LogCategory::Scanner,
                device,
                "Scan finished: files=" + std::to_string(totalFound));
        }
        return;
    }

    std::mutex queueMutex{};
    std::condition_variable queueCv{};
    std::deque<DirWorkItem> workQueue{std::move(initialQueue)};
    std::size_t inFlight{0U};
    bool aborted{false};

    std::vector<std::vector<std::vector<ScannedEntry>>> workerShards(
        static_cast<std::size_t>(workerCount),
        std::vector<std::vector<ScannedEntry>>(rootCount));

    auto workerLoop = [&](std::size_t workerIdx) {
        std::vector<DirWorkItem> subdirs{};
        std::vector<DirWorkItem> inlineFallback{};

        while (true) {
            DirWorkItem item{};
            {
                std::unique_lock<std::mutex> lock{queueMutex};
                queueCv.wait_for(lock, std::chrono::milliseconds(5), [&]() {
                    return !workQueue.empty() || inFlight == 0U || aborted || cancel.isCanceled();
                });

                if (cancel.isCanceled() || aborted) {
                    aborted = true;
                    workQueue.clear();
                    queueCv.notify_all();
                    return;
                }
                if (workQueue.empty()) {
                    if (inFlight == 0U) {
                        return;
                    }
                    continue;
                }
                item = std::move(workQueue.front());
                workQueue.pop_front();
                ++inFlight;
            }

            inlineFallback.clear();
            inlineFallback.push_back(std::move(item));

            while (!inlineFallback.empty()) {
                if (cancel.isCanceled()) {
                    break;
                }
                const DirWorkItem cur{std::move(inlineFallback.back())};
                inlineFallback.pop_back();

                const std::string& rootDir{outResults[globalIndices[cur.localRootIdx]].rootDir};
                processOneDir(fs, rootDir, cur, settings, maxDepth,
                              workerShards[workerIdx][cur.localRootIdx], subdirs, progress);

                if (subdirs.empty()) {
                    continue;
                }

                // Push discovered subdirectories to shared queue; fall back inline if capped.
                std::unique_lock<std::mutex> lock{queueMutex};
                for (DirWorkItem& sub : subdirs) {
                    if (workQueue.size() < kMaxQueuedDirs) {
                        workQueue.push_back(std::move(sub));
                    } else {
                        inlineFallback.push_back(std::move(sub));
                    }
                }
                lock.unlock();
                queueCv.notify_all();
            }

            {
                const std::lock_guard<std::mutex> lock{queueMutex};
                if (inFlight > 0U) {
                    --inFlight;
                }
                if (cancel.isCanceled()) {
                    aborted = true;
                    workQueue.clear();
                }
                if (aborted || (workQueue.empty() && inFlight == 0U)) {
                    queueCv.notify_all();
                }
            }
        }
    };

    std::vector<std::thread> workers{};
    workers.reserve(static_cast<std::size_t>(workerCount));
    for (std::size_t i{0U}; i < static_cast<std::size_t>(workerCount); ++i) {
        workers.emplace_back(workerLoop, i);
    }
    for (std::thread& t : workers) {
        if (t.joinable()) {
            t.join();
        }
    }

    if (aborted || cancel.isCanceled()) {
        for (std::size_t gIdx : globalIndices) {
            if (outResults[gIdx].error == FileError::Ok) {
                outResults[gIdx].error = FileError::IoError;
            }
        }
        return;
    }

    // Merge thread-local shards into deterministic sorted vectors per root.
    for (std::size_t localIdx{0U}; localIdx < rootCount; ++localIdx) {
        auto& dest{outResults[globalIndices[localIdx]].entries};
        std::size_t total{0U};
        for (std::size_t w{0U}; w < workerShards.size(); ++w) {
            total += workerShards[w][localIdx].size();
        }
        dest.reserve(total);
        for (std::size_t w{0U}; w < workerShards.size(); ++w) {
            for (ScannedEntry& e : workerShards[w][localIdx]) {
                dest.push_back(std::move(e));
            }
        }
        std::sort(dest.begin(), dest.end(),
                  [](const ScannedEntry& a, const ScannedEntry& b) {
                      return a.path < b.path;
                  });
    }
    if (logger != nullptr) {
        std::size_t totalFound{0U};
        for (std::size_t gIdx : globalIndices) {
            totalFound += outResults[gIdx].entries.size();
        }
        (void)logger->logDevice(
            tfm::log::LogLevel::Info,
            tfm::log::LogCategory::Scanner,
            device,
            "Scan finished: files=" + std::to_string(totalFound));
    }
}

bool isModifiedByMetadata(const ScannedEntry& oldEntry,
                          const ScannedEntry& newEntry,
                          const CompareOptions& options) noexcept {
    if (oldEntry.stat.sizeBytes != newEntry.stat.sizeBytes) {
        return true;
    }
    if (options.variant == CompareVariant::FileSize) {
        return false;
    }
    const std::uint64_t tol{
        static_cast<std::uint64_t>(ScanSettings::clampMtimeTolerance(options.mtimeToleranceMs))};
    return absDiffInt64(oldEntry.stat.mtimeMs, newEntry.stat.mtimeMs) > tol;
}

} // namespace

int ScanProgress::percentComplete(std::uint64_t estimatedTotalFiles) const noexcept {
    if (estimatedTotalFiles > 0U) {
        if (filesFound >= estimatedTotalFiles) {
            return (dirsDiscovered > 0U && dirsVisited >= dirsDiscovered) ? 100 : 99;
        }
        return static_cast<int>((filesFound * 100ULL) / estimatedTotalFiles);
    }
    if (dirsDiscovered == 0U) {
        return -1;
    }
    if (dirsVisited >= dirsDiscovered) {
        return 100;
    }
    return static_cast<int>((dirsVisited * 100ULL) / dirsDiscovered);
}

bool FileScanner::matchesGlob(std::string_view text, std::string_view pattern) noexcept {
    std::size_t ti{0U};
    std::size_t pi{0U};
    std::size_t starPi{std::string_view::npos};
    std::size_t starTi{0U};

    while (ti < text.size()) {
        if (pi < pattern.size() &&
            (pattern[pi] == '?' || toLowerAscii(pattern[pi]) == toLowerAscii(text[ti]))) {
            ++ti;
            ++pi;
        } else if (pi < pattern.size() && pattern[pi] == '*') {
            starPi = pi;
            starTi = ti;
            ++pi;
        } else if (starPi != std::string_view::npos) {
            pi = starPi + 1U;
            ++starTi;
            ti = starTi;
        } else {
            return false;
        }
    }

    while (pi < pattern.size() && pattern[pi] == '*') {
        ++pi;
    }
    return pi == pattern.size();
}

FileError FileScanner::scan(const IFileSystem& fs,
                            std::string_view rootDir,
                            const ScanOptions& options,
                            const CancelToken& cancel,
                            std::vector<ScannedEntry>& outEntries) {
    outEntries.clear();
    if (cancel.isCanceled()) {
        return FileError::IoError;
    }

    FileStat rootStat{};
    const FileError rootErr{fs.stat(rootDir, rootStat)};
    if (rootErr != FileError::Ok) {
        return rootErr;
    }
    if (!rootStat.isDirectory) {
        return FileError::InvalidPath;
    }

    struct WorkItem final {
        std::string relDir{};
        std::size_t depth{0U};
    };

    std::vector<WorkItem> stack{};
    stack.push_back(WorkItem{std::string{}, 0U});

    while (!stack.empty()) {
        if (cancel.isCanceled()) {
            return FileError::IoError;
        }

        const WorkItem current{std::move(stack.back())};
        stack.pop_back();

        const std::string fullDir{joinFsPath(rootDir, current.relDir)};
        std::vector<DirEntry> children{};
        const FileError listErr{fs.listDir(fullDir, children)};
        if (listErr != FileError::Ok) {
            continue;
        }

        for (const DirEntry& child : children) {
            if (isIgnored(child.name, options.includeHidden, options.ignoreGlobs)) {
                continue;
            }

            const std::string relStr{
                current.relDir.empty() ? child.name : (current.relDir + "/" + child.name)};

            if (child.stat.isDirectory) {
                if (current.depth < options.maxDepth) {
                    stack.push_back(WorkItem{relStr, current.depth + 1U});
                }
                continue;
            }

            std::optional<RelativePath> relPath{RelativePath::create(relStr)};
            if (!relPath.has_value()) {
                continue;
            }

            ScannedEntry entry{std::move(*relPath), child.stat, FileClassifier::classify(child.name)};
            outEntries.push_back(std::move(entry));
        }
    }

    std::sort(outEntries.begin(), outEntries.end(),
              [](const ScannedEntry& a, const ScannedEntry& b) {
                  return a.path < b.path;
              });
    return FileError::Ok;
}

FileError FileScanner::scanWithSettings(const IFileSystem& fs,
                                        std::string_view rootDir,
                                        const ScanSettings& settings,
                                        const CancelToken& cancel,
                                        std::vector<ScannedEntry>& outEntries,
                                        ScanProgressFn progressFn,
                                        tfm::log::LogEngine* logger) {
    outEntries.clear();
    const std::vector<std::string> roots{std::string{rootDir}};
    std::vector<ScanRootResult> results{};
    const FileError multiErr{
        scanMulti(fs, roots, settings, cancel, results, std::move(progressFn), logger)};
    if (multiErr != FileError::Ok) {
        return multiErr;
    }
    if (results.empty()) {
        return FileError::IoError;
    }
    if (results[0U].error != FileError::Ok) {
        return results[0U].error;
    }
    outEntries = std::move(results[0U].entries);
    return FileError::Ok;
}

FileError FileScanner::scanMulti(const IFileSystem& fs,
                                 const std::vector<std::string>& rootDirs,
                                 const ScanSettings& settings,
                                 const CancelToken& cancel,
                                 std::vector<ScanRootResult>& outResults,
                                 ScanProgressFn progressFn,
                                 tfm::log::LogEngine* logger) {
    outResults.clear();
    if (cancel.isCanceled()) {
        return FileError::IoError;
    }
    if (rootDirs.empty()) {
        return FileError::Ok;
    }

    outResults.resize(rootDirs.size());

    struct DeviceGroup final {
        DeviceRootInfo device{};
        std::vector<std::size_t> rootIndices{};
    };

    std::map<std::string, std::size_t, std::less<>> deviceToGroup{};
    std::vector<DeviceGroup> groups{};

    for (std::size_t i{0U}; i < rootDirs.size(); ++i) {
        outResults[i].rootDir = rootDirs[i];
        DeviceRootInfo devInfo{};
        const FileError devErr{fs.resolveDeviceRoot(rootDirs[i], devInfo)};
        if (devErr != FileError::Ok) {
            devInfo = DeviceRootInfo{"default", StorageKind::Unknown};
        }
        outResults[i].device = devInfo;

        const auto it{deviceToGroup.find(devInfo.deviceId)};
        if (it == deviceToGroup.end()) {
            const std::size_t gIdx{groups.size()};
            deviceToGroup[devInfo.deviceId] = gIdx;
            groups.push_back(DeviceGroup{devInfo, {i}});
        } else {
            groups[it->second].rootIndices.push_back(i);
        }
    }

    ProgressState progress{};
    progress.callback = progressFn ? &progressFn : nullptr;

    if (groups.size() == 1U) {
        scanDeviceGroup(fs, groups[0U].rootIndices, groups[0U].device,
                        settings, cancel, outResults, progress, logger);
    } else {
        std::vector<std::thread> groupThreads{};
        groupThreads.reserve(groups.size());
        for (const DeviceGroup& grp : groups) {
            groupThreads.emplace_back([&fs, &grp, &settings, &cancel, &outResults, &progress,
                                       logger]() {
                scanDeviceGroup(fs, grp.rootIndices, grp.device,
                                settings, cancel, outResults, progress, logger);
            });
        }
        for (std::thread& t : groupThreads) {
            if (t.joinable()) {
                t.join();
            }
        }
    }

    if (cancel.isCanceled()) {
        return FileError::IoError;
    }
    return FileError::Ok;
}

std::vector<MediaGroup> FileScanner::groupMedia(const std::vector<ScannedEntry>& entries) {
    std::map<std::string_view, std::vector<const ScannedEntry*>> byDir{};
    for (const ScannedEntry& entry : entries) {
        byDir[entry.path.parentView()].push_back(&entry);
    }

    std::vector<MediaGroup> groups{};
    for (const auto& kv : byDir) {
        const auto& dirItems{kv.second};
        std::vector<const ScannedEntry*> primaries{};
        std::vector<const ScannedEntry*> sidecars{};

        for (const ScannedEntry* item : dirItems) {
            if (item->kind == MediaFileKind::Video) {
                primaries.push_back(item);
            } else if (isSidecarKind(item->kind)) {
                sidecars.push_back(item);
            }
        }

        for (const ScannedEntry* primary : primaries) {
            MediaGroup group{*primary, {}};
            const std::string_view primaryStem{FileClassifier::stemOf(primary->path.fileName())};
            for (const ScannedEntry* sc : sidecars) {
                if (primaries.size() == 1U ||
                    sidecarMatchesPrimary(primaryStem, sc->path.fileName(), sc->kind)) {
                    group.sidecars.push_back(*sc);
                }
            }
            groups.push_back(std::move(group));
        }
    }
    return groups;
}

std::vector<ScanDelta> FileScanner::diffSnapshots(const std::vector<ScannedEntry>& oldEntries,
                                                  const std::vector<ScannedEntry>& newEntries) {
    CompareOptions opts{};
    opts.variant = CompareVariant::FileTimeAndSize;
    opts.mtimeToleranceMs = 0;
    return diffSnapshots(oldEntries, newEntries, opts, CancelToken{});
}

std::vector<ScanDelta> FileScanner::diffSnapshots(const std::vector<ScannedEntry>& oldEntries,
                                                  const std::vector<ScannedEntry>& newEntries,
                                                  const CompareOptions& options,
                                                  const CancelToken& cancel) {
    std::map<std::string_view, const ScannedEntry*> oldMap{};
    for (const ScannedEntry& e : oldEntries) {
        oldMap[e.path.view()] = &e;
    }

    std::map<std::string_view, const ScannedEntry*> newMap{};
    for (const ScannedEntry& e : newEntries) {
        newMap[e.path.view()] = &e;
    }

    std::vector<ScanDelta> deltas{};
    std::vector<const ScannedEntry*> contentCandidates{};
    const bool useContentHash{
        options.variant == CompareVariant::FileContent &&
        options.oldFs != nullptr &&
        options.newFs != nullptr};

    for (const auto& kv : newMap) {
        const auto oldIt{oldMap.find(kv.first)};
        if (oldIt == oldMap.end()) {
            deltas.push_back(ScanDelta{kv.second->path, DeltaKind::Added});
            continue;
        }
        if (oldIt->second->stat.sizeBytes != kv.second->stat.sizeBytes) {
            deltas.push_back(ScanDelta{kv.second->path, DeltaKind::Modified});
            continue;
        }
        if (useContentHash) {
            contentCandidates.push_back(kv.second);
        } else if (isModifiedByMetadata(*oldIt->second, *kv.second, options)) {
            deltas.push_back(ScanDelta{kv.second->path, DeltaKind::Modified});
        }
    }

    for (const auto& kv : oldMap) {
        if (newMap.find(kv.first) == newMap.end()) {
            deltas.push_back(ScanDelta{kv.second->path, DeltaKind::Removed});
        }
    }

    if (useContentHash && !contentCandidates.empty() && !cancel.isCanceled()) {
        const std::uint32_t maxWorkers{ScanSettings::clampParallelOps(options.parallelOps)};
        const std::size_t workerCount{
            std::min<std::size_t>(static_cast<std::size_t>(maxWorkers), contentCandidates.size())};
        std::atomic<std::size_t> nextIdx{0U};
        std::vector<std::uint8_t> modifiedFlags(contentCandidates.size(), 0U);

        auto hashWorker = [&]() {
            while (!cancel.isCanceled()) {
                const std::size_t idx{nextIdx.fetch_add(1U, std::memory_order_relaxed)};
                if (idx >= contentCandidates.size()) {
                    return;
                }
                const ScannedEntry* entry{contentCandidates[idx]};
                const std::string oldPath{joinFsPath(options.oldRootDir, entry->path.view())};
                const std::string newPath{joinFsPath(options.newRootDir, entry->path.view())};

                ContentHash oldHash{};
                ContentHash newHash{};
                const FileError oldErr{
                    ContentHasher::hashFile(*options.oldFs, oldPath, cancel, oldHash)};
                const FileError newErr{
                    ContentHasher::hashFile(*options.newFs, newPath, cancel, newHash)};
                if (oldErr != FileError::Ok || newErr != FileError::Ok || oldHash != newHash) {
                    modifiedFlags[idx] = 1U;
                }
            }
        };

        if (workerCount <= 1U) {
            hashWorker();
        } else {
            std::vector<std::thread> threads{};
            threads.reserve(workerCount);
            for (std::size_t w{0U}; w < workerCount; ++w) {
                threads.emplace_back(hashWorker);
            }
            for (std::thread& t : threads) {
                if (t.joinable()) {
                    t.join();
                }
            }
        }

        for (std::size_t i{0U}; i < contentCandidates.size(); ++i) {
            if (modifiedFlags[i] != 0U) {
                deltas.push_back(ScanDelta{contentCandidates[i]->path, DeltaKind::Modified});
            }
        }
    }

    std::sort(deltas.begin(), deltas.end(),
              [](const ScanDelta& a, const ScanDelta& b) {
                  return a.path < b.path;
              });
    return deltas;
}

} // namespace tfm::file
