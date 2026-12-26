/// @file FileManagerController.cpp
/// @brief Core lifecycle, data sources, scan, and task controls.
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

FileManagerController::FileManagerController(tfm::file::IFileSystem& fs, QObject* parent)
    : QObject { parent }
    , fs_ { fs }
    , workspace_ { fs, tfm::file::PlatformPaths::configDir() }
{
    taskTracker_.setObserver(
        [this]() { QMetaObject::invokeMethod(this, [this]() { refreshTaskModel(); }, Qt::QueuedConnection); });
    workspace_.setTaskObserver(
        [this]() { QMetaObject::invokeMethod(this, [this]() { refreshTaskModel(); }, Qt::QueuedConnection); });
    workspace_.setEventNotifier(
        [this]() { QMetaObject::invokeMethod(this, [this]() { onWorkspaceEvents(); }, Qt::QueuedConnection); });
    if (!workspace_.configPath().empty()) {
        applyDrainResult(workspace_.loadCatalog(), false);
    }
    loadUiPrefs();
    loadTraktAuth();
    loadPostProcess();
}

FileManagerController::~FileManagerController()
{
    stopApiServer();
    workspace_.setEventNotifier(nullptr);
    workspace_.setTaskObserver(nullptr);
    taskTracker_.setObserver(nullptr);
    workspace_.cancelAllTasks();
    taskTracker_.cancelAll();
    scheduler_.shutdown();
}

void FileManagerController::refreshTaskModel()
{
    std::vector<tfm::file::TaskInfo> combined { workspace_.tasksSnapshot() };
    const std::vector<tfm::file::TaskInfo> localTasks { taskTracker_.snapshot() };
    combined.insert(combined.end(), localTasks.begin(), localTasks.end());

    std::uint64_t sumDone { 0U };
    std::uint64_t sumTotal { 0U };
    std::size_t active { 0U };
    for (const tfm::file::TaskInfo& info : combined) {
        if ((info.state != tfm::file::TaskState::Queued) && (info.state != tfm::file::TaskState::Running)) {
            continue;
        }
        ++active;
        if (info.total > 0U) {
            sumDone += std::min<std::uint64_t>(info.completed, info.total);
            sumTotal += info.total;
        }
    }
    int aggPct { 100 };
    if (active > 0U) {
        aggPct = (sumTotal == 0U) ? -1 : static_cast<int>((sumDone * 100ULL) / sumTotal);
    }
    taskListModel_.setTasks(std::move(combined));
    emit tasksChanged(taskListModel_.remainingCount(), aggPct, taskListModel_.headlineText());
}

void FileManagerController::syncModelsFromWorkspace()
{
    dataSourceModel_.setSources(workspace_.sources());
    fileModel_.setEntries(workspace_.files());
    movieModel_.setMovies(workspace_.movies());
    tvShowModel_.setShows(workspace_.shows());
    musicModel_.setSongs(workspace_.songs());
    diskUsageTree_ = workspace_.diskUsageTree();
    diskUsageRoot_ = workspace_.diskUsageRoot();
    emit diskUsageUpdated();
}

