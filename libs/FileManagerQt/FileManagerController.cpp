/// @file FileManagerController.cpp
/// @brief Implementation of FileManagerController Qt6 facade.
#include "FileManagerController.h"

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

#include "ArtworkDownloader.h"
#include "NfoCodec.h"
#include "ProcessPipe.h"
#include "RenamerEngine.h"
#include "ScrapeMatchSession.h"

#include "AppConfig.h"
#include "AsciiUtils.h"
#include "AspectRatioDetector.h"
#include "StillFrameGrabber.h"
#include "BackupRotator.h"
#include "BatchMediaRunner.h"
#include "BuiltinMediaProbe.h"
#include "CatalogSnapshotCodec.h"
#include "CancelToken.h"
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
#include "NfoCodec.h"
#include "MediaLibraryIndexer.h"
#include "OpenSubtitlesHash.h"
#include "PlatformPaths.h"
#include "RenameJournal.h"
#include "RenamerEngine.h"
#include "ScanSettings.h"
#include "SrtCodec.h"
#include "SubtitleDownloader.h"
#include "SyncEngine.h"
#include "SyncValueObjects.h"

namespace tfm::qt {

namespace {

[[nodiscard]] std::string joinRootRel(const std::string& root, const std::string& rel)
{
    if (root.empty() || rel.empty()) {
        return rel;
    }
    if (root.back() == '/' || root.back() == '\\') {
        return root + rel;
    }
    return root + "/" + rel;
}

} // namespace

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

void FileManagerController::reprobeMovies(const QList<int>& rows)
{
    if (rows.isEmpty()) {
        return;
    }
    std::map<std::uint64_t, std::string> sourceRoots { };
    for (const tfm::media::ManagedDataSource& src : workspace_.sources()) {
        sourceRoots[src.source.id.value()] = src.source.rootPath;
    }
    std::vector<tfm::media::Movie> movies { movieModel_.movies() };
    std::vector<std::size_t> targets { };
    for (const int r : rows) {
        if (r >= 0 && static_cast<std::size_t>(r) < movies.size()) {
            targets.push_back(static_cast<std::size_t>(r));
        }
    }
    if (targets.empty()) {
        return;
    }
    const auto job { taskTracker_.createTask(
        "Re-probe Movies", static_cast<std::uint64_t>(targets.size())) };
    const auto status { scheduler_.submit(
        [this, movies = std::move(movies), targets = std::move(targets),
            sourceRoots = std::move(sourceRoots), jobId = job.id](
            const tfm::file::CancelToken& cancel) mutable {
            taskTracker_.markRunning(jobId);
            const tfm::media::CompositeMediaProbe probe { };
            std::uint64_t done { 0U };
            std::uint64_t probedCount { 0U };
            for (const std::size_t idx : targets) {
                if (cancel.isCanceled()) {
                    taskTracker_.markFinished(jobId, tfm::file::TaskState::Cancelled);
                    return;
                }
                tfm::media::Movie& m { movies[idx] };
                const auto rootIt { sourceRoots.find(m.sourceId.value()) };
                const std::string root { (rootIt != sourceRoots.end()) ? rootIt->second : std::string { } };
                for (tfm::media::MediaFile& mf : m.files) {
                    if (mf.kind != tfm::file::MediaFileKind::Video) {
                        continue;
                    }
                    tfm::media::TechInfo info { };
                    if (probe.probe(fs_, joinRootRel(root, mf.relativePath), info) == tfm::media::ProbeError::Ok) {
                        mf.tech = std::move(info);
                        ++probedCount;
                    }
                }
                ++done;
                taskTracker_.updateProgress(jobId, done, static_cast<std::uint64_t>(targets.size()), "Probing");
            }
            taskTracker_.markFinished(jobId, tfm::file::TaskState::Completed);
            QMetaObject::invokeMethod(
                this,
                [this, movies = std::move(movies), probedCount]() mutable {
                    if (!workspace_.movies().empty()) {
                        workspace_.replaceMovies(movies);
                    }
                    movieModel_.setMovies(std::move(movies));
                    if (selectedKind_ == 1 && selectedRow_ >= 0) {
                        selectMovie(selectedRow_);
                    }
                    emit statusChanged(QStringLiteral("Re-probed %1 movie file(s)").arg(probedCount));
                },
                Qt::QueuedConnection);
        },
        job.cancel) };
    if (status != tfm::file::SubmitStatus::Accepted) {
        taskTracker_.markFinished(job.id, tfm::file::TaskState::Failed);
    }
}

void FileManagerController::reprobeSongs(const QList<int>& rows)
{
    if (rows.isEmpty()) {
        return;
    }
    std::map<std::uint64_t, std::string> sourceRoots { };
    for (const tfm::media::ManagedDataSource& src : workspace_.sources()) {
        sourceRoots[src.source.id.value()] = src.source.rootPath;
    }
    std::vector<tfm::media::Song> songs { musicModel_.songs() };
    std::vector<std::size_t> targets { };
    for (const int r : rows) {
        if (r >= 0 && static_cast<std::size_t>(r) < songs.size()) {
            targets.push_back(static_cast<std::size_t>(r));
        }
    }
    if (targets.empty()) {
        return;
    }
    const auto job { taskTracker_.createTask(
        "Re-probe Songs", static_cast<std::uint64_t>(targets.size())) };
    const auto status { scheduler_.submit(
        [this, songs = std::move(songs), targets = std::move(targets),
            sourceRoots = std::move(sourceRoots), jobId = job.id](
            const tfm::file::CancelToken& cancel) mutable {
            taskTracker_.markRunning(jobId);
            const tfm::media::CompositeMediaProbe probe { };
            std::uint64_t done { 0U };
            std::uint64_t probedCount { 0U };
            for (const std::size_t idx : targets) {
                if (cancel.isCanceled()) {
                    taskTracker_.markFinished(jobId, tfm::file::TaskState::Cancelled);
                    return;
                }
                tfm::media::Song& s { songs[idx] };
                const auto rootIt { sourceRoots.find(s.sourceId.value()) };
                const std::string root { (rootIt != sourceRoots.end()) ? rootIt->second : std::string { } };
                if (!s.file.relativePath.empty()) {
                    tfm::media::TechInfo info { };
                    if (probe.probe(fs_, joinRootRel(root, s.file.relativePath), info) == tfm::media::ProbeError::Ok) {
                        s.file.tech = std::move(info);
                        if (s.file.tech.durationMs > 0U) {
                            s.durationSec = static_cast<std::uint32_t>(s.file.tech.durationMs / 1000U);
                        }
                        ++probedCount;
                    }
                }
                ++done;
                taskTracker_.updateProgress(jobId, done, static_cast<std::uint64_t>(targets.size()), "Probing");
            }
            taskTracker_.markFinished(jobId, tfm::file::TaskState::Completed);
            QMetaObject::invokeMethod(
                this,
                [this, songs = std::move(songs), probedCount]() mutable {
                    if (!workspace_.songs().empty()) {
                        workspace_.replaceSongs(songs);
                    }
                    musicModel_.setSongs(std::move(songs));
                    if (selectedKind_ == 3 && selectedRow_ >= 0) {
                        selectSong(selectedRow_);
                    }
                    emit statusChanged(QStringLiteral("Re-probed %1 song(s)").arg(probedCount));
                },
                Qt::QueuedConnection);
        },
        job.cancel) };
    if (status != tfm::file::SubmitStatus::Accepted) {
        taskTracker_.markFinished(job.id, tfm::file::TaskState::Failed);
    }
}

void FileManagerController::detectMovieAspect(const QList<int>& rows)
{
    if (rows.isEmpty()) {
        return;
    }
    std::map<std::uint64_t, std::string> sourceRoots { };
    for (const tfm::media::ManagedDataSource& src : workspace_.sources()) {
        sourceRoots[src.source.id.value()] = src.source.rootPath;
    }
    std::vector<tfm::media::Movie> movies { movieModel_.movies() };
    std::vector<std::size_t> targets { };
    for (const int r : rows) {
        if (r >= 0 && static_cast<std::size_t>(r) < movies.size()) {
            targets.push_back(static_cast<std::size_t>(r));
        }
    }
    if (targets.empty()) {
        return;
    }
    const std::string ffmpegBin { workspace_.moduleConfigs().app.ffmpegPath };
    const std::string gstBin { workspace_.moduleConfigs().app.gstreamerPath };
    const auto job { taskTracker_.createTask(
        "Detect Aspect Ratio", static_cast<std::uint64_t>(targets.size())) };
    const auto status { scheduler_.submit(
        [this, movies = std::move(movies), targets = std::move(targets),
            sourceRoots = std::move(sourceRoots), ffmpegBin, gstBin, jobId = job.id](
            const tfm::file::CancelToken& cancel) mutable {
            taskTracker_.markRunning(jobId);
            tfm::media::AspectDetectOpts opts { };
            opts.ffmpegBinary = ffmpegBin;
            opts.gstLaunchBinary = gstBin;
            std::uint64_t done { 0U };
            std::uint64_t detectedCount { 0U };
            for (const std::size_t idx : targets) {
                if (cancel.isCanceled()) {
                    taskTracker_.markFinished(jobId, tfm::file::TaskState::Cancelled);
                    return;
                }
                tfm::media::Movie& m { movies[idx] };
                const auto rootIt { sourceRoots.find(m.sourceId.value()) };
                const std::string root { (rootIt != sourceRoots.end()) ? rootIt->second : std::string { } };
                for (tfm::media::MediaFile& mf : m.files) {
                    if (mf.kind != tfm::file::MediaFileKind::Video) {
                        continue;
                    }
                    tfm::media::AspectRatioResult res { };
                    if (tfm::media::AspectRatioDetector::detect(
                            fs_, joinRootRel(root, mf.relativePath), mf.tech, opts, cancel, res) ==
                        tfm::media::AspectDetectError::Ok) {
                        const double ar { (res.snappedAspectRatio > 0.0) ? res.snappedAspectRatio : res.rawAspectRatio };
                        if (ar > 0.0) {
                            mf.tech.aspectRatio = ar;
                            ++detectedCount;
                        }
                    }
                }
                ++done;
                taskTracker_.updateProgress(jobId, done, static_cast<std::uint64_t>(targets.size()), "Detecting");
            }
            taskTracker_.markFinished(jobId, tfm::file::TaskState::Completed);
            QMetaObject::invokeMethod(
                this,
                [this, movies = std::move(movies), detectedCount]() mutable {
                    if (!workspace_.movies().empty()) {
                        workspace_.replaceMovies(movies);
                    }
                    movieModel_.setMovies(std::move(movies));
                    if (selectedKind_ == 1 && selectedRow_ >= 0) {
                        selectMovie(selectedRow_);
                    }
                    emit statusChanged(QStringLiteral("Detected aspect ratio for %1 movie(s)").arg(detectedCount));
                },
                Qt::QueuedConnection);
        },
        job.cancel) };
    if (status != tfm::file::SubmitStatus::Accepted) {
        taskTracker_.markFinished(job.id, tfm::file::TaskState::Failed);
    }
}

void FileManagerController::grabMovieStill(
    const QList<int>& rows, std::size_t count, tfm::media::StillImageFormat format)
{
    std::vector<tfm::media::Movie> movies { movieModel_.movies() };
    std::vector<std::size_t> targets { };
    for (const int r : rows) {
        if (r >= 0 && static_cast<std::size_t>(r) < movies.size()) {
            targets.push_back(static_cast<std::size_t>(r));
        }
    }
    if (targets.empty()) {
        return;
    }

    std::map<std::uint64_t, std::string> sourceRoots { };
    for (const tfm::media::ManagedDataSource& src : workspace_.sources()) {
        sourceRoots[src.source.id.value()] = src.source.rootPath;
    }
    const std::string ffmpegBin { workspace_.moduleConfigs().app.ffmpegPath };
    const std::string gstBin { workspace_.moduleConfigs().app.gstreamerPath };
    const auto job { taskTracker_.createTask(
        "Grab Still / Thumb", static_cast<std::uint64_t>(targets.size())) };
    const auto status { scheduler_.submit(
        [this, movies = std::move(movies), targets = std::move(targets),
            sourceRoots = std::move(sourceRoots), count, format, ffmpegBin, gstBin, jobId = job.id](
            const tfm::file::CancelToken& cancel) mutable {
            taskTracker_.markRunning(jobId);
            tfm::media::StillGrabOpts opts { };
            opts.format = format;
            opts.collision = tfm::media::StillCollisionPolicy::Overwrite;
            opts.ffmpegBinary = ffmpegBin;
            opts.gstLaunchBinary = gstBin;

            std::uint64_t done { 0U };
            int grabbedCount { 0 };
            for (const std::size_t idx : targets) {
                if (cancel.isCanceled()) {
                    taskTracker_.markFinished(jobId, tfm::file::TaskState::Cancelled);
                    return;
                }
                tfm::media::Movie& m { movies[idx] };
                const auto rootIt { sourceRoots.find(m.sourceId.value()) };
                const std::string root { (rootIt != sourceRoots.end()) ? rootIt->second : std::string { } };
                for (const tfm::media::MediaFile& mf : m.files) {
                    if (mf.kind != tfm::file::MediaFileKind::Video) {
                        continue;
                    }
                    const std::string fullPath { joinRootRel(root, mf.relativePath) };
                    const std::size_t slash { fullPath.find_last_of("/\\") };
                    const std::string outDir { (slash == std::string::npos) ? std::string { "." } : fullPath.substr(0U, slash) };
                    const std::string base { (slash == std::string::npos) ? fullPath : fullPath.substr(slash + 1U) };
                    const std::size_t dot { base.rfind('.') };
                    const std::string stem { (dot == std::string::npos || dot == 0U) ? base : base.substr(0U, dot) };
                    std::vector<tfm::media::StillGrabResult> saved { };
                    if (tfm::media::StillFrameGrabber::grabBatch(
                            fs_, fullPath, mf.tech.durationMs, count, outDir, stem, opts, cancel, saved) ==
                        tfm::media::StillGrabError::Ok) {
                        for (const tfm::media::StillGrabResult& sr : saved) {
                            tfm::media::ArtworkRef art { };
                            art.urlOrPath = sr.savedPath;
                            art.kind = (count <= 1U) ? tfm::media::ArtworkKind::Thumb : tfm::media::ArtworkKind::Fanart;
                            m.artwork.push_back(std::move(art));
                            ++grabbedCount;
                        }
                    }
                    break;
                }
                ++done;
                taskTracker_.updateProgress(jobId, done, static_cast<std::uint64_t>(targets.size()), "Grabbing still");
            }
            taskTracker_.markFinished(jobId, tfm::file::TaskState::Completed);
            QMetaObject::invokeMethod(
                this,
                [this, movies = std::move(movies), grabbedCount]() mutable {
                    if (grabbedCount > 0 && !workspace_.movies().empty()) {
                        workspace_.replaceMovies(movies);
                        movieModel_.setMovies(std::move(movies));
                    }
                    emit stillGrabCompleted(grabbedCount);
                    emit statusChanged(QStringLiteral("Grabbed %1 still(s)").arg(grabbedCount));
                },
                Qt::QueuedConnection);
        },
        job.cancel) };
    if (status != tfm::file::SubmitStatus::Accepted) {
        taskTracker_.markFinished(job.id, tfm::file::TaskState::Failed);
    }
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

int FileManagerController::applyBulkMovieEdit(const QList<int>& rows,
    const tfm::media::BulkEditPatch& patch)
{
    std::vector<std::size_t> indices { };
    indices.reserve(static_cast<std::size_t>(rows.size()));
    for (const int r : rows) {
        if (r >= 0) {
            indices.push_back(static_cast<std::size_t>(r));
        }
    }
    std::vector<tfm::media::Movie> movies { movieModel_.movies() };
    const tfm::media::BulkEditReport rep {
        tfm::media::BulkMetadataEditor::applyMovies(movies, indices, patch) };
    if (rep.itemsModified > 0U) {
        if (!workspace_.movies().empty()) {
            workspace_.replaceMovies(movies);
        }
        movieModel_.setMovies(std::move(movies));
    }
    const int modified { static_cast<int>(rep.itemsModified) };
    emit bulkEditCompleted(modified);
    emit statusChanged(QStringLiteral("Bulk edit: updated %1 movie(s)").arg(modified));
    return modified;
}

int FileManagerController::applyBulkShowEdit(const QList<int>& rows,
    const tfm::media::BulkEditPatch& patch)
{
    std::vector<std::size_t> indices { };
    indices.reserve(static_cast<std::size_t>(rows.size()));
    for (const int r : rows) {
        if (r >= 0) {
            indices.push_back(static_cast<std::size_t>(r));
        }
    }
    std::vector<tfm::media::TvShow> shows { tvShowModel_.shows() };
    const tfm::media::BulkEditReport rep {
        tfm::media::BulkMetadataEditor::applyShows(shows, indices, patch) };
    if (rep.itemsModified > 0U) {
        if (!workspace_.shows().empty()) {
            workspace_.replaceShows(shows);
        }
        tvShowModel_.setShows(std::move(shows));
    }
    const int modified { static_cast<int>(rep.itemsModified) };
    emit bulkEditCompleted(modified);
    emit statusChanged(QStringLiteral("Bulk edit: updated %1 TV show(s)").arg(modified));
    return modified;
}

int FileManagerController::applyBulkMusicEdit(const QList<int>& rows,
    const tfm::media::BulkEditPatch& patch)
{
    std::vector<tfm::media::Song> songs { musicModel_.songs() };
    std::vector<std::size_t> indices { };
    indices.reserve(static_cast<std::size_t>(rows.size()));
    for (const int r : rows) {
        if (r >= 0) {
            indices.push_back(static_cast<std::size_t>(r));
        }
    }
    const tfm::media::BulkEditReport rep {
        tfm::media::BulkMetadataEditor::applySongs(songs, indices, patch) };
    if (rep.itemsModified > 0U) {
        if (!workspace_.songs().empty()) {
            workspace_.replaceSongs(songs);
        }
        musicModel_.setSongs(std::move(songs));
    }
    const int modified { static_cast<int>(rep.itemsModified) };
    emit bulkEditCompleted(modified);
    emit statusChanged(QStringLiteral("Bulk edit: updated %1 song(s)").arg(modified));
    return modified;
}

void FileManagerController::enqueueBatchNfoWrite(const QString& rootDir, const QList<int>& movieRows)
{
    std::vector<tfm::media::Movie> selected { };
    const auto& allMovies { movieModel_.movies() };
    for (const int r : movieRows) {
        if (r >= 0 && static_cast<std::size_t>(r) < allMovies.size()) {
            selected.push_back(allMovies[static_cast<std::size_t>(r)]);
        }
    }
    if (selected.empty()) {
        return;
    }

    tfm::media::NfoDialect nfoDialect { tfm::media::NfoDialect::Kodi };
    (void)tfm::media::NfoCodec::parseDialect(workspace_.moduleConfigs().movies.nfoFormat, nfoDialect);
    const tfm::media::NfoWriteOpts nfoOpts { nfoDialect, false, true };
    const tfm::media::NfoNamingPolicy namingPol { workspace_.moduleConfigs().movies.toNfoNamingPolicy() };

    const std::string rootStd { rootDir.toUtf8().constData() };
    const std::uint64_t total { static_cast<std::uint64_t>(selected.size()) };
    const tfm::file::TrackedHandle job { taskTracker_.createTask("Batch Write NFO", total) };
    emit statusChanged(QStringLiteral("Queued batch NFO write for %1 movie(s)").arg(static_cast<int>(total)));

    const auto status { scheduler_.submit(
        [this, rootStd, selected = std::move(selected), nfoOpts, namingPol, jobId = job.id, total](
            const tfm::file::CancelToken& cancel) {
            taskTracker_.markRunning(jobId);
            const tfm::media::BatchRunResult res { tfm::media::BatchMediaRunner::writeMovieNfos(
                fs_, rootStd, selected, cancel,
                [this, jobId, total](std::size_t done, std::size_t, std::string_view label) {
                    taskTracker_.updateProgress(jobId, static_cast<std::uint64_t>(done), total,
                        std::string { label });
                },
                nfoOpts, namingPol) };
            if (res.canceled) {
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Cancelled);
            } else if (res.failed > 0U && res.succeeded == 0U) {
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Failed);
            } else {
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Completed);
            }
            QMetaObject::invokeMethod(
                this,
                [this, ok = static_cast<int>(res.succeeded), fail = static_cast<int>(res.failed)]() {
                    refreshTaskModel();
                    emit statusChanged(QStringLiteral("Batch NFO complete: %1 ok, %2 failed")
                            .arg(ok)
                            .arg(fail));
                },
                Qt::QueuedConnection);
        },
        job.cancel) };
    if (status != tfm::file::SubmitStatus::Accepted) {
        taskTracker_.markFinished(job.id, tfm::file::TaskState::Failed);
    }
    refreshTaskModel();
}

