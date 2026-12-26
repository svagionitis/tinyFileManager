/// @file FileManagerControllerSync.cpp
/// @brief Folder sync, conflicts, and auto-watch controls.
#include "FileManagerController.h"
#include "FileManagerControllerHelpers.h"

#include <cstddef>
#include <cstdint>

#include <chrono>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <QByteArray>
#include <QMetaObject>
#include <QPixmap>

#include "AppConfig.h"
#include "ArtworkDownloader.h"
#include "AsciiUtils.h"
#include "AspectRatioDetector.h"
#include "BackupRotator.h"
#include "BatchMediaRunner.h"
#include "BoundedApiJobQueue.h"
#include "BuiltinMediaProbe.h"
#include "CancelToken.h"
#include "CatalogSnapshotCodec.h"
#include "CompositeMediaProbe.h"
#include "DisplayFormat.h"
#include "ExactDuplicateFinder.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "LocalFolderSyncChannel.h"
#include "MediaDuplicateFinder.h"
#include "MediaFingerprinter.h"
#include "MediaInfoFormatter.h"
#include "MediaInspectorBuilder.h"
#include "MediaLibraryIndexer.h"
#include "NfoCodec.h"
#include "OpenSubtitlesHash.h"
#include "PlatformPaths.h"
#include "ProcessPipe.h"
#include "RenameJournal.h"
#include "RenamerEngine.h"
#include "ScanSettings.h"
#include "ScrapeMatchSession.h"
#include "SrtCodec.h"
#include "StillFrameGrabber.h"
#include "SubtitleDownloader.h"
#include "SyncEngine.h"
#include "SyncValueObjects.h"

namespace tfm::qt {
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