void FileManagerController::applyDrainResult(const tfm::media::WorkspaceDrainResult& res, bool emitScan)
{
    scanSettings_ = workspace_.scanSettings();
    mediaScanSettings_ = workspace_.mediaScanSettings();

    if (res.sourcesChanged) {
        dataSourceModel_.setSources(workspace_.sources());
    }
    if (res.catalogChanged || res.storageChanged) {
        syncModelsFromWorkspace();
        if (selectedKind_ == 1 && selectedRow_ >= 0) {
            selectMovie(selectedRow_);
        } else if (selectedKind_ == 2 && selectedRow_ >= 0) {
            selectTvShow(selectedRow_);
        } else if (selectedKind_ == 3 && selectedRow_ >= 0) {
            selectSong(selectedRow_);
        }
    }
    if (res.dupsChanged) {
        const tfm::file::ExactDupReport& rep { workspace_.exactDupReport() };
        duplicateModel_.setExactReport(rep);
        const int groups { static_cast<int>(duplicateModel_.groupCount()) };
        const qint64 reclaim { static_cast<qint64>(duplicateModel_.totalReclaimableBytes()) };
        emit duplicatesUpdated(groups, reclaim);
        emit statusChanged(QStringLiteral("Exact duplicates: %1 group(s), reclaimable %2")
                .arg(groups)
                .arg(QString::fromStdString(tfm::file::formatFileSize(rep.totalWastedBytes))));
    }
    const bool hasPending { !res.pendingRenameJournal.empty() };
    emit pendingJournalChanged(hasPending);
    if (hasPending) {
        const QString jPath { QString::fromUtf8(res.pendingRenameJournal.c_str(),
            static_cast<qsizetype>(res.pendingRenameJournal.size())) };
        emit pendingJournalDetected(jPath);
    }

    if (!res.pendingRenameJournal.empty() && !res.recoveredConfigs.empty()) {
        emit statusChanged(QStringLiteral("Recovered corrupt config(s); pending rename journal requires recovery"));
    } else if (!res.pendingRenameJournal.empty()) {
        emit statusChanged(QStringLiteral("Pending rename journal detected - recover before renaming"));
    } else if (!res.recoveredConfigs.empty()) {
        QString joined { };
        for (std::size_t i { 0U }; i < res.recoveredConfigs.size(); ++i) {
            if (i > 0U) {
                joined.append(QStringLiteral(", "));
            }
            joined.append(QString::fromUtf8(res.recoveredConfigs[i].c_str()));
        }
        emit statusChanged(QStringLiteral("Recovered corrupt config(s) to defaults: %1").arg(joined));
    } else if (emitScan && res.catalogChanged) {
        emit scanCompleted(fileModel_.rowCount());
        emit statusChanged(QStringLiteral("Scan complete (%1 total items)").arg(fileModel_.rowCount()));
    } else if (emitScan && !res.dupsChanged && !res.statusText.empty()) {
        emit statusChanged(QString::fromUtf8(res.statusText.c_str(), static_cast<qsizetype>(res.statusText.size())));
    } else if (!emitScan && !res.dupsChanged && !workspace_.sources().empty()) {
        emit statusChanged(QStringLiteral("Loaded %1 source(s), %2 item(s) from catalog")
                .arg(static_cast<int>(workspace_.sources().size()))
                .arg(fileModel_.rowCount()));
    }
}

void FileManagerController::onWorkspaceEvents()
{
    const tfm::media::WorkspaceDrainResult drained { workspace_.drainCompleted() };
    applyDrainResult(drained, true);
}

bool FileManagerController::addDataSource(const QString& rootDir, tfm::media::DataSourceKind kind)
{
    if (!workspace_.addSource(rootDir.toUtf8().constData(), kind)) {
        return false;
    }
    dataSourceModel_.setSources(workspace_.sources());
    return true;
}

bool FileManagerController::removeDataSource(int row)
{
    if (row < 0) {
        return false;
    }
    if (!workspace_.removeSource(static_cast<std::size_t>(row))) {
        return false;
    }
    syncModelsFromWorkspace();
    return true;
}

void FileManagerController::setDataDir(const QString& dirPath)
{
    const std::string dirStd { dirPath.trimmed().toUtf8().toStdString() };
    applyDrainResult(workspace_.setDataDir(dirStd), false);
    loadUiPrefs();
    loadTraktAuth();
    loadPostProcess();
}

QString FileManagerController::dataDir() const
{
    const std::string& d { workspace_.dataDir() };
    return QString::fromUtf8(d.c_str(), static_cast<qsizetype>(d.size()));
}

QString FileManagerController::configPath() const
{
    const std::string& p { workspace_.configPath() };
    return QString::fromUtf8(p.c_str(), static_cast<qsizetype>(p.size()));
}

QString FileManagerController::catalogDbPath() const
{
    const std::string& p { workspace_.catalogDbPath() };
    return QString::fromUtf8(p.c_str(), static_cast<qsizetype>(p.size()));
}

void FileManagerController::updateScanSettings(const tfm::file::ScanSettings& settings)
{
    scanSettings_ = settings;
    workspace_.setScanSettings(settings);
    if (!settingsPath_.empty()) {
        const std::size_t slash { settingsPath_.rfind('/') };
        if (slash != std::string::npos && slash > 0U) {
            (void)fs_.createDirs(settingsPath_.substr(0U, slash));
        }
        (void)tfm::file::ScanSettings::save(fs_, settingsPath_, scanSettings_);
    }
    emit scanSettingsChanged();
}