void FileManagerController::enqueueBatchRename(const QString& rootDir,
    const QList<int>& movieRows, const QString& tmpl, bool applyChanges)
{
    std::vector<tfm::media::Movie> selected { };
    const auto& allMovies { movieModel_.movies() };
    for (const int r : movieRows) {
        if (r >= 0 && static_cast<std::size_t>(r) < allMovies.size()) {
            selected.push_back(allMovies[static_cast<std::size_t>(r)]);
        }
    }
    if (selected.empty() || tmpl.trimmed().isEmpty()) {
        return;
    }

    const std::string rootStd { rootDir.toUtf8().constData() };
    const std::string tmplStd { tmpl.trimmed().toUtf8().constData() };
    const std::string journalPath { tfm::file::RenameJournalStore::defaultPath(workspace_.dataDir()) };
    const std::uint64_t total { static_cast<std::uint64_t>(selected.size()) };
    const tfm::file::TrackedHandle job { taskTracker_.createTask("Batch Rename", total) };
    emit statusChanged(QStringLiteral("Queued batch rename for %1 movie(s)").arg(static_cast<int>(total)));

    const auto status { scheduler_.submit(
        [this, rootStd, tmplStd, applyChanges, journalPath, selected = std::move(selected), jobId = job.id, total](
            const tfm::file::CancelToken& cancel) {
            taskTracker_.markRunning(jobId);
            const tfm::media::BatchRunResult res { tfm::media::BatchMediaRunner::renameMovies(
                fs_, rootStd, selected, tmplStd, applyChanges, cancel,
                [this, jobId, total](std::size_t done, std::size_t, std::string_view label) {
                    taskTracker_.updateProgress(jobId, static_cast<std::uint64_t>(done), total,
                        std::string { label });
                },
                journalPath) };
            if (res.canceled) {
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Cancelled);
            } else if (res.failed > 0U && res.succeeded == 0U) {
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Failed);
            } else {
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Completed);
            }
            QMetaObject::invokeMethod(
                this,
                [this, ok = static_cast<int>(res.succeeded), fail = static_cast<int>(res.failed)]() {
                    refreshTaskModel();
                    emit statusChanged(QStringLiteral("Batch rename complete: %1 ok, %2 failed")
                            .arg(ok)
                            .arg(fail));
                },
                Qt::QueuedConnection);
        },
        job.cancel) };
    if (status != tfm::file::SubmitStatus::Accepted) {
        taskTracker_.markFinished(job.id, tfm::file::TaskState::Failed);
    }
    refreshTaskModel();
}

void FileManagerController::enqueueBatchShowNfoWrite(const QString& rootDir,
                                                     const QList<int>& showRows)
{
    std::vector<tfm::media::TvShow> selected { };
    const auto& allShows { tvShowModel_.shows() };
    std::uint64_t total { 0U };
    for (const int r : showRows) {
        if (r < 0 || static_cast<std::size_t>(r) >= allShows.size()) {
            continue;
        }
        const tfm::media::TvShow& show { allShows[static_cast<std::size_t>(r)] };
        total += 1U;
        for (const tfm::media::Season& s : show.seasons) {
            for (const tfm::media::Episode& ep : s.episodes) {
                if (!ep.files.empty()) {
                    total += 1U;
                }
            }
        }
        selected.push_back(show);
    }
    if (selected.empty()) {
        return;
    }

    tfm::media::NfoDialect nfoDialect { tfm::media::NfoDialect::Kodi };
    (void)tfm::media::NfoCodec::parseDialect(workspace_.moduleConfigs().movies.nfoFormat, nfoDialect);
    const tfm::media::NfoWriteOpts nfoOpts { nfoDialect, false, true };

    const std::string rootStd { rootDir.toUtf8().constData() };
    const tfm::file::TrackedHandle job { taskTracker_.createTask("Batch Write Show NFO", total) };
    emit statusChanged(
        QStringLiteral("Queued batch NFO write for %1 show(s)").arg(static_cast<int>(selected.size())));

    const auto status { scheduler_.submit(
        [this, rootStd, selected = std::move(selected), nfoOpts, jobId = job.id, total](
            const tfm::file::CancelToken& cancel) {
            taskTracker_.markRunning(jobId);
            const tfm::media::BatchRunResult res { tfm::media::BatchMediaRunner::writeShowNfos(
                fs_, rootStd, selected, cancel,
                [this, jobId, total](std::size_t done, std::size_t, std::string_view label) {
                    taskTracker_.updateProgress(jobId, static_cast<std::uint64_t>(done), total,
                        std::string { label });
                },
                nfoOpts) };
            if (res.canceled) {
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Cancelled);
            } else if (res.failed > 0U && res.succeeded == 0U) {
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Failed);
            } else {
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Completed);
            }
            QMetaObject::invokeMethod(
                this,
                [this, ok = static_cast<int>(res.succeeded), fail = static_cast<int>(res.failed)]() {
                    refreshTaskModel();
                    emit statusChanged(QStringLiteral("Batch show NFO complete: %1 ok, %2 failed")
                            .arg(ok)
                            .arg(fail));
                },
                Qt::QueuedConnection);
        },
        job.cancel) };
    if (status != tfm::file::SubmitStatus::Accepted) {
        taskTracker_.markFinished(job.id, tfm::file::TaskState::Failed);
    }
    refreshTaskModel();
}