    sCfg.globalFilter = syncFilter_;
    sCfg.maxBandwidthBytesPerSec = syncBandwidthBps_;
    sCfg.enableResume = syncEnableResume_;
    sCfg.enableLockfiles = syncEnableLockfiles_;
    sCfg.enableFreeSpaceCheck = syncEnableFreeSpace_;
    tfm::sync::SyncEngine engine { fs_, localDir.toUtf8().constData(), channel, *nodeId, sCfg };
    tfm::sync::SyncSummary summary { };
    const tfm::sync::SyncError syncErr { engine.syncOnce(summary) };
    if (syncErr == tfm::sync::SyncError::Locked) {
        emit statusChanged(QStringLiteral("Sync aborted: directory locked (.tfm.lock)"));
        return;
    }
    if (syncErr == tfm::sync::SyncError::InsufficientSpace) {
        emit statusChanged(QStringLiteral("Sync aborted: insufficient free space"));
        return;
    }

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

bool FileManagerController::compareFolders(const QString& localDir, const QString& remoteDir,
    tfm::sync::SyncVariant variant, tfm::sync::ConflictPolicy conflictPolicy)
{
    const std::string localStd { localDir.toUtf8().constData() };
    const std::string remoteStd { remoteDir.toUtf8().constData() };
    if (localStd.empty() || remoteStd.empty()) {
        emit statusChanged(QStringLiteral("Compare aborted: local and remote directories required"));
        return false;
    }

    const auto nodeId { tfm::sync::NodeId::create("tfm-gui") };
    if (!nodeId.has_value()) {
        return false;
    }

    tfm::sync::LocalFolderConfig fCfg { };
    fCfg.remoteRoot = remoteStd;
    tfm::sync::LocalFolderSyncChannel channel { fs_, fCfg };

    tfm::sync::SyncConfig sCfg { };
    sCfg.variant = variant;
    sCfg.conflictPolicy = conflictPolicy;
    sCfg.globalFilter = syncFilter_;
    sCfg.maxBandwidthBytesPerSec = syncBandwidthBps_;
    sCfg.enableResume = syncEnableResume_;
    sCfg.enableLockfiles = syncEnableLockfiles_;
    sCfg.enableFreeSpaceCheck = syncEnableFreeSpace_;

    tfm::sync::SyncEngine engine { fs_, localStd, channel, *nodeId, sCfg };
    tfm::sync::SyncPlan plan { };
    std::size_t filteredOut { 0U };
    const tfm::sync::SyncError err { engine.planOnce(plan, filteredOut) };
    if (err != tfm::sync::SyncError::Ok) {
        syncPlanModel_.clearPlan();
        hasPendingSyncPlan_ = false;
        emit statusChanged(QStringLiteral("Compare failed"));
        return false;
    }

    pendingSyncLocal_ = localStd;
    pendingSyncRemote_ = remoteStd;
    pendingSyncVariant_ = variant;
    pendingSyncConflict_ = conflictPolicy;
    hasPendingSyncPlan_ = true;

    syncPlanModel_.setPlan(std::move(plan), sCfg.deletionPolicy, conflictPolicy);
    const SyncPlanSummary sum { syncPlanModel_.summary() };
    emit syncPlanUpdated(syncPlanModel_.rowCount(),
        static_cast<qint64>(sum.localRequiredBytes),
        static_cast<qint64>(sum.remoteRequiredBytes));
    emit statusChanged(QStringLiteral("Compared: %1 action(s), %2 filtered")
            .arg(syncPlanModel_.rowCount())
            .arg(static_cast<int>(filteredOut)));
    return true;
}

bool FileManagerController::applySyncPlan()
{
    if (!hasPendingSyncPlan_) {
        emit statusChanged(QStringLiteral("No sync plan to apply: run Compare first"));
        return false;
    }

    const auto nodeId { tfm::sync::NodeId::create("tfm-gui") };
    if (!nodeId.has_value()) {
        return false;
    }

    tfm::sync::LocalFolderConfig fCfg { };
    fCfg.remoteRoot = pendingSyncRemote_;
    tfm::sync::LocalFolderSyncChannel channel { fs_, fCfg };

    tfm::sync::SyncConfig sCfg { };
    sCfg.variant = pendingSyncVariant_;
    sCfg.conflictPolicy = pendingSyncConflict_;
    sCfg.globalFilter = syncFilter_;
    sCfg.maxBandwidthBytesPerSec = syncBandwidthBps_;
    sCfg.enableResume = syncEnableResume_;
    sCfg.enableLockfiles = syncEnableLockfiles_;
    sCfg.enableFreeSpaceCheck = syncEnableFreeSpace_;

    tfm::sync::SyncEngine engine { fs_, pendingSyncLocal_, channel, *nodeId, sCfg };
    const tfm::sync::SyncPlan effective { syncPlanModel_.effectivePlan() };
    tfm::sync::SyncSummary summary { };
    const tfm::sync::SyncError syncErr { engine.executePlan(effective, summary) };
    if (syncErr == tfm::sync::SyncError::Locked) {
        emit statusChanged(QStringLiteral("Sync aborted: directory locked (.tfm.lock)"));
        return false;
    }
    if (syncErr == tfm::sync::SyncError::InsufficientSpace) {
        emit statusChanged(QStringLiteral("Sync aborted: insufficient free space"));
        return false;
    }
    if ((syncErr != tfm::sync::SyncError::Ok) &&
        (syncErr != tfm::sync::SyncError::ConflictPending)) {
        emit statusChanged(QStringLiteral("Sync apply failed"));
        return false;
    }

    const int pushed { static_cast<int>(summary.pushedFiles) };
    const int pulled { static_cast<int>(summary.pulledFiles) };
    const int conflicts { static_cast<int>(summary.unresolvedConflicts.size()) };
    conflictModel_.setConflicts(std::move(summary.unresolvedConflicts));
    syncPlanModel_.clearPlan();
    hasPendingSyncPlan_ = false;

    emit syncCompleted(pushed, pulled, conflicts);
    emit statusChanged(QStringLiteral("Sync applied: pushed=%1 pulled=%2 conflicts=%3")
            .arg(pushed)
            .arg(pulled)
            .arg(conflicts));
    return true;
}

void FileManagerController::setAutoWatchEnabled(bool enabled)
{
    if (!enabled) {
        watchService_.stop();
        watchService_.clearRoots();
        emit statusChanged(QStringLiteral("Folder auto-watch stopped"));
        return;
    }

    watchService_.clearRoots();
    const auto& sources { workspace_.sources() };
    std::size_t watched { 0U };
    for (const tfm::media::ManagedDataSource& src : sources) {
        if (!src.enabled) {
            continue;
        }
        std::uint64_t wid { 0U };
        if (watchService_.addRoot(src.source.rootPath, wid) == tfm::file::WatchError::Ok) {
            ++watched;
        }
    }

    watchService_.start([this](const tfm::file::DebouncedBatch& batch) {
        const QString rootQt {
            QString::fromUtf8(batch.rootPath.c_str(), static_cast<qsizetype>(batch.rootPath.size()))
        };
        const int changedCnt { static_cast<int>(batch.changedRelPaths.size()) };
        QMetaObject::invokeMethod(
            this,
            [this, rootQt, changedCnt]() {
                emit autoScanTriggered(rootQt, changedCnt);
                scanAllSources();
            },
            Qt::QueuedConnection);
    });
    emit statusChanged(QStringLiteral("Folder auto-watch active (%1 source(s))").arg(static_cast<int>(watched)));
}

void FileManagerController::setAutoWatchDebounceMs(std::uint32_t debounceMs)
{
    autoWatchDebounceMs_ = debounceMs < 100U ? 100U : debounceMs;
    tfm::file::DebounceConfig cfg { };
    cfg.idleWindowMs = static_cast<std::int64_t>(autoWatchDebounceMs_);
    cfg.maxWaitMs = cfg.idleWindowMs * 4;
    watchService_.setDebounceConfig(std::move(cfg));
}


} // namespace tfm::qt