void FileManagerController::updateMediaScanSettings(const tfm::media::MediaScanSettings& settings)
{
    mediaScanSettings_ = settings;
    workspace_.setMediaScanSettings(settings);
    if (!mediaSettingsPath_.empty()) {
        const std::size_t slash { mediaSettingsPath_.rfind('/') };
        if (slash != std::string::npos && slash > 0U) {
            (void)fs_.createDirs(mediaSettingsPath_.substr(0U, slash));
        }
        (void)tfm::media::MediaScanSettings::save(fs_, mediaSettingsPath_, mediaScanSettings_);
    }
    emit scanSettingsChanged();
}

void FileManagerController::updateFilesConfig(const tfm::media::FilesConfig& cfg)
{
    workspace_.setFilesConfig(cfg);
    scanSettings_ = workspace_.scanSettings();
    dataSourceModel_.setSources(workspace_.sources());
    emit scanSettingsChanged();
}

void FileManagerController::updateMoviesConfig(const tfm::media::MoviesConfig& cfg)
{
    workspace_.setMoviesConfig(cfg);
    mediaScanSettings_ = workspace_.mediaScanSettings();
    dataSourceModel_.setSources(workspace_.sources());
    emit scanSettingsChanged();
}

void FileManagerController::updateTvShowsConfig(const tfm::media::TvShowsConfig& cfg)
{
    workspace_.setTvShowsConfig(cfg);
    dataSourceModel_.setSources(workspace_.sources());
    emit scanSettingsChanged();
}

void FileManagerController::updateMusicConfig(const tfm::media::MusicConfig& cfg)
{
    workspace_.setMusicConfig(cfg);
    mediaScanSettings_ = workspace_.mediaScanSettings();
    dataSourceModel_.setSources(workspace_.sources());
    emit scanSettingsChanged();
}

void FileManagerController::selectMovie(int row)
{
    selectedKind_ = 1;
    selectedRow_ = row;
    const tfm::media::Movie* movie { movieModel_.movieAt(row) };
    if (movie == nullptr) {
        mediaFilesModel_.setFiles({ });
        selectedDetails_.clear();
        selectedInspector_ = { };
        emit selectedDetailsChanged(selectedDetails_);
        emit selectedInspectorChanged();
        return;
    }
    mediaFilesModel_.setFiles(movie->files);
    std::string root { };
    for (const tfm::media::ManagedDataSource& src : workspace_.sources()) {
        if (src.source.id == movie->sourceId) {
            root = src.source.rootPath;
            break;
        }
    }
    selectedInspector_ = tfm::media::MediaInspectorBuilder::fromMovie(*movie, root, &fs_);
    const std::string& details { selectedInspector_.detailsText };
    selectedDetails_ = QString::fromUtf8(details.c_str(), static_cast<qsizetype>(details.size()));
    emit selectedDetailsChanged(selectedDetails_);
    emit selectedInspectorChanged();
}

void FileManagerController::selectTvShow(int row)
{
    selectedKind_ = 2;
    selectedRow_ = row;
    const tfm::media::TvShow* show { tvShowModel_.showAt(row) };
    if (show == nullptr) {
        mediaFilesModel_.setFiles({ });
        selectedDetails_.clear();
        selectedInspector_ = { };
        emit selectedDetailsChanged(selectedDetails_);
        emit selectedInspectorChanged();
        return;
    }
    std::vector<tfm::media::MediaFile> allFiles { };
    for (const tfm::media::Season& s : show->seasons) {
        for (const tfm::media::Episode& ep : s.episodes) {
            for (const tfm::media::MediaFile& mf : ep.files) {
                allFiles.push_back(mf);
            }
        }
    }
    mediaFilesModel_.setFiles(std::move(allFiles));
    std::string root { };
    for (const tfm::media::ManagedDataSource& src : workspace_.sources()) {
        if (src.source.id == show->sourceId) {
            root = src.source.rootPath;
            break;
        }
    }
    selectedInspector_ = tfm::media::MediaInspectorBuilder::fromTvShow(*show, root, &fs_);
    const std::string& details { selectedInspector_.detailsText };
    selectedDetails_ = QString::fromUtf8(details.c_str(), static_cast<qsizetype>(details.size()));
    emit selectedDetailsChanged(selectedDetails_);
    emit selectedInspectorChanged();
}

