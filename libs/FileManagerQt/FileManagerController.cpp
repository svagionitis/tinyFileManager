/// @file FileManagerController.cpp
/// @brief Implementation of FileManagerController Qt6 facade.
#include "FileManagerController.h"

#include <cstdint>

#include <string>
#include <utility>
#include <vector>

#include <QMetaObject>

#include "CancelToken.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "LocalFolderSyncChannel.h"
#include "PlatformPaths.h"
#include "RenamerEngine.h"
#include "ScanSettings.h"
#include "SyncEngine.h"
#include "SyncValueObjects.h"

namespace tfm::qt {

FileManagerController::FileManagerController(tfm::file::IFileSystem& fs, QObject* parent)
    : QObject { parent }
    , fs_ { fs }
{
    const std::string cfgDir { tfm::file::PlatformPaths::configDir() };
    if (!cfgDir.empty()) {
        settingsPath_ = cfgDir + "/scan_settings.cfg";
        tfm::file::ScanSettings loaded { };
        if (tfm::file::ScanSettings::load(fs_, settingsPath_, loaded) == tfm::file::FileError::Ok) {
            scanSettings_ = std::move(loaded);
        }
    }
    taskTracker_.setObserver(
        [this]() { QMetaObject::invokeMethod(this, [this]() { refreshTaskModel(); }, Qt::QueuedConnection); });
}

FileManagerController::~FileManagerController()
{
    taskTracker_.setObserver(nullptr);
    taskTracker_.cancelAll();
    scheduler_.shutdown();
}

void FileManagerController::refreshTaskModel()
{
    taskListModel_.setTasks(taskTracker_.snapshot());
    emit tasksChanged(taskListModel_.remainingCount(), taskTracker_.aggregatePercent(), taskListModel_.headlineText());
}

void FileManagerController::rebuildMergedFiles()
{
    std::vector<tfm::file::ScannedEntry> merged { };
    for (const auto& kv : perSourceFiles_) {
        merged.insert(merged.end(), kv.second.begin(), kv.second.end());
    }
    fileModel_.setEntries(std::move(merged));
}

bool FileManagerController::addDataSource(const QString& rootDir, tfm::media::DataSourceKind kind)
{
    const tfm::media::MediaId id { sourceRegistry_.addSource(rootDir.toUtf8().constData(), kind) };
    if (!id.isValid()) {
        return false;
    }
    dataSourceModel_.setSources(sourceRegistry_.sources());
    return true;
}

bool FileManagerController::removeDataSource(int row)
{
    const tfm::media::MediaId id { dataSourceModel_.idAt(row) };
    if (!id.isValid() || !sourceRegistry_.removeSource(id)) {
        return false;
    }
    perSourceFiles_.erase(id.value());
    dataSourceModel_.setSources(sourceRegistry_.sources());
    rebuildMergedFiles();
    return true;
}

void FileManagerController::updateScanSettings(const tfm::file::ScanSettings& settings)
{
    scanSettings_ = settings;
    if (!settingsPath_.empty()) {
        const std::size_t slash { settingsPath_.rfind('/') };
        if (slash != std::string::npos && slash > 0U) {
            (void)fs_.createDirs(settingsPath_.substr(0U, slash));
        }
        (void)tfm::file::ScanSettings::save(fs_, settingsPath_, scanSettings_);
    }
    emit scanSettingsChanged();
}

void FileManagerController::setSettingsPath(const QString& path)
{
    settingsPath_ = path.toUtf8().constData();
    if (!settingsPath_.empty()) {
        tfm::file::ScanSettings loaded { };
        if (tfm::file::ScanSettings::load(fs_, settingsPath_, loaded) == tfm::file::FileError::Ok) {
            scanSettings_ = std::move(loaded);
            emit scanSettingsChanged();
        }
    }
}

std::vector<tfm::file::DeviceRootInfo> FileManagerController::detectedDevices() const
{
    std::vector<tfm::file::DeviceRootInfo> devices { };
    std::map<std::string, bool, std::less<>> seen { };
    for (const tfm::media::ManagedDataSource& src : sourceRegistry_.sources()) {
        tfm::file::DeviceRootInfo info { };
        if (fs_.resolveDeviceRoot(src.source.rootPath, info) != tfm::file::FileError::Ok) {
            continue;
        }
        if (seen.find(info.deviceId) == seen.end()) {
            seen[info.deviceId] = true;
            devices.push_back(std::move(info));
        }
    }
    return devices;
}

void FileManagerController::scanAllSources()
{
    const std::vector<tfm::media::ManagedDataSource> enabled { sourceRegistry_.enabledSources() };
    if (enabled.empty()) {
        emit statusChanged(QStringLiteral("No enabled data sources configured"));
        return;
    }

    const tfm::file::ScanSettings settingsCopy { scanSettings_ };
    emit statusChanged(QStringLiteral("Scanning %1 source(s)...").arg(enabled.size()));
    for (const tfm::media::ManagedDataSource& src : enabled) {
        const std::uint64_t srcId { src.source.id.value() };
        const std::string rootStd { src.source.rootPath };
        const std::uint64_t estFiles { static_cast<std::uint64_t>(src.lastItemCount) };
        const tfm::file::TrackedHandle job {
            taskTracker_.createTask("Scan " + rootStd, (estFiles > 0U) ? estFiles : 1U) };

        const auto status { scheduler_.submit(
            [this, srcId, rootStd, estFiles, settingsCopy, jobId = job.id](const tfm::file::CancelToken& cancel) {
                taskTracker_.markRunning(jobId);
                taskTracker_.updateProgress(jobId, 0U, (estFiles > 0U) ? estFiles : 1U, rootStd);

                std::vector<tfm::file::ScannedEntry> entries { };
                const tfm::file::FileError err { tfm::file::FileScanner::scanWithSettings(
                    fs_,
                    rootStd,
                    settingsCopy,
                    cancel,
                    entries,
                    [this, jobId, estFiles](const tfm::file::ScanProgress& prog) {
                        const std::string& activePath {
                            prog.currentFile.empty() ? prog.currentDir : prog.currentFile };
                        std::uint64_t done { prog.dirsVisited };
                        std::uint64_t total { (prog.dirsDiscovered > 0U) ? prog.dirsDiscovered : 1U };
                        if (estFiles > 0U) {
                            total = estFiles;
                            const bool finishedDirs {
                                (prog.dirsDiscovered > 0U) && (prog.dirsVisited >= prog.dirsDiscovered) };
                            if (prog.filesFound >= estFiles) {
                                done = finishedDirs ? estFiles : (estFiles - 1U);
                            } else {
                                done = prog.filesFound;
                            }
                        }
                        taskTracker_.updateProgress(jobId, done, total, activePath);
                    }) };

                if (cancel.isCanceled()) {
                    taskTracker_.markFinished(jobId, tfm::file::TaskState::Cancelled);
                    return;
                }
                if (err != tfm::file::FileError::Ok) {
                    taskTracker_.markFinished(jobId, tfm::file::TaskState::Failed);
                    return;
                }

                const std::uint64_t finalCount {
                    entries.empty() ? 1U : static_cast<std::uint64_t>(entries.size()) };
                taskTracker_.updateProgress(jobId, finalCount, finalCount, "Done");
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Completed);

                QMetaObject::invokeMethod(
                    this,
                    [this, srcId, entries = std::move(entries)]() mutable {
                        sourceRegistry_.setLastCount(tfm::media::MediaId { srcId }, entries.size());
                        dataSourceModel_.setSources(sourceRegistry_.sources());
                        perSourceFiles_[srcId] = std::move(entries);
                        rebuildMergedFiles();
                        emit scanCompleted(fileModel_.rowCount());
                        emit statusChanged(QStringLiteral("Scan complete (%1 total items)").arg(fileModel_.rowCount()));
                    },
                    Qt::QueuedConnection);
            },
            job.cancel) };

        if (status != tfm::file::SubmitStatus::Accepted) {
            taskTracker_.markFinished(job.id, tfm::file::TaskState::Failed);
        }
    }
}

