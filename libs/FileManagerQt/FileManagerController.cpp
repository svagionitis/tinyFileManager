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
#include "RenamerEngine.h"
#include "SyncEngine.h"
#include "SyncValueObjects.h"

namespace tfm::qt {

FileManagerController::FileManagerController(tfm::file::IFileSystem& fs, QObject* parent)
                       fs_ { fs }
{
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

void FileManagerController::scanAllSources()
{
    const std::vector<tfm::media::ManagedDataSource> enabled { sourceRegistry_.enabledSources() };
    if (enabled.empty()) {
        emit statusChanged(QStringLiteral("No enabled data sources configured"));
        return;
    }

    emit statusChanged(QStringLiteral("Scanning %1 source(s)...").arg(enabled.size()));
    for (const tfm::media::ManagedDataSource& src : enabled) {
        const std::uint64_t srcId { src.source.id.value() };
        const std::string rootStd { src.source.rootPath };
        const tfm::file::TrackedHandle job { taskTracker_.createTask("Scan " + rootStd, 1U) };

        const auto status { scheduler_.submit(
            [this, srcId, rootStd, jobId = job.id](const tfm::file::CancelToken& cancel) {
                taskTracker_.markRunning(jobId);
                taskTracker_.updateProgress(jobId, 0U, 1U, rootStd);

                tfm::file::ScanOptions opts { };
                std::vector<tfm::file::ScannedEntry> entries { };
                const tfm::file::FileError err { tfm::file::FileScanner::scan(fs_, rootStd, opts, cancel, entries) };

                if (cancel.isCanceled()) {
                    taskTracker_.markFinished(jobId, tfm::file::TaskState::Cancelled);
                    return;
                }
                if (err != tfm::file::FileError::Ok) {
                    taskTracker_.markFinished(jobId, tfm::file::TaskState::Failed);
                    return;
                }

                taskTracker_.updateProgress(jobId, 1U, 1U, "Done");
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
    emit statusChanged(QStringLiteral("Scanning..."));

    const auto enqueueErr { scheduler_.submit([this, rootStd](const tfm::file::CancelToken& cancel) {
        tfm::file::ScanOptions opts { };
        std::vector<tfm::file::ScannedEntry> entries { };
        const tfm::file::FileError err { tfm::file::FileScanner::scan(fs_, rootStd, opts, cancel, entries) };
        const int count { (err == tfm::file::FileError::Ok) ? static_cast<int>(entries.size()) : 0 };

        QMetaObject::invokeMethod(
            this,
            [this, entries = std::move(entries), count]() mutable {
                fileModel_.setEntries(std::move(entries));
                emit scanCompleted(count);
                emit statusChanged(QStringLiteral("Scan complete (%1 items)").arg(count));
            },
            Qt::QueuedConnection);
    }) };

    if (enqueueErr != tfm::file::SubmitStatus::Accepted) {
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