void FileManagerController::enqueueBatchShowRename(const QString& rootDir,
                                                   const QList<int>& showRows,
                                                   const QString& tmpl,
                                                   bool applyChanges)
{
    std::vector<tfm::media::TvShow> selected { };
    const auto& allShows { tvShowModel_.shows() };
    std::uint64_t total { 0U };
    for (const int r : showRows) {
        if (r < 0 || static_cast<std::size_t>(r) >= allShows.size()) {
            continue;
        }
        const tfm::media::TvShow& show { allShows[static_cast<std::size_t>(r)] };
        for (const tfm::media::Season& s : show.seasons) {
            for (const tfm::media::Episode& ep : s.episodes) {
                if (!ep.files.empty()) {
                    total += 1U;
                }
            }
        }
        selected.push_back(show);
    }
    if (selected.empty()) {
        return;
    }

    const std::string rootStd { rootDir.toUtf8().constData() };
    const std::string tmplStd { tmpl.trimmed().toUtf8().constData() };
    const std::string journalPath { tfm::file::RenameJournalStore::defaultPath(workspace_.dataDir()) };
    const tfm::file::TrackedHandle job { taskTracker_.createTask("Batch Episode Rename", total) };
    emit statusChanged(
        QStringLiteral("Queued batch episode rename for %1 show(s)").arg(static_cast<int>(selected.size())));

    const auto status { scheduler_.submit(
        [this, rootStd, tmplStd, applyChanges, journalPath, selected = std::move(selected), jobId = job.id, total](
            const tfm::file::CancelToken& cancel) {
            taskTracker_.markRunning(jobId);
            const tfm::media::BatchRunResult res { tfm::media::BatchMediaRunner::renameEpisodes(
                fs_, rootStd, selected, tmplStd, applyChanges, cancel,
                [this, jobId, total](std::size_t done, std::size_t, std::string_view label) {
                    taskTracker_.updateProgress(jobId, static_cast<std::uint64_t>(done), total,
                        std::string { label });
                },
                journalPath) };
            if (res.canceled) {
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Cancelled);
            } else if (res.failed > 0U && res.succeeded == 0U) {
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Failed);
            } else {
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Completed);
            }
            QMetaObject::invokeMethod(
                this,
                [this, ok = static_cast<int>(res.succeeded), fail = static_cast<int>(res.failed)]() {
                    refreshTaskModel();
                    emit statusChanged(QStringLiteral("Batch episode rename complete: %1 ok, %2 failed")
                            .arg(ok)
                            .arg(fail));
                },
                Qt::QueuedConnection);
        },
        job.cancel) };
    if (status != tfm::file::SubmitStatus::Accepted) {
        taskTracker_.markFinished(job.id, tfm::file::TaskState::Failed);
    }
    refreshTaskModel();
}

namespace {

std::vector<tfm::media::ExportRow> collectExportRows(
    tfm::media::ExportCatalogKind kind,
    const MovieTableModel& movies,
    const TvShowTableModel& shows,
    const MusicTableModel& music,
    const FileTableModel& files)
{
    if (kind == tfm::media::ExportCatalogKind::Movies) {
        return tfm::media::CatalogExporter::fromMovies(movies.movies());
    }
    if (kind == tfm::media::ExportCatalogKind::TvShows) {
        return tfm::media::CatalogExporter::fromShows(shows.shows());
    }
    if (kind == tfm::media::ExportCatalogKind::Music) {
        return tfm::media::CatalogExporter::fromSongs(music.songs());
    }
    return tfm::media::CatalogExporter::fromFiles(files.entries());
}

} // namespace

QString FileManagerController::previewExport(tfm::media::ExportCatalogKind kind,
    tfm::media::ExportFormat format, const QString& customRowTpl, int maxRows) const
{
    std::vector<tfm::media::ExportRow> rows {
        collectExportRows(kind, movieModel_, tvShowModel_, musicModel_, fileModel_) };
    if (maxRows > 0 && rows.size() > static_cast<std::size_t>(maxRows)) {
        rows.resize(static_cast<std::size_t>(maxRows));
    }

    tfm::media::ExportOptions opts { };
    opts.format = format;
    opts.catalogKind = kind;
    if (format == tfm::media::ExportFormat::CustomTemplate) {
        opts.customTemplate.row = customRowTpl.toUtf8().toStdString();
        opts.customTemplate.escapeFormat = tfm::media::ExportFormat::Markdown;
    }

    std::string rendered { };
    if (!tfm::media::CatalogExporter::render(rows, opts, rendered)) {
        return QStringLiteral("Invalid or empty custom template");
    }
    return QString::fromUtf8(rendered.c_str(), static_cast<qsizetype>(rendered.size()));
}

bool FileManagerController::exportCatalog(tfm::media::ExportCatalogKind kind,
    tfm::media::ExportFormat format, const QString& outPath, const QString& customRowTpl)
{
    const std::string pathStd { outPath.trimmed().toUtf8().toStdString() };
    if (pathStd.empty()) {
        emit statusChanged(QStringLiteral("Export aborted: output file path is empty"));
        return false;
    }

    const std::vector<tfm::media::ExportRow> rows {
        collectExportRows(kind, movieModel_, tvShowModel_, musicModel_, fileModel_) };

    tfm::media::ExportOptions opts { };
    opts.format = format;
    opts.catalogKind = kind;
    if (format == tfm::media::ExportFormat::CustomTemplate) {
        opts.customTemplate.row = customRowTpl.toUtf8().toStdString();
        opts.customTemplate.escapeFormat = tfm::media::ExportFormat::Markdown;
    }

    const tfm::file::FileError err {
        tfm::media::CatalogExporter::exportToFile(fs_, pathStd, rows, opts) };
    if (err != tfm::file::FileError::Ok) {
        emit statusChanged(QStringLiteral("Catalog export failed"));
        return false;
    }

    emit statusChanged(QStringLiteral("Exported %1 item(s) to %2")
            .arg(static_cast<int>(rows.size()))
            .arg(outPath.trimmed()));
    return true;
}

void FileManagerController::startExactDupScan(tfm::file::ExactCompareStrategy strategy)
{
    workspace_.setScanSettings(scanSettings_);
    if (!workspace_.scanExactDups(strategy)) {
        duplicateModel_.clear();
        emit duplicatesUpdated(0, 0);
        emit statusChanged(QStringLiteral("No enabled data sources to scan for duplicates"));
        return;
    }
    emit statusChanged(QStringLiteral("Scanning exact duplicates..."));
}

void FileManagerController::startMediaDupScan(
    tfm::media::MediaDupFilter filter, tfm::media::MediaDecoderBackend backend, float minConfidence)
{
    std::vector<std::string> roots { };
    for (const tfm::media::ManagedDataSource& src : workspace_.sources()) {
        if (src.enabled && !src.source.rootPath.empty()) {
            roots.push_back(src.source.rootPath);
        }
    }
    if (roots.empty()) {
        duplicateModel_.clear();
        emit duplicatesUpdated(0, 0);
        emit statusChanged(QStringLiteral("No enabled data sources to scan for media duplicates"));
        return;
    }

    const tfm::file::ScanSettings settingsCopy { scanSettings_ };
    const tfm::media::MediaScanSettings mediaCfgCopy { mediaScanSettings_ };
    const tfm::file::TrackedHandle job { taskTracker_.createTask("Media Duplicate Scan", 1U) };
    emit statusChanged(QStringLiteral("Scanning media duplicates..."));

    const auto status { scheduler_.submit(
        [this, roots, settingsCopy, mediaCfgCopy, filter, backend, minConfidence, jobId = job.id](
            const tfm::file::CancelToken& cancel) {
            taskTracker_.markRunning(jobId);
            std::vector<tfm::file::ScanRootResult> scanResults { };
            const tfm::file::FileError scanErr { tfm::file::FileScanner::scanMulti(
                fs_, roots, settingsCopy, cancel, scanResults) };

            tfm::media::MediaDupReport report { };
            tfm::file::FileError dupErr { scanErr };
            if (scanErr == tfm::file::FileError::Ok) {
                tfm::media::BuiltinMediaProbe probe { };
                std::vector<tfm::media::MediaDupCandidate> candidates { };
                for (std::size_t r { 0U }; r < scanResults.size(); ++r) {
                    const tfm::file::ScanRootResult& rr { scanResults[r] };
                    for (const tfm::file::ScannedEntry& entry : rr.entries) {
                        if (entry.stat.isDirectory) {
                            continue;
                        }
                        const bool isVid { entry.kind == tfm::file::MediaFileKind::Video };
                        const bool isAud { entry.kind == tfm::file::MediaFileKind::Audio };
                        if (!isVid && !isAud) {
                            continue;
                        }
                        tfm::media::MediaDupCandidate cand { };
                        cand.kind = isVid ? tfm::media::MediaDupKind::Video : tfm::media::MediaDupKind::Audio;
                        cand.sourceId = tfm::media::MediaId { static_cast<std::uint64_t>(r + 1U) };
                        cand.relativePath = entry.path.str();
                        cand.fullPath = rr.rootDir + "/" + cand.relativePath;
                        cand.fileSize = tfm::file::FileSize { entry.stat.sizeBytes };
                        cand.mtime = tfm::file::FileTimestamp { entry.stat.mtimeMs };
                        (void)probe.probe(fs_, cand.fullPath, cand.tech);

                        std::string_view stem { cand.relativePath };
                        const std::size_t slash { stem.find_last_of('/') };
                        if (slash != std::string_view::npos) {
                            stem = stem.substr(slash + 1U);
                        }
                        const std::size_t dot { stem.find_last_of('.') };
                        if (dot != std::string_view::npos && dot > 0U) {
                            stem = stem.substr(0U, dot);
                        }
                        cand.title = mediaCfgCopy.cleanTitle(stem);
                        candidates.push_back(std::move(cand));
                    }
                }

                auto decoder { tfm::media::MediaFingerprinter::createDecoder(backend) };
                tfm::media::MediaDupOptions opts { };
                opts.filter = filter;
                opts.minConfidence = minConfidence;
                opts.perceptualMode = (backend == tfm::media::MediaDecoderBackend::BuiltinOnly)
                    ? tfm::media::PerceptualMode::MetadataOnly
                    : tfm::media::PerceptualMode::Enabled;
                opts.scanSettings = mediaCfgCopy;

                dupErr = tfm::media::MediaDuplicateFinder::find(fs_, decoder.get(), nullptr, candidates, opts, cancel,
                    report, [this, jobId](const tfm::media::MediaDupProgress& p) {
                        const std::uint64_t tot { (p.total > 0U) ? p.total : 1U };
                        taskTracker_.updateProgress(jobId, p.completed, tot, "Analyzing");
                    });
            }

            if (cancel.isCanceled()) {
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Cancelled);
                return;
            }
            taskTracker_.markFinished(jobId,
                (dupErr == tfm::file::FileError::Ok) ? tfm::file::TaskState::Completed : tfm::file::TaskState::Failed);

            QMetaObject::invokeMethod(
                this,
                [this, report = std::move(report)]() {
                    duplicateModel_.setMediaReport(report);
                    const int groups { static_cast<int>(duplicateModel_.groupCount()) };
                    const qint64 reclaim { static_cast<qint64>(duplicateModel_.totalReclaimableBytes()) };
                    emit duplicatesUpdated(groups, reclaim);
                    emit statusChanged(QStringLiteral("Media duplicates: %1 group(s), reclaimable %2")
                            .arg(groups)
                            .arg(QString::fromStdString(tfm::file::formatFileSize(report.totalReclaimableBytes))));
                },
                Qt::QueuedConnection);
        },
        job.cancel) };

    if (status != tfm::file::SubmitStatus::Accepted) {
        taskTracker_.markFinished(job.id, tfm::file::TaskState::Failed);
    }
}

int FileManagerController::removeSelectedDuplicates(tfm::file::DeleteMode mode)
{
    const std::vector<std::string> targets { duplicateModel_.checkedPaths() };
    std::vector<std::string> removed { };
    removed.reserve(targets.size());
    for (const std::string& path : targets) {
        const tfm::file::FileError err {
            (mode == tfm::file::DeleteMode::MoveToTrash)
                ? fs_.moveToTrash(path)
                : fs_.removeFile(path) };
        if (err == tfm::file::FileError::Ok) {
            removed.push_back(path);
        }
    }
    if (!removed.empty()) {
        duplicateModel_.removePaths(removed);
        const int groups { static_cast<int>(duplicateModel_.groupCount()) };
        const qint64 reclaim { static_cast<qint64>(duplicateModel_.totalReclaimableBytes()) };
        emit duplicatesUpdated(groups, reclaim);
        const QString statusMsg {
            (mode == tfm::file::DeleteMode::MoveToTrash)
                ? QStringLiteral("Moved %1 duplicate file(s) to Trash").arg(static_cast<int>(removed.size()))
                : QStringLiteral("Deleted %1 duplicate file(s)").arg(static_cast<int>(removed.size())) };
        emit statusChanged(statusMsg);
    }
    return static_cast<int>(removed.size());
}

void FileManagerController::zoomDiskUsage(std::uint32_t nodeIdx)
{
    const tfm::file::DiskNode* const node { diskUsageTree_.nodeAt(nodeIdx) };
    if (node == nullptr || !node->isDirectory) {
        return;
    }
    diskUsageRoot_ = nodeIdx;
    emit diskUsageUpdated();
}

void FileManagerController::zoomDiskUsageUp()
{
    const tfm::file::DiskNode* const node { diskUsageTree_.nodeAt(diskUsageRoot_) };
    if (node == nullptr || node->parentIdx == tfm::file::kInvalidDiskNode) {
        return;
    }
    diskUsageRoot_ = node->parentIdx;
    emit diskUsageUpdated();
}

void FileManagerController::resetDiskUsageZoom()
{
    diskUsageRoot_ = 0U;
    emit diskUsageUpdated();
}

QString FileManagerController::computeSubHash(const QString& videoPath) const
{
    std::uint64_t hashVal { 0U };
    std::uint64_t sizeVal { 0U };
    const std::string pathStd { videoPath.toUtf8().constData() };
    if (tfm::scraper::OpenSubtitlesHash::compute(fs_, pathStd, hashVal, sizeVal) != tfm::file::FileError::Ok) {
        return QString { };
    }
    return QString::fromStdString(tfm::scraper::OpenSubtitlesHash::toHex(hashVal));
}