bool FileManagerController::cancelTask(std::uint64_t taskId)
{
    return taskTracker_.cancelTask(taskId);
}

void FileManagerController::cancelAllTasks()
{
    taskTracker_.cancelAll();
}

void FileManagerController::pruneFinishedTasks()
{
    taskTracker_.pruneFinished();
}

void FileManagerController::scanDirectory(const QString& rootDir)
{
    const std::string rootStd { rootDir.toUtf8().constData() };
    const tfm::file::ScanSettings settingsCopy { scanSettings_ };
    const tfm::file::TrackedHandle job { taskTracker_.createTask("Scan " + rootStd, 1U) };
    emit statusChanged(QStringLiteral("Scanning..."));

    const auto enqueueErr { scheduler_.submit(
        [this, rootStd, settingsCopy, jobId = job.id](const tfm::file::CancelToken& cancel) {
            taskTracker_.markRunning(jobId);
            taskTracker_.updateProgress(jobId, 0U, 1U, rootStd);

            std::vector<tfm::file::ScannedEntry> entries { };
            const tfm::file::FileError err { tfm::file::FileScanner::scanWithSettings(
                fs_,
                rootStd,
                settingsCopy,
                cancel,
                entries,
                [this, jobId](const tfm::file::ScanProgress& prog) {
                    const std::string& activePath {
                        prog.currentFile.empty() ? prog.currentDir : prog.currentFile };
                    const std::uint64_t total {
                        (prog.dirsDiscovered > 0U) ? prog.dirsDiscovered : 1U };
                    taskTracker_.updateProgress(jobId, prog.dirsVisited, total, activePath);
                }) };

            if (cancel.isCanceled()) {
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Cancelled);
                return;
            }
            if (err != tfm::file::FileError::Ok) {
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Failed);
            } else {
                const std::uint64_t finalCount {
                    entries.empty() ? 1U : static_cast<std::uint64_t>(entries.size()) };
                taskTracker_.updateProgress(jobId, finalCount, finalCount, "Done");
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Completed);
            }

            const int count { (err == tfm::file::FileError::Ok) ? static_cast<int>(entries.size()) : 0 };

            QMetaObject::invokeMethod(
                this,
                [this, entries = std::move(entries), count]() mutable {
                    fileModel_.setEntries(std::move(entries));
                    emit scanCompleted(count);
                    emit statusChanged(QStringLiteral("Scan complete (%1 items)").arg(count));
                },
                Qt::QueuedConnection);
        },
        job.cancel) };

    if (enqueueErr != tfm::file::SubmitStatus::Accepted) {
        taskTracker_.markFinished(job.id, tfm::file::TaskState::Failed);
        emit statusChanged(QStringLiteral("Scan queue full"));
    }
}