void FileManagerController::selectSong(int row)
{
    selectedKind_ = 3;
    selectedRow_ = row;
    const tfm::media::Song* song { musicModel_.songAt(row) };
    if (song == nullptr) {
        mediaFilesModel_.setFiles({ });
        selectedDetails_.clear();
        selectedInspector_ = { };
        emit selectedDetailsChanged(selectedDetails_);
        emit selectedInspectorChanged();
        return;
    }
    if (!song->file.relativePath.empty()) {
        mediaFilesModel_.setFiles({ song->file });
    } else {
        mediaFilesModel_.setFiles({ });
    }
    std::string root { };
    for (const tfm::media::ManagedDataSource& src : workspace_.sources()) {
        if (src.source.id == song->sourceId) {
            root = src.source.rootPath;
            break;
        }
    }
    selectedInspector_ = tfm::media::MediaInspectorBuilder::fromSong(*song, root, &fs_);
    const std::string& details { selectedInspector_.detailsText };
    selectedDetails_ = QString::fromUtf8(details.c_str(), static_cast<qsizetype>(details.size()));
    emit selectedDetailsChanged(selectedDetails_);
    emit selectedInspectorChanged();
}

void FileManagerController::setSettingsPath(const QString& path)
{
    settingsPath_ = path.toUtf8().constData();
    if (!settingsPath_.empty()) {
        const std::size_t slash { settingsPath_.rfind('/') };
        mediaSettingsPath_ = (slash != std::string::npos)
            ? (settingsPath_.substr(0U, slash) + "/media_scan_settings.cfg")
            : std::string { "media_scan_settings.cfg" };

        tfm::file::ScanSettings loaded { };
        if (tfm::file::ScanSettings::load(fs_, settingsPath_, loaded) == tfm::file::FileError::Ok) {
            scanSettings_ = std::move(loaded);
            emit scanSettingsChanged();
        }
        tfm::media::MediaScanSettings loadedMedia { };
        if (tfm::media::MediaScanSettings::load(fs_, mediaSettingsPath_, loadedMedia) == tfm::file::FileError::Ok) {
            mediaScanSettings_ = std::move(loadedMedia);
            emit scanSettingsChanged();
        }
    }
}

std::vector<tfm::file::DeviceRootInfo> FileManagerController::detectedDevices() const
{
    std::vector<tfm::file::DeviceRootInfo> devices { };
    std::map<std::string, bool, std::less<>> seen { };
    for (const tfm::media::ManagedDataSource& src : workspace_.sources()) {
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
    workspace_.setScanSettings(scanSettings_);
    const std::size_t submitted { workspace_.scanAllSources() };
    if (submitted == 0U) {
        emit statusChanged(QStringLiteral("No enabled data sources configured"));
        return;
    }
    emit statusChanged(QStringLiteral("Scanning %1 source(s)...").arg(submitted));
}

bool FileManagerController::cancelTask(std::uint64_t taskId)
{
    const bool wsCancelled { workspace_.cancelTask(taskId) };
    const bool localCancelled { taskTracker_.cancelTask(taskId) };
    return wsCancelled || localCancelled;
}

void FileManagerController::cancelAllTasks()
{
    workspace_.cancelAllTasks();
    taskTracker_.cancelAll();
}

void FileManagerController::pruneFinishedTasks()
{
    workspace_.pruneFinishedTasks();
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
                fs_, rootStd, settingsCopy, cancel, entries, [this, jobId](const tfm::file::ScanProgress& prog) {
                    const std::string& activePath { prog.currentFile.empty() ? prog.currentDir : prog.currentFile };
                    const std::uint64_t total { (prog.dirsDiscovered > 0U) ? prog.dirsDiscovered : 1U };
                    taskTracker_.updateProgress(jobId, prog.dirsVisited, total, activePath);
                }) };

            if (cancel.isCanceled()) {
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Cancelled);
                return;
            }
            if (err != tfm::file::FileError::Ok) {
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Failed);
            } else {
                const std::uint64_t finalCount { entries.empty() ? 1U : static_cast<std::uint64_t>(entries.size()) };
                taskTracker_.updateProgress(jobId, finalCount, finalCount, "Done");
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Completed);
            }

            const int count { (err == tfm::file::FileError::Ok) ? static_cast<int>(entries.size()) : 0 };

            QMetaObject::invokeMethod(
                this,
                [this, rootStd, entries = std::move(entries), count]() mutable {
                    diskUsageTree_ = tfm::file::DiskUsageTree::buildSingle(rootStd, entries);
                    diskUsageRoot_ = 0U;
                    fileModel_.setEntries(std::move(entries));
                    emit diskUsageUpdated();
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


} // namespace tfm::qt