QString FileManagerController::saveSubSidecar(const QString& videoPath, int row, const QString& payload,
    tfm::scraper::SubtitleCollisionPolicy collision, tfm::scraper::HiSuffixPolicy hiPolicy)
{
    const tfm::scraper::SubtitleResult* const sub { subtitleModel_.at(row) };
    if (sub == nullptr) {
        return QString { };
    }
    const std::string pathStd { videoPath.toUtf8().constData() };
    const std::string bodyStd { payload.toUtf8().constData() };
    std::string savedPath { };
    if (tfm::scraper::SubtitleDownloader::saveSidecar(fs_, pathStd, *sub, bodyStd, collision, hiPolicy, savedPath)
        != tfm::file::FileError::Ok) {
        return QString { };
    }
    emit statusChanged(QStringLiteral("Saved subtitle: %1").arg(QString::fromUtf8(savedPath.c_str())));
    return QString::fromUtf8(savedPath.c_str());
}

void FileManagerController::startLiveSubGen(const QString& videoPath, const QString& modelPath, const QString& language,
    tfm::media::AsrTaskMode taskMode, tfm::media::AsrBackend backend)
{
    const std::string vidStd { videoPath.toUtf8().constData() };
    const std::string modelStd { modelPath.toUtf8().constData() };
    const std::string langStd { language.toUtf8().constData() };
    const tfm::file::TrackedHandle job { taskTracker_.createTask("Live Subtitles", 1U) };
    emit statusChanged(QStringLiteral("Generating live subtitles..."));

    const auto status { scheduler_.submit(
        [this, vidStd, modelStd, langStd, taskMode, backend, jobId = job.id](const tfm::file::CancelToken& cancel) {
            taskTracker_.markRunning(jobId);
            auto gen { tfm::media::createSubGenerator(backend) };
            if (!gen) {
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Failed);
                QMetaObject::invokeMethod(
                    this, [this]() { emit statusChanged(QStringLiteral("Whisper ASR backend not available")); },
                    Qt::QueuedConnection);
                return;
            }

            auto dec { tfm::media::MediaFingerprinter::createDecoder(tfm::media::MediaDecoderBackend::Auto) };
            tfm::media::AsrOptions opts { };
            opts.modelPath = modelStd;
            opts.language = langStd.empty() ? std::string { "auto" } : langStd;
            opts.taskMode = taskMode;
            opts.chunkSeconds = 15U;

            std::vector<tfm::media::SubtitleCue> cues { };
            const tfm::media::AsrError err { gen->generate(
                fs_, dec.get(), vidStd, opts, cancel, cues, [this](const tfm::media::SubtitleCue& cue) {
                    const QString txt { QString::fromUtf8(cue.text.c_str()) };
                    const qint64 sMs { static_cast<qint64>(cue.startMs) };
                    const qint64 eMs { static_cast<qint64>(cue.endMs) };
                    QMetaObject::invokeMethod(
                        this, [this, sMs, eMs, txt]() { emit liveCueReady(sMs, eMs, txt); }, Qt::QueuedConnection);
                }) };

            if (cancel.isCanceled() || err == tfm::media::AsrError::Canceled) {
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Cancelled);
                return;
            }
            if (err != tfm::media::AsrError::Ok) {
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Failed);
                return;
            }

            const std::string srtText { tfm::media::SrtCodec::formatSrt(cues) };
            tfm::scraper::SubtitleResult meta { };
            const auto parsedLang { tfm::scraper::LanguageCode::create(langStd) };
            meta.language = parsedLang.has_value() ? *parsedLang : tfm::scraper::LanguageCode::english();
            meta.format = "srt";
            std::string savedPath { };
            (void)tfm::scraper::SubtitleDownloader::saveSidecar(fs_, vidStd, meta, srtText,
                tfm::scraper::SubtitleCollisionPolicy::Overwrite, tfm::scraper::HiSuffixPolicy::OmitHi, savedPath);
            taskTracker_.markFinished(jobId, tfm::file::TaskState::Completed);

            const QString savedQt { QString::fromUtf8(savedPath.c_str()) };
            const int cueCount { static_cast<int>(cues.size()) };
            QMetaObject::invokeMethod(
                this,
                [this, savedQt, cueCount]() {
                    emit statusChanged(QStringLiteral("Generated %1 live cue(s) -> %2").arg(cueCount).arg(savedQt));
                },
                Qt::QueuedConnection);
        },
        job.cancel) };

    if (status != tfm::file::SubmitStatus::Accepted) {
        taskTracker_.markFinished(job.id, tfm::file::TaskState::Failed);
    }
}

QString FileManagerController::saveTrailerStrm(const QString& targetDir, const QString& stem,
    const tfm::scraper::TrailerResult& trailer, const QString& tmpl, bool overwrite)
{
    tfm::scraper::ArtworkNamingConfig cfg { };
    if (!tmpl.trimmed().isEmpty()) {
        cfg.trailerTemplate = tmpl.trimmed().toUtf8().toStdString();
    }
    const tfm::scraper::ArtworkCollisionPolicy policy {
        overwrite ? tfm::scraper::ArtworkCollisionPolicy::Overwrite : tfm::scraper::ArtworkCollisionPolicy::SkipExisting
    };
    std::string saved { };
    const tfm::scraper::ArtworkError err { tfm::scraper::ArtworkDownloader::saveTrailerStrm(
        fs_, targetDir.toUtf8().toStdString(), stem.toUtf8().toStdString(), trailer, cfg, policy, saved) };
    if (err != tfm::scraper::ArtworkError::Ok) {
        emit statusChanged(QStringLiteral("Failed to save trailer pointer"));
        return { };
    }
    const QString outQt { QString::fromUtf8(saved.c_str(), static_cast<qsizetype>(saved.size())) };
    emit statusChanged(QStringLiteral("Saved trailer -> %1").arg(outQt));
    return outQt;
}