QStringList FileManagerController::previewRename(
    const QString& rootDir, const QString& tmpl, const QString& title, int year) const
{
    QStringList lines { };
    const std::string rootStd { rootDir.toUtf8().constData() };
    tfm::file::ScanOptions opts { };
    tfm::file::CancelToken cancel { };
    std::vector<tfm::file::ScannedEntry> entries { };
    if (tfm::file::FileScanner::scan(fs_, rootStd, opts, cancel, entries) != tfm::file::FileError::Ok) {
        return lines;
    }

    const std::vector<tfm::file::MediaGroup> groups { tfm::file::FileScanner::groupMedia(entries) };
    for (const tfm::file::MediaGroup& grp : groups) {
        tfm::file::RenameRequest req { rootStd, "", tmpl.toUtf8().constData(), grp.primary.path, { }, { } };
        req.meta.title = title.toUtf8().constData();
        req.meta.year = (year > 0) ? static_cast<std::uint16_t>(year) : std::uint16_t { 0U };
        for (const tfm::file::ScannedEntry& sc : grp.sidecars) {
            req.sidecarRels.push_back(sc.path);
        }

        const tfm::file::RenamePlan plan { tfm::file::RenamerEngine::buildPlan(req, fs_) };
        if (plan.error == tfm::file::RenameError::Ok) {
            for (const tfm::file::RenameItem& item : plan.items) {
                lines.append(QString::fromUtf8(item.fromPath.c_str()) + QStringLiteral(" -> ")
                    + QString::fromUtf8(item.toPath.c_str()));
            }
        }
    }
    return lines;
}

void FileManagerController::runFolderSync(const QString& localDir, const QString& remoteDir,
    tfm::sync::SyncVariant variant, tfm::sync::ConflictPolicy conflictPolicy)
{
    tfm::sync::LocalFolderConfig fCfg { };
    fCfg.remoteRoot = remoteDir.toUtf8().constData();
    tfm::sync::LocalFolderSyncChannel channel { fs_, fCfg };

    tfm::sync::SyncConfig sCfg { };
    sCfg.variant = variant;
    sCfg.conflictPolicy = conflictPolicy;

    const auto nodeId { tfm::sync::NodeId::create("tfm-gui") };
    if (!nodeId.has_value()) {
        return;
    }

    tfm::sync::SyncEngine engine { fs_, localDir.toUtf8().constData(), channel, *nodeId, sCfg };
    tfm::sync::SyncSummary summary { };
    static_cast<void>(engine.syncOnce(summary));

    const int pushed { static_cast<int>(summary.pushedFiles) };
    const int pulled { static_cast<int>(summary.pulledFiles) };
    const int conflicts { static_cast<int>(summary.unresolvedConflicts.size()) };
    conflictModel_.setConflicts(std::move(summary.unresolvedConflicts));

    emit syncCompleted(pushed, pulled, conflicts);
    emit statusChanged(
        QStringLiteral("Sync complete: pushed=%1 pulled=%2 conflicts=%3").arg(pushed).arg(pulled).arg(conflicts));
}

bool FileManagerController::resolveConflict(int row)
{
    return conflictModel_.removeConflict(row);
}

} // namespace tfm::qt