QString FileManagerController::downloadTrailerYtDlp(const QString& targetDir, const QString& stem,
    const tfm::scraper::TrailerResult& trailer, const QString& tmpl, bool overwrite,
    std::uint32_t maxHeight)
{
    tfm::scraper::ArtworkNamingConfig cfg { };
    if (!tmpl.trimmed().isEmpty()) {
        cfg.trailerTemplate = tmpl.trimmed().toUtf8().toStdString();
    }
    const tfm::scraper::ArtworkCollisionPolicy policy {
        overwrite ? tfm::scraper::ArtworkCollisionPolicy::Overwrite : tfm::scraper::ArtworkCollisionPolicy::SkipExisting
    };
    tfm::scraper::YtDlpOptions ytOpts { };
    ytOpts.binaryPath = workspace_.moduleConfigs().app.ytDlpPath;
    ytOpts.maxHeight = maxHeight;
    tfm::file::CancelToken cancel { };
    std::string saved { };
    const tfm::scraper::ArtworkError err { tfm::scraper::ArtworkDownloader::downloadTrailerYtDlp(
        fs_, targetDir.toUtf8().toStdString(), stem.toUtf8().toStdString(), trailer, cfg, policy,
        ytOpts, cancel, saved) };
    if (err != tfm::scraper::ArtworkError::Ok) {
        emit statusChanged(err == tfm::scraper::ArtworkError::ToolUnavailable
                ? QStringLiteral("yt-dlp not found; configure ytDlpPath or install yt-dlp")
                : QStringLiteral("Failed to download trailer via yt-dlp"));
        return { };
    }
    const QString outQt { QString::fromUtf8(saved.c_str(), static_cast<qsizetype>(saved.size())) };
    emit statusChanged(QStringLiteral("Downloaded trailer -> %1").arg(outQt));
    return outQt;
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

int FileManagerController::applyRename(const QString& rootDir,
    const QString& tmpl,
    const QString& title,
    int year,
    bool cleanupEmptyDirs)
{
    const std::string root { rootDir.toUtf8().toStdString() };
    const std::string fileTpl { tmpl.trimmed().toUtf8().toStdString() };
    if (root.empty() || fileTpl.empty()) {
        return 0;
    }
    std::vector<tfm::file::DirEntry> entries { };
    if (fs_.listDir(root, entries) != tfm::file::FileError::Ok || entries.empty()) {
        return 0;
    }
    std::optional<tfm::file::RelativePath> prim { };
    for (const tfm::file::DirEntry& e : entries) {
        if (!e.stat.isDirectory) {
            prim = tfm::file::RelativePath::create(e.name);
            if (prim.has_value()) {
                break;
            }
        }
    }
    if (!prim.has_value()) {
        return 0;
    }
    tfm::file::RenameMetadata meta { };
    meta.title = title.toUtf8().toStdString();
    meta.year = (year > 0 && year <= 65535) ? static_cast<std::uint16_t>(year) : 0U;
    const tfm::file::RenameRequest req { root, std::string { }, fileTpl, *prim, { }, std::move(meta) };
    const tfm::file::RenamePlan plan { tfm::file::RenamerEngine::buildPlan(req, fs_) };
    if (plan.error != tfm::file::RenameError::Ok) {
        emit statusChanged(QStringLiteral("Rename plan failed"));
        return 0;
    }
    tfm::file::RenameApplyOptions opts { };
    const std::string journalPath { tfm::file::RenameJournalStore::defaultPath(workspace_.dataDir()) };
    opts.journalPath = journalPath;
    opts.cleanupEmptyDirs = cleanupEmptyDirs;
    opts.rootDir = root;
    const tfm::file::RenameResult res { tfm::file::RenamerEngine::applyPlanWithOpts(plan, fs_, opts) };
    if (res.error == tfm::file::RenameError::Ok) {
        emit statusChanged(QStringLiteral("Renamed %1 file(s)").arg(static_cast<int>(res.appliedCount)));
        return static_cast<int>(res.appliedCount);
    }
    if (res.error == tfm::file::RenameError::Collision && !journalPath.empty() && fs_.exists(journalPath)) {
        emit statusChanged(QStringLiteral("Rename blocked: pending recovery journal exists"));
        return 0;
    }
    emit statusChanged(QStringLiteral("Rename failed (rolled back)"));
    return 0;
}

std::vector<tfm::file::RenamerPreset> FileManagerController::renamePresets() const
{
    std::vector<tfm::file::RenamerPreset> out { tfm::file::RenamerPresets::builtInPresets() };
    const std::string path { tfm::file::RenamerPresets::defaultPath(workspace_.dataDir()) };
    if (!path.empty()) {
        std::vector<tfm::file::RenamerPreset> user { };
        if (tfm::file::RenamerPresets::load(fs_, path, user) == tfm::file::FileError::Ok) {
            out.insert(out.end(), user.begin(), user.end());
        }
    }
    return out;
}

bool FileManagerController::saveRenamePreset(const tfm::file::RenamerPreset& preset)
{
    const std::string path { tfm::file::RenamerPresets::defaultPath(workspace_.dataDir()) };
    if (path.empty()) {
        return false;
    }
    std::vector<tfm::file::RenamerPreset> user { };
    (void)tfm::file::RenamerPresets::load(fs_, path, user);
    if (!tfm::file::RenamerPresets::upsertPreset(user, preset)) {
        return false;
    }
    return tfm::file::RenamerPresets::save(fs_, path, user) == tfm::file::FileError::Ok;
}

bool FileManagerController::deleteRenamePreset(const QString& name)
{
    const std::string path { tfm::file::RenamerPresets::defaultPath(workspace_.dataDir()) };
    if (path.empty()) {
        return false;
    }
    std::vector<tfm::file::RenamerPreset> user { };
    (void)tfm::file::RenamerPresets::load(fs_, path, user);
    if (!tfm::file::RenamerPresets::removePreset(user, name.toUtf8().toStdString())) {
        return false;
    }
    return tfm::file::RenamerPresets::save(fs_, path, user) == tfm::file::FileError::Ok;
}

QString FileManagerController::renderNfoPreview(int movieRow, tfm::media::NfoDialect dialect) const
{
    const tfm::media::Movie* m { movieModel_.movieAt(movieRow) };
    if (m == nullptr) {
        return { };
    }
    tfm::media::NfoWriteOpts opts { };
    opts.dialect = dialect;
    const std::string xml { tfm::media::NfoCodec::writeMovieNfo(*m, opts) };
    return QString::fromUtf8(xml.c_str(), static_cast<qsizetype>(xml.size()));
}

QStringList FileManagerController::previewNfoPaths(int movieRow) const
{
    QStringList out { };
    const tfm::media::Movie* m { movieModel_.movieAt(movieRow) };
    if (m == nullptr || m->files.empty()) {
        return out;
    }
    const std::string targetRoot { tfm::media::NfoNamingPolicy::movieRootDirOf(m->files[0U].relativePath) };
    std::size_t siblingCount { 0U };
    for (const tfm::media::Movie& other : movieModel_.movies()) {
        if (!other.files.empty() &&
            tfm::media::NfoNamingPolicy::movieRootDirOf(other.files[0U].relativePath) == targetRoot) {
            ++siblingCount;
        }
    }
    const bool isMultiDir { siblingCount > 1U };
    const tfm::media::NfoNamingPolicy pol { workspace_.moduleConfigs().movies.toNfoNamingPolicy() };
    const std::vector<std::string> rels { tfm::media::NfoNamingPolicy::resolveMoviePaths(*m, pol, isMultiDir) };
    for (const std::string& r : rels) {
        out.push_back(QString::fromUtf8(r.c_str(), static_cast<qsizetype>(r.size())));
    }
    return out;
}

bool FileManagerController::writeMovieNfo(int movieRow, tfm::media::NfoDialect dialect)
{
    const tfm::media::Movie* m { movieModel_.movieAt(movieRow) };
    if (m == nullptr || m->files.empty()) {
        return false;
    }
    const QString xmlQt { renderNfoPreview(movieRow, dialect) };
    if (xmlQt.isEmpty()) {
        return false;
    }
    const QStringList relPaths { previewNfoPaths(movieRow) };
    if (relPaths.isEmpty()) {
        return false;
    }
    std::string root { };
    for (const tfm::media::ManagedDataSource& src : workspace_.sources()) {
        if (src.source.kind == tfm::media::DataSourceKind::Movies) {
            root = src.source.rootPath;
            break;
        }
    }
    const std::string xmlUtf8 { xmlQt.toUtf8().toStdString() };
    std::vector<std::uint8_t> bytes { };
    bytes.reserve(xmlUtf8.size());
    for (const char ch : xmlUtf8) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    bool allOk { true };
    QString firstOut { };
    for (const QString& relQt : relPaths) {
        const std::string rel { relQt.toUtf8().toStdString() };
        const std::string outPath { root.empty() ? rel : joinRootRel(root, rel) };
        const std::size_t slash { outPath.find_last_of("/\\") };
        if (slash != std::string::npos && slash > 0U) {
            (void)fs_.createDirs(outPath.substr(0U, slash));
        }
        if (fs_.writeAtomic(outPath, bytes) != tfm::file::FileError::Ok) {
            allOk = false;
        } else if (firstOut.isEmpty()) {
            firstOut = QString::fromUtf8(outPath.c_str(), static_cast<qsizetype>(outPath.size()));
        }
    }
    emit statusChanged(allOk ? QStringLiteral("Wrote %1 NFO file(s) (%2)").arg(relPaths.size()).arg(firstOut)
                             : QStringLiteral("Failed to write NFO"));
    if (allOk) {
        runPostProcessHooks(tfm::media::PostProcessTrigger::AfterNfoWrite,
                            tfm::media::PostProcessScope::Movies, movieRow);
    }
    return allOk;
}

QStringList FileManagerController::checkExternalTools() const
{
    auto probe = [](const char* name) -> QString {
        std::string path { };
        const bool found { tfm::media::findExecutableInPath(name, path) };
        if (found) {
            return QStringLiteral("%1 : OK (%2)")
                .arg(QString::fromLatin1(name), QString::fromUtf8(path.c_str()));
        }
        return QStringLiteral("%1 : missing").arg(QString::fromLatin1(name));
    };
    const std::string pendingPath { workspace_.pendingRenameJournalPath() };
    const QString journalLine { pendingPath.empty()
            ? QStringLiteral("rename_journal: OK (none)")
            : QStringLiteral("rename_journal: PENDING (%1)")
                  .arg(QString::fromUtf8(pendingPath.c_str(), static_cast<qsizetype>(pendingPath.size()))) };
    return QStringList {
        probe("ffmpeg"),
        probe("gst-launch-1.0"),
        probe("whisper-cli"),
        probe("yt-dlp"),
        journalLine
    };
}

bool FileManagerController::hasPendingRenameJournal() const
{
    return !workspace_.pendingRenameJournalPath().empty();
}

QString FileManagerController::pendingRenameJournalPath() const
{
    const std::string path { workspace_.pendingRenameJournalPath() };
    return QString::fromUtf8(path.c_str(), static_cast<qsizetype>(path.size()));
}

QString FileManagerController::recoverRenameJournal(tfm::file::JournalRecoveryMode mode)
{
    const tfm::file::RecoveryReport rep { workspace_.recoverRenameJournal(mode) };
    emit pendingJournalChanged(hasPendingRenameJournal());
    if (!rep.foundJournal) {
        const QString msg { QStringLiteral("No pending rename journal found") };
        emit statusChanged(msg);
        return msg;
    }
    const QString msg { QStringLiteral("Journal recovery %1 (reverted: %2, resumed: %3, conflicts: %4)")
            .arg(rep.ok ? QStringLiteral("complete") : QStringLiteral("incomplete"))
            .arg(static_cast<qulonglong>(rep.reverted))
            .arg(static_cast<qulonglong>(rep.resumed))
            .arg(static_cast<qulonglong>(rep.conflicts)) };
    emit statusChanged(msg);
    return msg;
}

int FileManagerController::cleanOrphanTempFiles()
{
    const tfm::file::SweepReport rep { workspace_.sweepOrphanTempFiles(0, 0) };
    emit statusChanged(QStringLiteral("Cleaned %1 orphan temp file(s) (%2 reclaimed)")
            .arg(static_cast<qulonglong>(rep.removedFiles))
            .arg(QString::fromStdString(tfm::file::formatFileSize(rep.reclaimedBytes))));
    return static_cast<int>(rep.removedFiles);
}

QStringList FileManagerController::availableScrapers(tfm::scraper::ScraperMediaKind kind) const
{
    QStringList out { QStringLiteral("all") };
    if (scraperRegistry_ == nullptr) {
        return out;
    }
    const tfm::scraper::ScrapeMatchSession session { *scraperRegistry_ };
    const std::vector<std::string> slugs { session.listProviders(kind) };
    for (const std::string& slug : slugs) {
        out.push_back(QString::fromUtf8(slug.c_str(), static_cast<qsizetype>(slug.size())));
    }
    return out;
}

void FileManagerController::searchScrapeMatches(const QString& providerSlug,
    tfm::scraper::ScraperMediaKind kind,
    const QString& title,
    int year,
    const QString& language)
{
    if (scraperRegistry_ == nullptr) {
        scrapeCandidateModel_.clear();
        emit scrapeSearchCompleted(0, QStringLiteral("No scraper registry configured"));
        return;
    }
    const std::string titleUtf8 { title.trimmed().toUtf8().toStdString() };
    if (titleUtf8.empty()) {
        scrapeCandidateModel_.clear();
        emit scrapeSearchCompleted(0, QStringLiteral("Search title is empty"));
        return;
    }

    tfm::scraper::ScraperQuery query { };
    query.title = titleUtf8;
    query.mediaKind = kind;
    if (year >= static_cast<int>(tfm::media::ReleaseYear::kMinYear) &&
        year <= static_cast<int>(tfm::media::ReleaseYear::kMaxYear)) {
        query.year = tfm::media::ReleaseYear::create(static_cast<std::uint16_t>(year));
    }
    const std::optional<tfm::scraper::LanguageCode> langOpt {
        tfm::scraper::LanguageCode::create(language.trimmed().toUtf8().toStdString())
    };
    query.language = langOpt.value_or(tfm::scraper::LanguageCode::english());

    const std::string slugUtf8 { providerSlug.trimmed().toUtf8().toStdString() };
    tfm::scraper::ScraperRegistry* reg { scraperRegistry_ };
    const auto job { taskTracker_.createTask("Scrape search: " + titleUtf8, 1U) };
    refreshTaskModel();

    const auto submitStatus { scheduler_.submit(
        [this, reg, slugUtf8, query, jobId = job.id](const tfm::file::CancelToken&) {
            taskTracker_.markRunning(jobId);
            const tfm::scraper::ScrapeMatchSession session { *reg };
            std::vector<tfm::scraper::SearchResult> results { };
            const tfm::scraper::ScraperError err { session.search(slugUtf8, query, results) };
            taskTracker_.markFinished(jobId,
                err == tfm::scraper::ScraperError::Ok ? tfm::file::TaskState::Completed
                                                      : tfm::file::TaskState::Failed);

            QString errMsg { };
            if (err != tfm::scraper::ScraperError::Ok) {
                errMsg = (err == tfm::scraper::ScraperError::NotFound)
                    ? QStringLiteral("No matching candidates found")
                    : QStringLiteral("Scraper search failed");
            }
            const int count { static_cast<int>(results.size()) };
            QMetaObject::invokeMethod(
                this,
                [this, moved = std::move(results), count, errMsg]() mutable {
                    scrapeCandidateModel_.setCandidates(std::move(moved));
                    refreshTaskModel();
                    emit scrapeSearchCompleted(count, errMsg);
                },
                Qt::QueuedConnection);
        }) };
    if (submitStatus != tfm::file::SubmitStatus::Accepted) {
        taskTracker_.markFinished(job.id, tfm::file::TaskState::Failed);
        emit scrapeSearchCompleted(0, QStringLiteral("Task queue busy"));
    }
}

void FileManagerController::fetchScrapePoster(const QString& posterUrl)
{
    if (posterUrl.isEmpty() || httpClient_ == nullptr) {
        return;
    }
    const std::string urlStr { posterUrl.toUtf8().toStdString() };
    QPixmap existing { };
    if (artworkCache_.get(urlStr, existing)) {
        emit scrapePosterReady(posterUrl);
        return;
    }
    if (!tfm::scraper::ArtworkDownloader::isSafeHttpUrl(urlStr)) {
        return;
    }

    tfm::scraper::IHttpClient* http { httpClient_ };
    static_cast<void>(scheduler_.submit(
        [this, http, urlStr, posterUrl](const tfm::file::CancelToken&) {
            tfm::scraper::HttpRequest req { };
            req.url = urlStr;
            req.maxBodyBytes = 4U * 1024U * 1024U;
            req.timeoutMs = 8000U;
            tfm::scraper::HttpResponse resp { };
            if (!http->get(req, resp) || resp.statusCode < 200U || resp.statusCode >= 300U ||
                resp.body.empty()) {
                return;
            }
            QByteArray bytes { resp.body.data(), static_cast<qsizetype>(resp.body.size()) };
            QMetaObject::invokeMethod(
                this,
                [this, posterUrl, bytes = std::move(bytes)]() {
                    QPixmap pm { };
                    if (pm.loadFromData(bytes)) {
                        scrapeCandidateModel_.setPosterPixmap(posterUrl, pm);
                        emit scrapePosterReady(posterUrl);
                    }
                },
                Qt::QueuedConnection);
        }));
}

bool FileManagerController::fetchScrapeMovie(int candidateRow,
    const QString& language,
    tfm::media::Movie& outMovie,
    QString& outError) const
{
    outError.clear();
    if (scraperRegistry_ == nullptr) {
        outError = QStringLiteral("No scraper registry configured");
        return false;
    }
    const tfm::scraper::SearchResult* cand { scrapeCandidateModel_.candidateAt(candidateRow) };
    if (cand == nullptr) {
        outError = QStringLiteral("Invalid candidate row");
        return false;
    }
    const std::optional<tfm::scraper::LanguageCode> langOpt {
        tfm::scraper::LanguageCode::create(language.trimmed().toUtf8().toStdString())
    };
    const tfm::scraper::ScrapeMatchSession session { *scraperRegistry_ };
    const tfm::scraper::ScraperError err {
        session.fetchMovie(*cand, langOpt.value_or(tfm::scraper::LanguageCode::english()), outMovie)
    };
    if (err != tfm::scraper::ScraperError::Ok) {
        outError = QStringLiteral("Failed to fetch movie details");
        return false;
    }
    return true;
}

bool FileManagerController::fetchScrapeShow(int candidateRow,
    const QString& language,
    tfm::media::TvShow& outShow,
    QString& outError) const
{
    outError.clear();
    if (scraperRegistry_ == nullptr) {
        outError = QStringLiteral("No scraper registry configured");
        return false;
    }
    const tfm::scraper::SearchResult* cand { scrapeCandidateModel_.candidateAt(candidateRow) };
    if (cand == nullptr) {
        outError = QStringLiteral("Invalid candidate row");
        return false;
    }
    const std::optional<tfm::scraper::LanguageCode> langOpt {
        tfm::scraper::LanguageCode::create(language.trimmed().toUtf8().toStdString())
    };
    const tfm::scraper::ScrapeMatchSession session { *scraperRegistry_ };
    const tfm::scraper::ScraperError err {
        session.fetchTvShow(*cand, langOpt.value_or(tfm::scraper::LanguageCode::english()), outShow)
    };
    if (err != tfm::scraper::ScraperError::Ok) {
        outError = QStringLiteral("Failed to fetch TV show details");
        return false;
    }
    return true;
}

bool FileManagerController::fetchScrapeSong(int candidateRow,
    const QString& language,
    tfm::media::Song& outSong,
    QString& outError) const
{
    outError.clear();
    if (scraperRegistry_ == nullptr) {
        outError = QStringLiteral("No scraper registry configured");
        return false;
    }
    const tfm::scraper::SearchResult* cand { scrapeCandidateModel_.candidateAt(candidateRow) };
    if (cand == nullptr) {
        outError = QStringLiteral("Invalid candidate row");
        return false;
    }
    const std::optional<tfm::scraper::LanguageCode> langOpt {
        tfm::scraper::LanguageCode::create(language.trimmed().toUtf8().toStdString())
    };
    const tfm::scraper::ScrapeMatchSession session { *scraperRegistry_ };
    const tfm::scraper::ScraperError err {
        session.fetchSong(*cand, langOpt.value_or(tfm::scraper::LanguageCode::english()), outSong)
    };
    if (err != tfm::scraper::ScraperError::Ok) {
        outError = QStringLiteral("Failed to fetch song details");
        return false;
    }
    return true;
}

int FileManagerController::applyScrapedMovie(int movieRow,
    const tfm::media::Movie& scraped,
    const tfm::scraper::ScrapeFieldMask& mask,
    tfm::scraper::OverwriteMode mode,
    bool writeNfo)
{
    std::vector<tfm::media::Movie> movies { movieModel_.movies() };
    if (movieRow < 0 || static_cast<std::size_t>(movieRow) >= movies.size()) {
        return 0;
    }
    const tfm::scraper::MergeReport rep {
        tfm::scraper::MetadataMerge::mergeMovie(movies[static_cast<std::size_t>(movieRow)], scraped, mask, mode)
    };
    if (rep.fieldsUpdated > 0U) {
        if (!workspace_.movies().empty()) {
            workspace_.replaceMovies(movies);
        }
        movieModel_.setMovies(std::move(movies));
        selectMovie(movieRow);
        if (writeNfo) {
            const auto& sources { workspace_.sources() };
            QString rootDir { };
            for (const tfm::media::ManagedDataSource& src : sources) {
                if (src.source.kind == tfm::media::DataSourceKind::Movies) {
                    rootDir = QString::fromUtf8(
                        src.source.rootPath.c_str(), static_cast<qsizetype>(src.source.rootPath.size()));
                    break;
                }
            }
            if (!rootDir.isEmpty()) {
                enqueueBatchNfoWrite(rootDir, QList<int> { movieRow });
            }
        }
        emit statusChanged(
            QStringLiteral("Scrape applied (%1 field(s) updated)").arg(static_cast<int>(rep.fieldsUpdated)));
        emit scrapeApplied(static_cast<int>(rep.fieldsUpdated));
    }
    return static_cast<int>(rep.fieldsUpdated);
}

int FileManagerController::applyScrapedShow(int showRow,
    const tfm::media::TvShow& scraped,
    const tfm::scraper::ScrapeFieldMask& mask,
    tfm::scraper::OverwriteMode mode)
{
    std::vector<tfm::media::TvShow> shows { tvShowModel_.shows() };
    if (showRow < 0 || static_cast<std::size_t>(showRow) >= shows.size()) {
        return 0;
    }
    const tfm::scraper::MergeReport rep {
        tfm::scraper::MetadataMerge::mergeTvShow(shows[static_cast<std::size_t>(showRow)], scraped, mask, mode)
    };
    if (rep.fieldsUpdated > 0U) {
        if (!workspace_.shows().empty()) {
            workspace_.replaceShows(shows);
        }
        tvShowModel_.setShows(std::move(shows));
        selectTvShow(showRow);
        emit statusChanged(
            QStringLiteral("Scrape applied (%1 field(s) updated)").arg(static_cast<int>(rep.fieldsUpdated)));
        emit scrapeApplied(static_cast<int>(rep.fieldsUpdated));
    }
    return static_cast<int>(rep.fieldsUpdated);
}

int FileManagerController::applyScrapedSong(int songRow,
    const tfm::media::Song& scraped,
    const tfm::scraper::ScrapeFieldMask& mask,
    tfm::scraper::OverwriteMode mode)
{
    std::vector<tfm::media::Song> songs { musicModel_.songs() };
    if (songRow < 0 || static_cast<std::size_t>(songRow) >= songs.size()) {
        return 0;
    }
    const tfm::scraper::MergeReport rep {
        tfm::scraper::MetadataMerge::mergeSong(songs[static_cast<std::size_t>(songRow)], scraped, mask, mode)
    };
    if (rep.fieldsUpdated > 0U) {
        if (!workspace_.songs().empty()) {
            workspace_.replaceSongs(songs);
        }
        musicModel_.setSongs(std::move(songs));
        selectSong(songRow);
        emit statusChanged(
            QStringLiteral("Scrape applied (%1 field(s) updated)").arg(static_cast<int>(rep.fieldsUpdated)));
        emit scrapeApplied(static_cast<int>(rep.fieldsUpdated));
    }
    return static_cast<int>(rep.fieldsUpdated);
}

bool FileManagerController::updateMovie(int row,
    const tfm::media::Movie& updated,
    bool writeNfo)
{
    std::vector<tfm::media::Movie> movies { movieModel_.movies() };
    if (row < 0 || static_cast<std::size_t>(row) >= movies.size()) {
        return false;
    }
    tfm::media::Movie& dst { movies[static_cast<std::size_t>(row)] };
    const tfm::media::MediaId keepId { dst.id };
    const tfm::media::MediaId keepSourceId { dst.sourceId };
    const std::vector<tfm::media::MediaFile> keepFiles { dst.files };
    dst = updated;
    dst.id = keepId;
    dst.sourceId = keepSourceId;
    dst.files = keepFiles;

    if (!workspace_.movies().empty()) {
        workspace_.replaceMovies(movies);
    }
    movieModel_.setMovies(std::move(movies));
    if (selectedKind_ == 1 && selectedRow_ == row) {
        selectMovie(row);
    }
    if (writeNfo) {
        tfm::media::NfoDialect dialect { tfm::media::NfoDialect::Kodi };
        (void)tfm::media::NfoCodec::parseDialect(workspace_.moduleConfigs().movies.nfoFormat, dialect);
        (void)writeMovieNfo(row, dialect);
    }
    emit statusChanged(QStringLiteral("Movie metadata updated"));
    emit entityUpdated();
    return true;
}

bool FileManagerController::updateTvShow(int row,
    const tfm::media::TvShow& updated,
    bool writeNfo)
{
    std::vector<tfm::media::TvShow> shows { tvShowModel_.shows() };
    if (row < 0 || static_cast<std::size_t>(row) >= shows.size()) {
        return false;
    }
    tfm::media::TvShow& dst { shows[static_cast<std::size_t>(row)] };
    const tfm::media::MediaId keepId { dst.id };
    const tfm::media::MediaId keepSourceId { dst.sourceId };
    const std::vector<tfm::media::Season> keepSeasons { dst.seasons };
    dst = updated;
    dst.id = keepId;
    dst.sourceId = keepSourceId;
    dst.seasons = keepSeasons;

    if (writeNfo) {
        std::string root { };
        for (const tfm::media::ManagedDataSource& src : workspace_.sources()) {
            if (src.source.kind == tfm::media::DataSourceKind::TvShows) {
                root = src.source.rootPath;
                break;
            }
        }
        if (!root.empty() && !dst.title.empty()) {
            tfm::media::NfoWriteOpts opts { };
            (void)tfm::media::NfoCodec::parseDialect(
                workspace_.moduleConfigs().tvShows.nfoFormat, opts.dialect);
            const std::string xml { tfm::media::NfoCodec::writeTvShowNfo(dst, opts) };
            std::vector<std::uint8_t> bytes { };
            bytes.reserve(xml.size());
            for (const char ch : xml) {
                bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
            }
            const std::string showDir { joinRootRel(root, dst.title) };
            (void)fs_.createDirs(showDir);
            (void)fs_.writeAtomic(joinRootRel(showDir, "tvshow.nfo"), bytes);
        }
    }

    if (!workspace_.shows().empty()) {
        workspace_.replaceShows(shows);
    }
    tvShowModel_.setShows(std::move(shows));
    if (selectedKind_ == 2 && selectedRow_ == row) {
        selectTvShow(row);
    }
    emit statusChanged(QStringLiteral("TV show metadata updated"));
    emit entityUpdated();
    return true;
}

bool FileManagerController::updateEpisode(int showRow,
    int seasonIdx,
    int epIdx,
    const tfm::media::Episode& updated)
{
    std::vector<tfm::media::TvShow> shows { tvShowModel_.shows() };
    if (showRow < 0 || static_cast<std::size_t>(showRow) >= shows.size()) {
        return false;
    }
    auto& seasons { shows[static_cast<std::size_t>(showRow)].seasons };
    if (seasonIdx < 0 || static_cast<std::size_t>(seasonIdx) >= seasons.size()) {
        return false;
    }
    auto& eps { seasons[static_cast<std::size_t>(seasonIdx)].episodes };
    if (epIdx < 0 || static_cast<std::size_t>(epIdx) >= eps.size()) {
        return false;
    }
    tfm::media::Episode& dst { eps[static_cast<std::size_t>(epIdx)] };
    const tfm::media::MediaId keepId { dst.id };
    const tfm::media::MediaId keepShowId { dst.showId };
    const std::vector<tfm::media::MediaFile> keepFiles { dst.files };
    dst = updated;
    dst.id = keepId;
    dst.showId = keepShowId;
    dst.files = keepFiles;

    if (!workspace_.shows().empty()) {
        workspace_.replaceShows(shows);
    }
    tvShowModel_.setShows(std::move(shows));
    if (selectedKind_ == 2 && selectedRow_ == showRow) {
        selectTvShow(showRow);
    }
    emit statusChanged(QStringLiteral("Episode metadata updated"));
    emit entityUpdated();
    return true;
}

QString FileManagerController::uiPrefsPath() const
{
    const std::string& dir { workspace_.dataDir() };
    if (dir.empty()) {
        return QString { };
    }
    const std::string full { joinRootRel(dir, "ui_prefs.json") };
    return QString::fromUtf8(full.c_str(), static_cast<qsizetype>(full.size()));
}

void FileManagerController::loadUiPrefs()
{
    uiPrefs_ = tfm::media::UiViewPrefs { };
    const std::string& dir { workspace_.dataDir() };
    if (!dir.empty()) {
        const std::string path { joinRootRel(dir, "ui_prefs.json") };
        tfm::media::UiViewPrefs loaded { };
        if (tfm::media::UiViewPrefs::load(fs_, path, loaded) == tfm::file::FileError::Ok) {
            uiPrefs_ = std::move(loaded);
        }
    }
    emit uiPrefsChanged();
}

void FileManagerController::persistUiPrefs()
{
    const std::string& dir { workspace_.dataDir() };
    if (dir.empty()) {
        return;
    }
    (void)fs_.createDirs(dir);
    const std::string path { joinRootRel(dir, "ui_prefs.json") };
    (void)tfm::media::UiViewPrefs::save(fs_, path, uiPrefs_);
}

std::optional<tfm::media::TableColumnLayout> FileManagerController::tableLayout(const QString& key) const
{
    const std::string keyStd { key.toUtf8().toStdString() };
    const tfm::media::TableColumnLayout* found { uiPrefs_.findTable(keyStd) };
    if (found == nullptr) {
        return std::nullopt;
    }
    return *found;
}

void FileManagerController::saveTableLayout(const tfm::media::TableColumnLayout& layout)
{
    uiPrefs_.upsertTable(layout);
    persistUiPrefs();
    emit uiPrefsChanged();
}

bool FileManagerController::resetTableLayout(const QString& key)
{
    const std::string keyStd { key.toUtf8().toStdString() };
    const bool removed { uiPrefs_.resetTable(keyStd) };
    if (removed) {
        persistUiPrefs();
        emit uiPrefsChanged();
    }
    return removed;
}

QStringList FileManagerController::filterPresetNames() const
{
    QStringList names { };
    for (const tfm::media::SavedFilterPreset& p : uiPrefs_.filterPresets) {
        names.push_back(QString::fromUtf8(p.name.c_str(), static_cast<qsizetype>(p.name.size())));
    }
    return names;
}

bool FileManagerController::saveFilterPreset(const QString& name,
                                             const tfm::media::MediaFilterCriteria& criteria)
{
    const std::string nameStd { name.trimmed().toUtf8().toStdString() };
    const std::string expr { tfm::media::UiViewPrefs::formatCriteriaQuery(criteria) };
    if (!uiPrefs_.upsertPreset(nameStd, expr)) {
        return false;
    }
    persistUiPrefs();
    emit uiPrefsChanged();
    return true;
}

bool FileManagerController::loadFilterPreset(const QString& name,
                                             tfm::media::MediaFilterCriteria& outCriteria) const
{
    const std::string nameStd { name.trimmed().toUtf8().toStdString() };
    const tfm::media::SavedFilterPreset* found { uiPrefs_.findPreset(nameStd) };
    if (found == nullptr) {
        return false;
    }
    outCriteria = tfm::media::MediaFilterCriteria { };
    tfm::media::MediaFilter::parseQueryExpr(found->queryExpr, outCriteria);
    return true;
}

bool FileManagerController::deleteFilterPreset(const QString& name)
{
    const std::string nameStd { name.trimmed().toUtf8().toStdString() };
    if (!uiPrefs_.removePreset(nameStd)) {
        return false;
    }
    persistUiPrefs();
    emit uiPrefsChanged();
    return true;
}

tfm::media::MediaFacetOptions FileManagerController::movieFacetOptions() const
{
    return tfm::media::MediaFilter::collectMovieFacets(movieModel_.movies());
}

tfm::media::MediaFacetOptions FileManagerController::showFacetOptions() const
{
    return tfm::media::MediaFilter::collectShowFacets(tvShowModel_.shows());
}

QVector<QPair<std::uint64_t, QString>> FileManagerController::dataSourceChoices() const
{
    QVector<QPair<std::uint64_t, QString>> out { };
    for (const tfm::media::ManagedDataSource& mds : workspace_.sources()) {
        if (!mds.source.id.isValid()) {
            continue;
        }
        const std::string& labelStr { mds.source.name.empty() ? mds.source.rootPath : mds.source.name };
        const QString label { QString::fromUtf8(labelStr.c_str(), static_cast<qsizetype>(labelStr.size())) };
        out.push_back(QPair<std::uint64_t, QString> { mds.source.id.value(), label });
    }
    return out;
}

QString FileManagerController::traktAuthPath() const
{
    const std::string& dir { workspace_.dataDir() };
    if (dir.empty()) {
        return QString { };
    }
    const std::string full { joinRootRel(dir, "trakt_auth.json") };
    return QString::fromUtf8(full.c_str(), static_cast<qsizetype>(full.size()));
}

void FileManagerController::loadTraktAuth()
{
    traktCreds_ = tfm::scraper::TraktCredentials { };
    traktTokens_ = tfm::scraper::TraktTokenSet { };
    const std::string& dir { workspace_.dataDir() };
    if (!dir.empty()) {
        const std::string path { joinRootRel(dir, "trakt_auth.json") };
        tfm::scraper::TraktCredentials c { };
        tfm::scraper::TraktTokenSet t { };
        if (tfm::scraper::TraktAuthStore::load(fs_, path, c, t) == tfm::file::FileError::Ok) {
            traktCreds_ = std::move(c);
            traktTokens_ = std::move(t);
        }
    }
    emit traktAuthChanged(traktTokens_.isValid());
}

void FileManagerController::persistTraktAuth()
{
    const std::string& dir { workspace_.dataDir() };
    if (dir.empty()) {
        return;
    }
    const std::string path { joinRootRel(dir, "trakt_auth.json") };
    (void)tfm::scraper::TraktAuthStore::save(fs_, path, traktCreds_, traktTokens_);
}

tfm::scraper::TraktAuthStatus FileManagerController::requestTraktDeviceCode(
    const QString& clientId,
    const QString& clientSecret,
    tfm::scraper::TraktDeviceCode& outCode,
    QString& outError)
{
    outError.clear();
    if (httpClient_ == nullptr) {
        outError = QStringLiteral("No HTTP client configured for Trakt auth");
        return tfm::scraper::TraktAuthStatus::NetworkError;
    }
    traktCreds_.clientId = clientId.trimmed().toUtf8().toStdString();
    traktCreds_.clientSecret = clientSecret.trimmed().toUtf8().toStdString();
    tfm::scraper::TraktAuthClient auth { *httpClient_ };
    const tfm::scraper::TraktAuthStatus st { auth.requestDeviceCode(traktCreds_, outCode) };
    if (st != tfm::scraper::TraktAuthStatus::Ok) {
        const std::string_view slug { tfm::scraper::TraktAuthClient::statusSlug(st) };
        outError = QStringLiteral("Trakt device code failed: %1")
            .arg(QString::fromUtf8(slug.data(), static_cast<qsizetype>(slug.size())));
    }
    return st;
}

tfm::scraper::TraktAuthStatus FileManagerController::pollTraktDeviceToken(
    const QString& deviceCode,
    QString& outError)
{
    outError.clear();
    if (httpClient_ == nullptr) {
        outError = QStringLiteral("No HTTP client configured for Trakt auth");
        return tfm::scraper::TraktAuthStatus::NetworkError;
    }
    tfm::scraper::TraktAuthClient auth { *httpClient_ };
    tfm::scraper::TraktTokenSet tokens { };
    const std::string codeStd { deviceCode.trimmed().toUtf8().toStdString() };
    const tfm::scraper::TraktAuthStatus st { auth.pollDeviceToken(traktCreds_, codeStd, tokens) };
    if (st == tfm::scraper::TraktAuthStatus::Ok) {
        traktTokens_ = std::move(tokens);
        persistTraktAuth();
        emit traktAuthChanged(true);
        emit statusChanged(QStringLiteral("Trakt.tv authorized"));
    } else if (st != tfm::scraper::TraktAuthStatus::Pending) {
        const std::string_view slug { tfm::scraper::TraktAuthClient::statusSlug(st) };
        outError = QStringLiteral("Trakt auth error: %1")
            .arg(QString::fromUtf8(slug.data(), static_cast<qsizetype>(slug.size())));
    }
    return st;
}

void FileManagerController::disconnectTrakt()
{
    if (httpClient_ != nullptr && traktTokens_.isValid()) {
        tfm::scraper::TraktAuthClient auth { *httpClient_ };
        (void)auth.revokeToken(traktCreds_, traktTokens_.accessToken);
    }
    traktTokens_ = tfm::scraper::TraktTokenSet { };
    const std::string& dir { workspace_.dataDir() };
    if (!dir.empty()) {
        (void)tfm::scraper::TraktAuthStore::clear(fs_, joinRootRel(dir, "trakt_auth.json"));
    }
    emit traktAuthChanged(false);
    emit statusChanged(QStringLiteral("Disconnected from Trakt.tv"));
}

bool FileManagerController::runTraktSync(const tfm::scraper::TraktSyncOptions& opts,
    tfm::scraper::TraktSyncReport& outReport)
{
    if (httpClient_ == nullptr) {
        outReport = tfm::scraper::TraktSyncReport { };
        outReport.authStatus = tfm::scraper::TraktAuthStatus::NetworkError;
        outReport.errorMessage = "No HTTP client configured for Trakt sync";
        return false;
    }
    std::vector<tfm::media::Movie> movies { movieModel_.movies() };
    std::vector<tfm::media::TvShow> shows { tvShowModel_.shows() };
    tfm::file::CancelToken cancel { };
    tfm::scraper::TraktSyncClient client { *httpClient_ };
    const bool ok { client.syncLibrary(traktCreds_, traktTokens_, movies, shows, opts, cancel, outReport) };
    if (outReport.tokenRefreshed) {
        persistTraktAuth();
    }
    if (ok && !opts.dryRun) {
        if (!workspace_.movies().empty()) {
            workspace_.replaceMovies(movies);
        }
        if (!workspace_.shows().empty()) {
            workspace_.replaceShows(shows);
        }
        movieModel_.setMovies(std::move(movies));
        tvShowModel_.setShows(std::move(shows));
    }
    const std::string summary { ok ? outReport.formatSummary() : outReport.errorMessage };
    const QString summaryQt { QString::fromUtf8(summary.c_str(), static_cast<qsizetype>(summary.size())) };
    emit statusChanged(summaryQt);
    emit traktSyncCompleted(summaryQt);
    return ok;
}

int FileManagerController::cacheMovieActors(int movieRow, bool overwrite)
{
    if (httpClient_ == nullptr) {
        emit statusChanged(QStringLiteral("No HTTP client configured for actor headshot caching"));
        return 0;
    }
    std::vector<tfm::media::Movie> movies { movieModel_.movies() };
    if (movieRow < 0 || static_cast<std::size_t>(movieRow) >= movies.size()) {
        return 0;
    }
    std::string root { };
    for (const tfm::media::ManagedDataSource& src : workspace_.sources()) {
        if (src.source.kind == tfm::media::DataSourceKind::Movies) {
            root = src.source.rootPath;
            break;
        }
    }
    tfm::scraper::ActorCacheOptions opts { };
    opts.overwriteExisting = overwrite;
    tfm::file::CancelToken cancel { };
    const tfm::scraper::ActorCacheReport rep { tfm::scraper::ActorThumbCache::cacheMovieActors(
        *httpClient_, fs_, root, movies[static_cast<std::size_t>(movieRow)], opts, cancel) };
    emit statusChanged(QStringLiteral("Actor headshots: %1 downloaded, %2 skipped")
            .arg(static_cast<int>(rep.downloaded))
            .arg(static_cast<int>(rep.skippedExisting)));
    return static_cast<int>(rep.downloaded);
}

int FileManagerController::cacheShowActors(int showRow, bool overwrite)
{
    if (httpClient_ == nullptr) {
        emit statusChanged(QStringLiteral("No HTTP client configured for actor headshot caching"));
        return 0;
    }
    std::vector<tfm::media::TvShow> shows { tvShowModel_.shows() };
    if (showRow < 0 || static_cast<std::size_t>(showRow) >= shows.size()) {
        return 0;
    }
    std::string root { };
    for (const tfm::media::ManagedDataSource& src : workspace_.sources()) {
        if (src.source.kind == tfm::media::DataSourceKind::TvShows) {
            root = src.source.rootPath;
            break;
        }
    }
    const tfm::media::TvShow& show { shows[static_cast<std::size_t>(showRow)] };
    const std::string showDir { joinRootRel(root, show.title) };
    tfm::scraper::ActorCacheOptions opts { };
    opts.overwriteExisting = overwrite;
    tfm::file::CancelToken cancel { };
    const tfm::scraper::ActorCacheReport rep { tfm::scraper::ActorThumbCache::cacheTvShowActors(
        *httpClient_, fs_, showDir, shows[static_cast<std::size_t>(showRow)], opts, cancel) };
    emit statusChanged(QStringLiteral("Actor headshots: %1 downloaded, %2 skipped")
            .arg(static_cast<int>(rep.downloaded))
            .arg(static_cast<int>(rep.skippedExisting)));
    return static_cast<int>(rep.downloaded);
}

void FileManagerController::loadPostProcess()
{
    postProcessStore_ = tfm::media::PostProcessStore { };
    const std::string& dir { workspace_.dataDir() };
    if (!dir.empty()) {
        const std::string path { joinRootRel(dir, "post_process.json") };
        tfm::media::PostProcessStore loaded { };
        if (tfm::media::PostProcessStore::load(fs_, path, loaded) == tfm::file::FileError::Ok) {
            postProcessStore_ = std::move(loaded);
        }
    }
}

void FileManagerController::persistPostProcess()
{
    const std::string& dir { workspace_.dataDir() };
    if (dir.empty()) {
        return;
    }
    const std::string path { joinRootRel(dir, "post_process.json") };
    (void)tfm::media::PostProcessStore::save(fs_, path, postProcessStore_);
}

bool FileManagerController::savePostProcess(const tfm::media::PostProcessAction& action)
{
    if (!postProcessStore_.upsertAction(action)) {
        return false;
    }
    persistPostProcess();
    return true;
}

bool FileManagerController::removePostProcess(const QString& name)
{
    const std::string nameStd { name.trimmed().toUtf8().toStdString() };
    if (!postProcessStore_.removeAction(nameStd)) {
        return false;
    }
    persistPostProcess();
    return true;
}

bool FileManagerController::runPostProcess(const QString& name,
                                           tfm::media::PostProcessScope scope,
                                           int row,
                                           bool dryRun,
                                           tfm::media::PostProcessResult& outResult)
{
    outResult = tfm::media::PostProcessResult { };
    const std::string nameStd { name.trimmed().toUtf8().toStdString() };
    const tfm::media::PostProcessAction* act { postProcessStore_.findAction(nameStd) };
    if (act == nullptr) {
        outResult.status = tfm::media::DecodeError::MalformedStream;
        outResult.errorMessage = "Unknown post-process action";
        return false;
    }

    tfm::media::PostProcessContext ctx { };
    if (scope == tfm::media::PostProcessScope::Movies) {
        const tfm::media::Movie* m { movieModel_.movieAt(row) };
        if (m == nullptr) {
            outResult.status = tfm::media::DecodeError::MalformedStream;
            outResult.errorMessage = "Invalid movie row";
            return false;
        }
        std::string root { };
        for (const tfm::media::ManagedDataSource& src : workspace_.sources()) {
            if (src.source.kind == tfm::media::DataSourceKind::Movies) {
                root = src.source.rootPath;
                break;
            }
        }
        ctx = tfm::media::PostProcessContext::fromMovie(root, *m);
    } else if (scope == tfm::media::PostProcessScope::TvShows) {
        const tfm::media::TvShow* s { tvShowModel_.showAt(row) };
        if (s == nullptr) {
            outResult.status = tfm::media::DecodeError::MalformedStream;
            outResult.errorMessage = "Invalid TV show row";
            return false;
        }
        std::string root { };
        for (const tfm::media::ManagedDataSource& src : workspace_.sources()) {
            if (src.source.kind == tfm::media::DataSourceKind::TvShows) {
                root = src.source.rootPath;
                break;
            }
        }
        ctx = tfm::media::PostProcessContext::fromTvShow(root, *s);
    } else if (scope == tfm::media::PostProcessScope::Music) {
        const tfm::media::Song* song { musicModel_.songAt(row) };
        if (song == nullptr) {
            outResult.status = tfm::media::DecodeError::MalformedStream;
            outResult.errorMessage = "Invalid song row";
            return false;
        }
        std::string root { };
        for (const tfm::media::ManagedDataSource& src : workspace_.sources()) {
            if (src.source.kind == tfm::media::DataSourceKind::Music) {
                root = src.source.rootPath;
                break;
            }
        }
        ctx = tfm::media::PostProcessContext::fromSong(root, *song);
    }

    tfm::media::IProcessRunner& runner {
        (processRunner_ != nullptr) ? *processRunner_ : static_cast<tfm::media::IProcessRunner&>(defaultProcessRunner_)
    };
    tfm::file::CancelToken cancel { };
    outResult = tfm::media::PostProcessRunner::execute(runner, *act, ctx, cancel, dryRun);
    const bool ok { outResult.status == tfm::media::DecodeError::Ok };
    emit statusChanged(ok ? QStringLiteral("Post-process '%1' succeeded").arg(name.trimmed())
                          : QStringLiteral("Post-process '%1' failed").arg(name.trimmed()));
    return ok;
}

void FileManagerController::runPostProcessHooks(tfm::media::PostProcessTrigger trigger,
                                                tfm::media::PostProcessScope scope,
                                                int row)
{
    for (const tfm::media::PostProcessAction& act : postProcessStore_.actions) {
        if (!tfm::media::PostProcessRunner::matchesAction(act, trigger, scope)) {
            continue;
        }
        tfm::media::PostProcessResult res { };
        (void)runPostProcess(QString::fromUtf8(act.name.c_str(), static_cast<qsizetype>(act.name.size())),
                             scope, row, false, res);
    }
}

tfm::scraper::KodiRpcResult FileManagerController::kodiPing() {
    if (httpClient_ == nullptr) {
        return tfm::scraper::KodiRpcResult{
            tfm::scraper::KodiRpcError::TransportError, 0, "No HTTP client configured"};
    }
    const tfm::scraper::KodiRpcClient client{*httpClient_, kodiConfig_};
    const tfm::scraper::KodiRpcResult res{client.ping()};
    emit statusChanged(res.error == tfm::scraper::KodiRpcError::Ok
                           ? QStringLiteral("Kodi connected")
                           : QStringLiteral("Kodi ping failed"));
    return res;
}

tfm::scraper::KodiRpcResult FileManagerController::kodiScanVideo(const QString& directory) {
    if (httpClient_ == nullptr) {
        return tfm::scraper::KodiRpcResult{
            tfm::scraper::KodiRpcError::TransportError, 0, "No HTTP client configured"};
    }
    const tfm::scraper::KodiRpcClient client{*httpClient_, kodiConfig_};
    const tfm::scraper::KodiRpcResult res{client.scanVideo(directory.toUtf8().toStdString())};
    emit statusChanged(res.error == tfm::scraper::KodiRpcError::Ok
                           ? QStringLiteral("Kodi video scan triggered")
                           : QStringLiteral("Kodi video scan failed"));
    return res;
}

tfm::scraper::KodiRpcResult FileManagerController::kodiScanAudio(const QString& directory) {
    if (httpClient_ == nullptr) {
        return tfm::scraper::KodiRpcResult{
            tfm::scraper::KodiRpcError::TransportError, 0, "No HTTP client configured"};
    }
    const tfm::scraper::KodiRpcClient client{*httpClient_, kodiConfig_};
    const tfm::scraper::KodiRpcResult res{client.scanAudio(directory.toUtf8().toStdString())};
    emit statusChanged(res.error == tfm::scraper::KodiRpcError::Ok
                           ? QStringLiteral("Kodi audio scan triggered")
                           : QStringLiteral("Kodi audio scan failed"));
    return res;
}

tfm::scraper::KodiRpcResult FileManagerController::kodiCleanVideo() {
    if (httpClient_ == nullptr) {
        return tfm::scraper::KodiRpcResult{
            tfm::scraper::KodiRpcError::TransportError, 0, "No HTTP client configured"};
    }
    const tfm::scraper::KodiRpcClient client{*httpClient_, kodiConfig_};
    const tfm::scraper::KodiRpcResult res{client.cleanVideo()};
    emit statusChanged(res.error == tfm::scraper::KodiRpcError::Ok
                           ? QStringLiteral("Kodi video clean triggered")
                           : QStringLiteral("Kodi video clean failed"));
    return res;
}

tfm::scraper::KodiRpcResult FileManagerController::kodiCleanAudio() {
    if (httpClient_ == nullptr) {
        return tfm::scraper::KodiRpcResult{
            tfm::scraper::KodiRpcError::TransportError, 0, "No HTTP client configured"};
    }
    const tfm::scraper::KodiRpcClient client{*httpClient_, kodiConfig_};
    const tfm::scraper::KodiRpcResult res{client.cleanAudio()};
    emit statusChanged(res.error == tfm::scraper::KodiRpcError::Ok
                           ? QStringLiteral("Kodi audio clean triggered")
                           : QStringLiteral("Kodi audio clean failed"));
    return res;
}

tfm::scraper::ServerRefreshResult FileManagerController::refreshMediaServer() {
    if (httpClient_ == nullptr) {
        return tfm::scraper::ServerRefreshResult{
            tfm::scraper::ServerRefreshError::TransportError, 0U, "No HTTP client configured"};
    }
    const tfm::scraper::ServerRefreshResult res{
        tfm::scraper::MediaServerRefresh::refresh(*httpClient_, serverConfig_)};
    emit statusChanged(res.error == tfm::scraper::ServerRefreshError::Ok
                           ? QStringLiteral("Media server refresh triggered")
                           : QStringLiteral("Media server refresh failed"));
    return res;
}

tfm::media::MissingEpisodeReport FileManagerController::detectMissingEpisodes(
    int showRow,
    const tfm::media::MissingEpisodeOptions& opts) const {
    const tfm::media::TvShow* show{tvShowModel_.showAt(showRow)};
    if (show == nullptr) {
        return {};
    }
    std::vector<tfm::media::Episode> allKnown{};
    for (const tfm::media::Season& s : show->seasons) {
        for (const tfm::media::Episode& ep : s.episodes) {
            allKnown.push_back(ep);
        }
    }
    return tfm::media::MissingEpisodeDetector::detect(*show, allKnown, opts);
}

std::vector<tfm::media::EpisodeOrderDiff> FileManagerController::compareEpisodeOrder(
    int showRow,
    const tfm::media::EpisodeGroup& group) const {
    const tfm::media::TvShow* show{tvShowModel_.showAt(showRow)};
    if (show == nullptr) {
        return {};
    }
    return tfm::media::EpisodeOrdering::compareOrders(*show, group);
}

bool FileManagerController::applyEpisodeOrder(int showRow,
                                              const tfm::media::EpisodeGroup& group,
                                              bool writeNfo) {
    const tfm::media::TvShow* show{tvShowModel_.showAt(showRow)};
    if (show == nullptr) {
        return false;
    }
    tfm::media::TvShow remapped{};
    if (!tfm::media::EpisodeOrdering::remapShow(*show, group, remapped)) {
        emit statusChanged(QStringLiteral("Episode order remap aborted: target collision"));
        return false;
    }
    return updateTvShow(showRow, remapped, writeNfo);
}

bool FileManagerController::fetchEpisodeGroups(
    int showRow,
    std::vector<tfm::media::EpisodeGroup>& outGroups,
    QString& outError) const {
    outGroups.clear();
    outError.clear();
    if (scraperRegistry_ == nullptr) {
        outError = QStringLiteral("No scraper registry configured");
        return false;
    }
    const tfm::media::TvShow* show{tvShowModel_.showAt(showRow)};
    if (show == nullptr) {
        outError = QStringLiteral("Invalid TV show selection");
        return false;
    }

    const tfm::media::ExternalId* tmdbId{nullptr};
    const tfm::media::ExternalId* tvdbId{nullptr};
    for (const tfm::media::ExternalId& eid : show->externalIds) {
        if (eid.id.empty()) {
            continue;
        }
        if (eid.provider == tfm::media::ExternalProvider::Tmdb && tmdbId == nullptr) {
            tmdbId = &eid;
        } else if (eid.provider == tfm::media::ExternalProvider::Tvdb && tvdbId == nullptr) {
            tvdbId = &eid;
        }
    }

    const tfm::media::ExternalId* chosenId{nullptr};
    std::shared_ptr<tfm::scraper::IMetadataScraper> scraper{};
    if (tmdbId != nullptr) {
        scraper = std::dynamic_pointer_cast<tfm::scraper::IMetadataScraper>(
            scraperRegistry_->findById("tmdb"));
        if (scraper != nullptr) {
            chosenId = tmdbId;
        }
    }
    if (scraper == nullptr && tvdbId != nullptr) {
        scraper = std::dynamic_pointer_cast<tfm::scraper::IMetadataScraper>(
            scraperRegistry_->findById("tvdb"));
        if (scraper != nullptr) {
            chosenId = tvdbId;
        }
    }
    if (scraper == nullptr || chosenId == nullptr) {
        outError = QStringLiteral("No TMDb/TVDb external ID or registered scraper");
        return false;
    }

    const tfm::scraper::ScraperError err{
        scraper->fetchEpisodeGroups(*chosenId, tfm::scraper::LanguageCode::english(), outGroups)};
    if (err != tfm::scraper::ScraperError::Ok) {
        outError = QStringLiteral("Remote episode group fetch failed (error %1)")
                       .arg(static_cast<int>(err));
        return false;
    }
    return true;
}

int FileManagerController::renameMovieSet(const QString& oldName, const QString& newName) {
    const std::string oldStd{oldName.trimmed().toUtf8().constData()};
    const std::string newStd{newName.trimmed().toUtf8().constData()};
    if (oldStd.empty() || newStd.empty()) {
        return 0;
    }
    auto movies{movieModel_.movies()};
    int updated{0};
    for (tfm::media::Movie& m : movies) {
        if (tfm::file::equalsIgnoreCase(m.setName, oldStd)) {
            m.setName = newStd;
            ++updated;
        }
    }
    if (updated > 0) {
        movieModel_.setMovies(std::move(movies));
        emit statusChanged(QStringLiteral("Renamed movie set across %1 movie(s)").arg(updated));
    }
    return updated;
}

int FileManagerController::deleteMovieSet(const QString& setName) {
    const std::string nameStd{setName.trimmed().toUtf8().constData()};
    if (nameStd.empty()) {
        return 0;
    }
    auto movies{movieModel_.movies()};
    int updated{0};
    for (tfm::media::Movie& m : movies) {
        if (tfm::file::equalsIgnoreCase(m.setName, nameStd)) {
            m.setName.clear();
            m.setId = tfm::media::MediaId{};
            ++updated;
        }
    }
    if (updated > 0) {
        movieModel_.setMovies(std::move(movies));
        emit statusChanged(QStringLiteral("Removed movie set from %1 movie(s)").arg(updated));
    }
    return updated;
}

bool FileManagerController::fetchMovieSet(const QString& tmdbCollectionId,
                                          tfm::scraper::MovieSetResult& outResult,
                                          QString& outError) const {
    outResult = tfm::scraper::MovieSetResult{};
    outError.clear();
    if (scraperRegistry_ == nullptr) {
        outError = QStringLiteral("No scraper registry configured");
        return false;
    }
    const std::string idStd{tmdbCollectionId.trimmed().toUtf8().constData()};
    if (idStd.empty()) {
        outError = QStringLiteral("Enter a TMDb collection ID");
        return false;
    }
    const auto scraper{std::dynamic_pointer_cast<tfm::scraper::IMetadataScraper>(
        scraperRegistry_->findById("tmdb"))};
    if (scraper == nullptr) {
        outError = QStringLiteral("TMDb scraper is not registered");
        return false;
    }
    const tfm::media::ExternalId extId{idStd, tfm::media::ExternalProvider::Tmdb, true};
    const tfm::scraper::ScraperError err{
        scraper->fetchMovieSet(extId, tfm::scraper::LanguageCode::english(), outResult)};
    if (err != tfm::scraper::ScraperError::Ok) {
        outError = QStringLiteral("TMDb collection fetch failed (error %1)")
                       .arg(static_cast<int>(err));
        return false;
    }
    return true;
}

std::vector<tfm::media::Movie> FileManagerController::detectMissingSetMovies(
    const std::vector<tfm::media::Movie>& collectionMovies,
    const tfm::media::MissingSetMovieOpts& opts) const {
    return tfm::media::MissingSetMovieDetector::detect(movieModel_.movies(), collectionMovies, opts);
}

bool FileManagerController::setMovieLocked(int movieRow, bool locked) {
    auto movies{movieModel_.movies()};
    if (movieRow < 0 || static_cast<std::size_t>(movieRow) >= movies.size()) {
        return false;
    }
    movies[static_cast<std::size_t>(movieRow)].lockData = locked;
    movieModel_.setMovies(std::move(movies));
    emit statusChanged(locked ? QStringLiteral("Movie metadata locked")
                              : QStringLiteral("Movie metadata unlocked"));
    return true;
}

bool FileManagerController::startApiServer(const tfm::media::HttpServerConfig& cfg,
                                           const QString& apiKey) {
    const std::string keyStd{apiKey.trimmed().toUtf8().constData()};
    if (keyStd.empty()) {
        return false;
    }
    stopApiServer();

    class QtApiJobSink final : public tfm::media::IApiJobSink {
    public:
        QtApiJobSink(FileManagerController& ctrl, std::size_t maxJobs)
            : ctrl_{ctrl}, maxJobs_{maxJobs} {}
        tfm::media::ApiQueueResult enqueue(tfm::media::ApiJobKind kind,
                                           std::string_view) override {
            std::string id{};
            {
                std::lock_guard<std::mutex> lk{mu_};
                if (jobs_.size() >= maxJobs_) {
                    return {false, {}, "Queue full"};
                }
                id = "job-" + std::to_string(++nextId_);
                jobs_.push_back({id, static_cast<std::uint8_t>(kind)});
            }
            QMetaObject::invokeMethod(
                &ctrl_,
                [this, id]() {
                    emit ctrl_.statusChanged(
                        QStringLiteral("Queued remote API job %1")
                            .arg(QString::fromUtf8(id.c_str(), static_cast<qsizetype>(id.size()))));
                },
                Qt::QueuedConnection);
            return {true, id, "queued"};
        }
        std::string statusJson() const override {
            std::lock_guard<std::mutex> lk{mu_};
            return "{\"queued\":" + std::to_string(jobs_.size()) + "}";
        }
    private:
        struct Entry final {
            std::string id{};
            std::uint8_t kind{0U};
        };
        FileManagerController& ctrl_;
        std::size_t maxJobs_{64U};
        std::uint64_t nextId_{0U};
        mutable std::mutex mu_{};
        std::vector<Entry> jobs_{};
    };

    apiSink_ = std::make_unique<QtApiJobSink>(*this, cfg.maxQueuedJobs);
    apiRouter_ = std::make_unique<tfm::media::HttpApiRouter>(
        tfm::media::ApiAuthConfig{keyStd}, *apiSink_);
    apiServer_ = std::make_unique<tfm::media::HttpApiServer>(cfg, *apiRouter_);
    if (!apiServer_->start()) {
        stopApiServer();
        return false;
    }
    return true;
}

void FileManagerController::stopApiServer() noexcept {
    apiServer_.reset();
    apiRouter_.reset();
    apiSink_.reset();
}

bool FileManagerController::isApiServerRunning() const noexcept {
    return (apiServer_ != nullptr) && apiServer_->isRunning();
}

std::uint16_t FileManagerController::apiServerPort() const noexcept {
    return (apiServer_ != nullptr) ? apiServer_->boundPort() : 0U;
}

} // namespace tfm::qt
