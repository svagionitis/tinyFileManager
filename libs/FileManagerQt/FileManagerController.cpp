/// @file FileManagerController.cpp
/// @brief Implementation of FileManagerController Qt6 facade.
#include "FileManagerController.h"

#include <cstddef>
#include <cstdint>

#include <chrono>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <QMetaObject>

#include "AppConfig.h"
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
#include "NfoCodec.h"
#include "MediaLibraryIndexer.h"
#include "OpenSubtitlesHash.h"
#include "PlatformPaths.h"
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

[[nodiscard]] std::string baseFileName(std::string_view rel)
{
    const std::size_t slash { rel.find_last_of("/\\") };
    if (slash == std::string_view::npos) {
        return std::string { rel };
    }
    return std::string { rel.substr(slash + 1U) };
}

} // namespace

FileManagerController::FileManagerController(tfm::file::IFileSystem& fs, QObject* parent)
    : QObject { parent }
    , fs_ { fs }
{
    const std::string cfgDir { tfm::file::PlatformPaths::configDir() };
    if (!cfgDir.empty()) {
        configDir_ = cfgDir;
        dataDir_ = cfgDir + "/data";
        configPath_ = cfgDir + "/config.json";
        catalogDbPath_ = dataDir_ + "/catalog.sqlite";
    }
    taskTracker_.setObserver(
        [this]() { QMetaObject::invokeMethod(this, [this]() { refreshTaskModel(); }, Qt::QueuedConnection); });
    if (!configDir_.empty()) {
        loadPersistedCatalog();
    }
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

    std::vector<tfm::media::Movie> movies { };
    for (const auto& kv : perSourceMovies_) {
        movies.insert(movies.end(), kv.second.begin(), kv.second.end());
    }
    movieModel_.setMovies(std::move(movies));

    std::vector<tfm::media::TvShow> shows { };
    for (const auto& kv : perSourceShows_) {
        shows.insert(shows.end(), kv.second.begin(), kv.second.end());
    }
    tvShowModel_.setShows(std::move(shows));

    std::vector<tfm::media::Song> songs { };
    for (const auto& kv : perSourceMusic_) {
        songs.insert(songs.end(), kv.second.begin(), kv.second.end());
    }
    musicModel_.setSongs(std::move(songs));

    // Rebuild hierarchical DiskUsageTree across all scanned data sources so Storage Map stays in sync.
    std::vector<tfm::file::ScanRootResult> rootResults { };
    for (const tfm::media::ManagedDataSource& src : sourceRegistry_.sources()) {
        const auto it { perSourceFiles_.find(src.source.id.value()) };
        if (it == perSourceFiles_.end()) {
            continue;
        }
        tfm::file::ScanRootResult rr { };
        rr.rootDir = src.source.rootPath;
        rr.error = tfm::file::FileError::Ok;
        rr.entries = it->second;
        rootResults.push_back(std::move(rr));
    }
    if (rootResults.empty()) {
        diskUsageTree_ = tfm::file::DiskUsageTree { };
    } else {
        diskUsageTree_ = tfm::file::DiskUsageTree::build(rootResults);
    }
    diskUsageRoot_ = 0U;
    emit diskUsageUpdated();
}

bool FileManagerController::addDataSource(const QString& rootDir, tfm::media::DataSourceKind kind)
{
    const tfm::media::MediaId id { sourceRegistry_.addSource(rootDir.toUtf8().constData(), kind) };
    if (!id.isValid()) {
        return false;
    }
    dataSourceModel_.setSources(sourceRegistry_.sources());
    if (sqliteStore_.isOpen()) {
        for (const tfm::media::ManagedDataSource& src : sourceRegistry_.sources()) {
            if (src.source.id == id) {
                tfm::media::DataSource copy { src.source };
                static_cast<void>(sqliteStore_.upsertSource(copy));
                break;
            }
        }
    }
    saveSources();
    return true;
}

bool FileManagerController::removeDataSource(int row)
{
    const tfm::media::MediaId id { dataSourceModel_.idAt(row) };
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
        const std::string snapPath { dataDir_ + "/scans/source_" + std::to_string(id.value()) + ".tfmsnap" };
        static_cast<void>(fs_.removeFile(snapPath));
    }
    dataSourceModel_.setSources(sourceRegistry_.sources());
    rebuildMergedFiles();
    saveSources();
    return true;
}

void FileManagerController::setDataDir(const QString& dirPath)
{
    sqliteStore_.close();
    const std::string dirStd { dirPath.trimmed().toUtf8().toStdString() };
    configDir_ = dirStd;
    dataDir_ = dirStd;
    configPath_ = dirStd.empty() ? std::string { } : (dirStd + "/config.json");
    catalogDbPath_ = dirStd.empty() ? std::string { } : (dirStd + "/catalog.sqlite");
    perSourceFiles_.clear();
    perSourceMovies_.clear();
    perSourceShows_.clear();
    perSourceMusic_.clear();
    sourceRegistry_ = tfm::media::DataSourceRegistry { };
    moduleConfigs_ = tfm::media::ModuleConfigBundle { };
    loadPersistedCatalog();
}

QString FileManagerController::dataDir() const
{
    return QString::fromUtf8(dataDir_.c_str(), static_cast<qsizetype>(dataDir_.size()));
}

QString FileManagerController::configPath() const
{
    return QString::fromUtf8(configPath_.c_str(), static_cast<qsizetype>(configPath_.size()));
}

QString FileManagerController::catalogDbPath() const
{
    return QString::fromUtf8(catalogDbPath_.c_str(), static_cast<qsizetype>(catalogDbPath_.size()));
}

void FileManagerController::loadPersistedCatalog()
{
    sqliteStore_.close();
    if (configDir_.empty()) {
        dataSourceModel_.setSources(sourceRegistry_.sources());
        rebuildMergedFiles();
        return;
    }

    const std::string backupDir { dataDir_.empty() ? std::string { } : (dataDir_ + "/backup") };
    tfm::media::ModuleLoadReport report { };
    tfm::media::ModuleConfigStore::loadAll(fs_, configDir_, backupDir, moduleConfigs_, report);
    tfm::media::ModuleConfigStore::rebuildRegistry(moduleConfigs_, sourceRegistry_);
    scanSettings_ = moduleConfigs_.files.scan;
    mediaScanSettings_ = moduleConfigs_.movies.toMediaScanSettings();
    mediaScanSettings_.musicLayout = moduleConfigs_.music.musicLayout;
    mediaScanSettings_.minAudioSizeBytes = moduleConfigs_.music.minAudioSizeBytes;
    mediaScanSettings_.attachMusicSidecars = moduleConfigs_.music.attachMusicSidecars;
    dataSourceModel_.setSources(sourceRegistry_.sources());

    // Open SQLite3 WAL database when parent directory exists on real OS storage.
    if (!catalogDbPath_.empty() && !dataDir_.empty()) {
        static_cast<void>(fs_.createDirs(dataDir_));
        static_cast<void>(sqliteStore_.open(catalogDbPath_));
    }

    for (const tfm::media::ManagedDataSource& src : sourceRegistry_.sources()) {
        const std::uint64_t sid { src.source.id.value() };
        tfm::media::SourceCatalogSnapshot snap { };
        bool loaded { false };
        if (sqliteStore_.isOpen()) {
            loaded = (sqliteStore_.loadSourceScan(src.source.id, snap) == tfm::media::CatalogError::Ok);
        }
        if (!loaded) {
            const std::string snapPath { dataDir_ + "/scans/source_" + std::to_string(sid) + ".tfmsnap" };
            loaded = (tfm::media::CatalogSnapshotCodec::load(fs_, snapPath, snap) == tfm::file::FileError::Ok);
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
    rebuildMergedFiles();
    if (!report.recoveredFiles.empty()) {
        QString joined { };
        for (std::size_t i { 0U }; i < report.recoveredFiles.size(); ++i) {
            if (i > 0U) {
                joined.append(QStringLiteral(", "));
            }
            joined.append(QString::fromUtf8(report.recoveredFiles[i].c_str()));
        }
        emit statusChanged(QStringLiteral("Recovered corrupt config(s) to defaults: %1").arg(joined));
    } else if (!sourceRegistry_.sources().empty()) {
        emit statusChanged(QStringLiteral("Loaded %1 source(s), %2 item(s) from catalog")
                .arg(static_cast<int>(sourceRegistry_.sources().size()))
                .arg(fileModel_.rowCount()));
    }
}

void FileManagerController::saveSources()
{
    if (configDir_.empty() || dataDir_.empty()) {
        return;
    }
    static_cast<void>(fs_.createDirs(dataDir_));
    moduleConfigs_.files.scan = scanSettings_;
    tfm::media::ModuleConfigStore::syncFromRegistry(sourceRegistry_, moduleConfigs_);
    static_cast<void>(
        tfm::media::ModuleConfigStore::saveAll(fs_, configDir_, dataDir_ + "/backup", moduleConfigs_));
}

void FileManagerController::saveSourceSnapshot(std::uint64_t srcId)
{
    if (dataDir_.empty()) {
        return;
    }
    tfm::media::SourceCatalogSnapshot snap { };
    snap.sourceId = tfm::media::MediaId { srcId };
    tfm::media::DataSource srcRecord { };
    for (const tfm::media::ManagedDataSource& src : sourceRegistry_.sources()) {
        if (src.source.id.value() == srcId) {
            snap.kind = src.source.kind;
            srcRecord = src.source;
            break;
        }
    }
    const auto fIt { perSourceFiles_.find(srcId) };
    if (fIt != perSourceFiles_.end()) {
        snap.files = fIt->second;
    }
    const auto mIt { perSourceMovies_.find(srcId) };
    if (mIt != perSourceMovies_.end()) {
        snap.movies = mIt->second;
    }
    const auto sIt { perSourceShows_.find(srcId) };
    if (sIt != perSourceShows_.end()) {
        snap.shows = sIt->second;
    }
    const auto muIt { perSourceMusic_.find(srcId) };
    if (muIt != perSourceMusic_.end()) {
        snap.songs = muIt->second;
    }
    if (sqliteStore_.isOpen()) {
        if (srcRecord.id.isValid()) {
            static_cast<void>(sqliteStore_.upsertSource(srcRecord));
        }
        static_cast<void>(sqliteStore_.replaceSourceScan(snap));
    } else {
        const std::string snapPath { dataDir_ + "/scans/source_" + std::to_string(srcId) + ".tfmsnap" };
        static_cast<void>(tfm::media::CatalogSnapshotCodec::save(fs_, snapPath, snap));
    }
}

void FileManagerController::updateScanSettings(const tfm::file::ScanSettings& settings)
{
    scanSettings_ = settings;
    moduleConfigs_.files.scan = settings;
    if (!configDir_.empty()) {
        static_cast<void>(tfm::media::ModuleConfigStore::saveFiles(
            fs_, configDir_, dataDir_ + "/backup", moduleConfigs_.files));
    }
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
    moduleConfigs_.movies.applyMediaScanSettings(settings);
    moduleConfigs_.tvShows.applyMediaScanSettings(settings);
    moduleConfigs_.music.applyMediaScanSettings(settings);
    if (!configDir_.empty()) {
        const std::string bdir { dataDir_ + "/backup" };
        static_cast<void>(tfm::media::ModuleConfigStore::saveMovies(fs_, configDir_, bdir, moduleConfigs_.movies));
        static_cast<void>(tfm::media::ModuleConfigStore::saveTvShows(fs_, configDir_, bdir, moduleConfigs_.tvShows));
        static_cast<void>(tfm::media::ModuleConfigStore::saveMusic(fs_, configDir_, bdir, moduleConfigs_.music));
    }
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
    moduleConfigs_.files = cfg;
    scanSettings_ = cfg.scan;
    tfm::media::ModuleConfigStore::rebuildRegistry(moduleConfigs_, sourceRegistry_);
    dataSourceModel_.setSources(sourceRegistry_.sources());
    if (!configDir_.empty()) {
        static_cast<void>(tfm::media::ModuleConfigStore::saveFiles(
            fs_, configDir_, dataDir_ + "/backup", moduleConfigs_.files));
    }
    emit scanSettingsChanged();
}

void FileManagerController::updateMoviesConfig(const tfm::media::MoviesConfig& cfg)
{
    moduleConfigs_.movies = cfg;
    mediaScanSettings_ = cfg.toMediaScanSettings();
    tfm::media::ModuleConfigStore::rebuildRegistry(moduleConfigs_, sourceRegistry_);
    dataSourceModel_.setSources(sourceRegistry_.sources());
    if (!configDir_.empty()) {
        static_cast<void>(tfm::media::ModuleConfigStore::saveMovies(
            fs_, configDir_, dataDir_ + "/backup", moduleConfigs_.movies));
    }
    emit scanSettingsChanged();
}

void FileManagerController::updateTvShowsConfig(const tfm::media::TvShowsConfig& cfg)
{
    moduleConfigs_.tvShows = cfg;
    tfm::media::ModuleConfigStore::rebuildRegistry(moduleConfigs_, sourceRegistry_);
    dataSourceModel_.setSources(sourceRegistry_.sources());
    if (!configDir_.empty()) {
        static_cast<void>(tfm::media::ModuleConfigStore::saveTvShows(
            fs_, configDir_, dataDir_ + "/backup", moduleConfigs_.tvShows));
    }
    emit scanSettingsChanged();
}

void FileManagerController::updateMusicConfig(const tfm::media::MusicConfig& cfg)
{
    moduleConfigs_.music = cfg;
    mediaScanSettings_.musicLayout = cfg.musicLayout;
    mediaScanSettings_.minAudioSizeBytes = cfg.minAudioSizeBytes;
    mediaScanSettings_.attachMusicSidecars = cfg.attachMusicSidecars;
    tfm::media::ModuleConfigStore::rebuildRegistry(moduleConfigs_, sourceRegistry_);
    dataSourceModel_.setSources(sourceRegistry_.sources());
    if (!configDir_.empty()) {
        static_cast<void>(tfm::media::ModuleConfigStore::saveMusic(
            fs_, configDir_, dataDir_ + "/backup", moduleConfigs_.music));
    }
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
        emit selectedDetailsChanged(selectedDetails_);
        return;
    }
    mediaFilesModel_.setFiles(movie->files);
    const std::string details { tfm::media::MediaInfoFormatter::formatMovieDetails(*movie) };
    selectedDetails_ = QString::fromUtf8(details.c_str(), static_cast<qsizetype>(details.size()));
    emit selectedDetailsChanged(selectedDetails_);
}

void FileManagerController::selectTvShow(int row)
{
    selectedKind_ = 2;
    selectedRow_ = row;
    const tfm::media::TvShow* show { tvShowModel_.showAt(row) };
    if (show == nullptr) {
        mediaFilesModel_.setFiles({ });
        selectedDetails_.clear();
        emit selectedDetailsChanged(selectedDetails_);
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
    const std::string details { tfm::media::MediaInfoFormatter::formatShowDetails(*show) };
    selectedDetails_ = QString::fromUtf8(details.c_str(), static_cast<qsizetype>(details.size()));
    emit selectedDetailsChanged(selectedDetails_);
}

void FileManagerController::selectSong(int row)
{
    selectedKind_ = 3;
    selectedRow_ = row;
    const tfm::media::Song* song { musicModel_.songAt(row) };
    if (song == nullptr) {
        mediaFilesModel_.setFiles({ });
        selectedDetails_.clear();
        emit selectedDetailsChanged(selectedDetails_);
        return;
    }
    if (!song->file.relativePath.empty()) {
        mediaFilesModel_.setFiles({ song->file });
    } else {
        mediaFilesModel_.setFiles({ });
    }
    const std::string details { tfm::media::MediaInfoFormatter::formatSongDetails(*song) };
    selectedDetails_ = QString::fromUtf8(details.c_str(), static_cast<qsizetype>(details.size()));
    emit selectedDetailsChanged(selectedDetails_);
}

void FileManagerController::reprobeMovies(const QList<int>& rows)
{
    if (rows.isEmpty()) {
        return;
    }
    std::map<std::uint64_t, std::string> sourceRoots { };
    for (const tfm::media::ManagedDataSource& src : sourceRegistry_.sources()) {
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
                    if (!perSourceMovies_.empty()) {
                        std::map<std::uint64_t, std::vector<tfm::media::Movie>> regrouped { };
                        for (const tfm::media::Movie& m : movies) {
                            regrouped[m.sourceId.value()].push_back(m);
                        }
                        for (auto& kv : perSourceMovies_) {
                            kv.second = regrouped[kv.first];
                            saveSourceSnapshot(kv.first);
                        }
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
    for (const tfm::media::ManagedDataSource& src : sourceRegistry_.sources()) {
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
                    if (!perSourceMusic_.empty()) {
                        std::map<std::uint64_t, std::vector<tfm::media::Song>> regrouped { };
                        for (const tfm::media::Song& s : songs) {
                            regrouped[s.sourceId.value()].push_back(s);
                        }
                        for (auto& kv : perSourceMusic_) {
                            kv.second = regrouped[kv.first];
                            saveSourceSnapshot(kv.first);
                        }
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
    for (const tfm::media::ManagedDataSource& src : sourceRegistry_.sources()) {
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
    const std::string ffmpegBin { moduleConfigs_.app.ffmpegPath };
    const std::string gstBin { moduleConfigs_.app.gstreamerPath };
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
                    if (!perSourceMovies_.empty()) {
                        std::map<std::uint64_t, std::vector<tfm::media::Movie>> regrouped { };
                        for (const tfm::media::Movie& m : movies) {
                            regrouped[m.sourceId.value()].push_back(m);
                        }
                        for (auto& kv : perSourceMovies_) {
                            kv.second = regrouped[kv.first];
                            saveSourceSnapshot(kv.first);
                        }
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
    for (const tfm::media::ManagedDataSource& src : sourceRegistry_.sources()) {
        sourceRoots[src.source.id.value()] = src.source.rootPath;
    }
    const std::string ffmpegBin { moduleConfigs_.app.ffmpegPath };
    const std::string gstBin { moduleConfigs_.app.gstreamerPath };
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
                    if (grabbedCount > 0 && !perSourceMovies_.empty()) {
                        std::map<std::uint64_t, std::vector<tfm::media::Movie>> regrouped { };
                        for (const tfm::media::Movie& m : movies) {
                            regrouped[m.sourceId.value()].push_back(m);
                        }
                        for (auto& kv : perSourceMovies_) {
                            kv.second = regrouped[kv.first];
                            saveSourceSnapshot(kv.first);
                        }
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
    const tfm::media::MediaScanSettings moviesSettingsCopy { moduleConfigs_.movies.toMediaScanSettings() };
    const tfm::media::MediaScanSettings tvSettingsCopy { moduleConfigs_.tvShows.toMediaScanSettings() };
    const tfm::media::MediaScanSettings musicSettingsCopy { moduleConfigs_.music.toMediaScanSettings() };
    const tfm::media::MediaScanSettings autoSettingsCopy { mediaScanSettings_ };
    const bool autoIndexMedia { moduleConfigs_.files.autoIndexMedia };
    emit statusChanged(QStringLiteral("Scanning %1 source(s)...").arg(enabled.size()));
    for (const tfm::media::ManagedDataSource& src : enabled) {
        const std::uint64_t srcId { src.source.id.value() };
        const tfm::media::DataSourceKind srcKind { src.source.kind };
        const std::string rootStd { src.source.rootPath };
        const std::uint64_t estFiles { static_cast<std::uint64_t>(src.lastItemCount) };
        const tfm::file::TrackedHandle job { taskTracker_.createTask(
            "Scan " + rootStd, (estFiles > 0U) ? estFiles : 1U) };

        // Snapshot previously probed TechInfo for unchanged-file reuse during indexing.
        tfm::media::PriorMediaFileMap priorFiles { };
        if (const auto mIt { perSourceMovies_.find(srcId) }; mIt != perSourceMovies_.end()) {
            for (const tfm::media::Movie& m : mIt->second) {
                for (const tfm::media::MediaFile& mf : m.files) {
                    if (!mf.relativePath.empty()) {
                        priorFiles[mf.relativePath] = mf;
                    }
                }
            }
        }
        if (const auto sIt { perSourceShows_.find(srcId) }; sIt != perSourceShows_.end()) {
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
        if (const auto muIt { perSourceMusic_.find(srcId) }; muIt != perSourceMusic_.end()) {
            for (const tfm::media::Song& sg : muIt->second) {
                if (!sg.file.relativePath.empty()) {
                    priorFiles[sg.file.relativePath] = sg.file;
                }
            }
        }

        const auto status { scheduler_.submit(
            [this, srcId, srcKind, rootStd, estFiles, settingsCopy, moviesSettingsCopy, tvSettingsCopy,
                musicSettingsCopy, autoSettingsCopy, autoIndexMedia, priorFiles = std::move(priorFiles),
                jobId = job.id](const tfm::file::CancelToken& cancel) {
                taskTracker_.markRunning(jobId);
                taskTracker_.updateProgress(jobId, 0U, (estFiles > 0U) ? estFiles : 1U, rootStd);

                std::vector<tfm::file::ScannedEntry> entries { };
                const tfm::file::FileError err { tfm::file::FileScanner::scanWithSettings(fs_, rootStd, settingsCopy,
                    cancel, entries, [this, jobId, estFiles](const tfm::file::ScanProgress& prog) {
                        const std::string& activePath { prog.currentFile.empty() ? prog.currentDir : prog.currentFile };
                        std::uint64_t done { prog.dirsVisited };
                        std::uint64_t total { (prog.dirsDiscovered > 0U) ? prog.dirsDiscovered : 1U };
                        if (estFiles > 0U) {
                            total = estFiles;
                            const bool finishedDirs { (prog.dirsDiscovered > 0U)
                                && (prog.dirsVisited >= prog.dirsDiscovered) };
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

                auto lastProbeReport { std::chrono::steady_clock::now() - std::chrono::milliseconds { 100 } };
                tfm::media::IndexProbeOptions probeOpts { };
                probeOpts.cancel = &cancel;
                probeOpts.priorFiles = priorFiles.empty() ? nullptr : &priorFiles;
                probeOpts.onProgress = [this, jobId, &lastProbeReport](const tfm::media::IndexProgress& prog) {
                    const auto now { std::chrono::steady_clock::now() };
                    const bool isEdge { (prog.completed <= 1U) || (prog.completed >= prog.total) };
                    if (!isEdge && (now - lastProbeReport) < std::chrono::milliseconds { 50 }) {
                        return;
                    }
                    lastProbeReport = now;
                    const std::uint64_t tot { (prog.total > 0U) ? prog.total : 1U };
                    taskTracker_.updateProgress(
                        jobId, prog.completed, tot, "Probing: " + baseFileName(prog.currentFile));
                };

                std::vector<tfm::media::Movie> indexedMovies { };
                std::vector<tfm::media::TvShow> indexedShows { };
                std::vector<tfm::media::Song> indexedMusic { };
                if (srcKind == tfm::media::DataSourceKind::Movies) {
                    indexedMovies = tfm::media::MediaLibraryIndexer::indexMovies(
                        fs_, tfm::media::MediaId { srcId }, rootStd, entries, moviesSettingsCopy, probeOpts);
                } else if (srcKind == tfm::media::DataSourceKind::TvShows) {
                    indexedShows = tfm::media::MediaLibraryIndexer::indexTvShows(
                        fs_, tfm::media::MediaId { srcId }, rootStd, entries, tvSettingsCopy, probeOpts);
                } else if (srcKind == tfm::media::DataSourceKind::Music) {
                    tfm::media::MusicIndexResult musicRes { tfm::media::MediaLibraryIndexer::indexMusic(
                        fs_, tfm::media::MediaId { srcId }, rootStd, entries, musicSettingsCopy, probeOpts) };
                    indexedMusic = std::move(musicRes.songs);
                } else if (autoIndexMedia) {
                    tfm::media::AutoIndexResult autoRes { tfm::media::MediaLibraryIndexer::indexAuto(
                        fs_, tfm::media::MediaId { srcId }, rootStd, entries, autoSettingsCopy, probeOpts) };
                    indexedMovies = std::move(autoRes.movies);
                    indexedShows = std::move(autoRes.shows);
                    indexedMusic = std::move(autoRes.songs);
                }

                if (cancel.isCanceled()) {
                    taskTracker_.markFinished(jobId, tfm::file::TaskState::Cancelled);
                    return;
                }

                const std::uint64_t finalCount { entries.empty() ? 1U : static_cast<std::uint64_t>(entries.size()) };
                taskTracker_.updateProgress(jobId, finalCount, finalCount, "Done");
                taskTracker_.markFinished(jobId, tfm::file::TaskState::Completed);

                QMetaObject::invokeMethod(
                    this,
                    [this, srcId, srcKind, entries = std::move(entries), indexedMovies = std::move(indexedMovies),
                        indexedShows = std::move(indexedShows), indexedMusic = std::move(indexedMusic)]() mutable {
                        sourceRegistry_.setLastCount(tfm::media::MediaId { srcId }, entries.size());
                        dataSourceModel_.setSources(sourceRegistry_.sources());
                        perSourceFiles_[srcId] = std::move(entries);
                        const bool wantMovies { (srcKind == tfm::media::DataSourceKind::Movies)
                            || (srcKind == tfm::media::DataSourceKind::GenericFiles) };
                        const bool wantShows { (srcKind == tfm::media::DataSourceKind::TvShows)
                            || (srcKind == tfm::media::DataSourceKind::GenericFiles) };
                        const bool wantMusic { (srcKind == tfm::media::DataSourceKind::Music)
                            || (srcKind == tfm::media::DataSourceKind::GenericFiles) };
                        if (wantMovies) {
                            const auto prevIt { perSourceMovies_.find(srcId) };
                            if (prevIt != perSourceMovies_.end()) {
                                tfm::media::CatalogSnapshotCodec::mergeMovies(prevIt->second, indexedMovies);
                            }
                            perSourceMovies_[srcId] = std::move(indexedMovies);
                        }
                        if (wantShows) {
                            const auto prevIt { perSourceShows_.find(srcId) };
                            if (prevIt != perSourceShows_.end()) {
                                tfm::media::CatalogSnapshotCodec::mergeShows(prevIt->second, indexedShows);
                            }
                            perSourceShows_[srcId] = std::move(indexedShows);
                        }
                        if (wantMusic) {
                            const auto prevIt { perSourceMusic_.find(srcId) };
                            if (prevIt != perSourceMusic_.end()) {
                                tfm::media::CatalogSnapshotCodec::mergeSongs(prevIt->second, indexedMusic);
                            }
                            perSourceMusic_[srcId] = std::move(indexedMusic);
                        }
                        rebuildMergedFiles();
                        if (selectedKind_ == 1 && selectedRow_ >= 0) {
                            selectMovie(selectedRow_);
                        } else if (selectedKind_ == 2 && selectedRow_ >= 0) {
                            selectTvShow(selectedRow_);
                        } else if (selectedKind_ == 3 && selectedRow_ >= 0) {
                            selectSong(selectedRow_);
                        }
                        saveSourceSnapshot(srcId);
                        saveSources();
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
        if (!perSourceMovies_.empty()) {
            std::map<std::uint64_t, std::vector<tfm::media::Movie>> regrouped { };
            for (const tfm::media::Movie& m : movies) {
                regrouped[m.sourceId.value()].push_back(m);
            }
            for (auto& kv : perSourceMovies_) {
                kv.second = regrouped[kv.first];
                saveSourceSnapshot(kv.first);
            }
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
        if (!perSourceShows_.empty()) {
            std::map<std::uint64_t, std::vector<tfm::media::TvShow>> regrouped { };
            for (const tfm::media::TvShow& s : shows) {
                regrouped[s.sourceId.value()].push_back(s);
            }
            for (auto& kv : perSourceShows_) {
                kv.second = regrouped[kv.first];
                saveSourceSnapshot(kv.first);
            }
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
        if (!perSourceMusic_.empty()) {
            std::map<std::uint64_t, std::vector<tfm::media::Song>> regrouped { };
            for (const tfm::media::Song& s : songs) {
                regrouped[s.sourceId.value()].push_back(s);
            }
            for (auto& kv : perSourceMusic_) {
                kv.second = regrouped[kv.first];
                saveSourceSnapshot(kv.first);
            }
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
    (void)tfm::media::NfoCodec::parseDialect(moduleConfigs_.movies.nfoFormat, nfoDialect);
    const tfm::media::NfoWriteOpts nfoOpts { nfoDialect, false, true };

    const std::string rootStd { rootDir.toUtf8().constData() };
    const std::uint64_t total { static_cast<std::uint64_t>(selected.size()) };
    const tfm::file::TrackedHandle job { taskTracker_.createTask("Batch Write NFO", total) };
    emit statusChanged(QStringLiteral("Queued batch NFO write for %1 movie(s)").arg(static_cast<int>(total)));

    const auto status { scheduler_.submit(
        [this, rootStd, selected = std::move(selected), nfoOpts, jobId = job.id, total](
            const tfm::file::CancelToken& cancel) {
            taskTracker_.markRunning(jobId);
            const tfm::media::BatchRunResult res { tfm::media::BatchMediaRunner::writeMovieNfos(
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
    const std::uint64_t total { static_cast<std::uint64_t>(selected.size()) };
    const tfm::file::TrackedHandle job { taskTracker_.createTask("Batch Rename", total) };
    emit statusChanged(QStringLiteral("Queued batch rename for %1 movie(s)").arg(static_cast<int>(total)));

    const auto status { scheduler_.submit(
        [this, rootStd, tmplStd, applyChanges, selected = std::move(selected), jobId = job.id, total](
            const tfm::file::CancelToken& cancel) {
            taskTracker_.markRunning(jobId);
            const tfm::media::BatchRunResult res { tfm::media::BatchMediaRunner::renameMovies(
                fs_, rootStd, selected, tmplStd, applyChanges, cancel,
                [this, jobId, total](std::size_t done, std::size_t, std::string_view label) {
                    taskTracker_.updateProgress(jobId, static_cast<std::uint64_t>(done), total,
                        std::string { label });
                }) };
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
    std::vector<std::string> roots { };
    for (const tfm::media::ManagedDataSource& src : sourceRegistry_.sources()) {
        if (src.enabled && !src.source.rootPath.empty()) {
            roots.push_back(src.source.rootPath);
        }
    }
    if (roots.empty()) {
        duplicateModel_.clear();
        emit duplicatesUpdated(0, 0);
        emit statusChanged(QStringLiteral("No enabled data sources to scan for duplicates"));
        return;
    }

    const tfm::file::ScanSettings settingsCopy { scanSettings_ };
    const tfm::file::TrackedHandle job { taskTracker_.createTask("Exact Duplicate Scan", 1U) };
    emit statusChanged(QStringLiteral("Scanning exact duplicates..."));

    const auto status { scheduler_.submit(
        [this, roots, settingsCopy, strategy, jobId = job.id](const tfm::file::CancelToken& cancel) {
            taskTracker_.markRunning(jobId);
            std::vector<tfm::file::ScanRootResult> scanResults { };
            const tfm::file::FileError scanErr { tfm::file::FileScanner::scanMulti(
                fs_, roots, settingsCopy, cancel, scanResults) };

            tfm::file::ExactDupReport report { };
            tfm::file::FileError dupErr { scanErr };
            if (scanErr == tfm::file::FileError::Ok) {
                const auto inputs { tfm::file::ExactDuplicateFinder::fromScanResults(scanResults) };
                tfm::file::ExactDupOptions opts { };
                opts.strategy = strategy;
                dupErr = tfm::file::ExactDuplicateFinder::find(
                    fs_, inputs, opts, cancel, report, [this, jobId](const tfm::file::ExactDupProgress& p) {
                        const std::uint64_t tot { (p.total > 0U) ? p.total : 1U };
                        taskTracker_.updateProgress(jobId, p.completed, tot, "Comparing");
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
                    duplicateModel_.setExactReport(report);
                    const int groups { static_cast<int>(duplicateModel_.groupCount()) };
                    const qint64 reclaim { static_cast<qint64>(duplicateModel_.totalReclaimableBytes()) };
                    emit duplicatesUpdated(groups, reclaim);
                    emit statusChanged(QStringLiteral("Exact duplicates: %1 group(s), reclaimable %2")
                            .arg(groups)
                            .arg(QString::fromStdString(tfm::file::formatFileSize(report.totalWastedBytes))));
                },
                Qt::QueuedConnection);
        },
        job.cancel) };

    if (status != tfm::file::SubmitStatus::Accepted) {
        taskTracker_.markFinished(job.id, tfm::file::TaskState::Failed);
    }
}

void FileManagerController::startMediaDupScan(
    tfm::media::MediaDupFilter filter, tfm::media::MediaDecoderBackend backend, float minConfidence)
{
    std::vector<std::string> roots { };
    for (const tfm::media::ManagedDataSource& src : sourceRegistry_.sources()) {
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

int FileManagerController::removeSelectedDuplicates()
{
    const std::vector<std::string> targets { duplicateModel_.checkedPaths() };
    std::vector<std::string> removed { };
    removed.reserve(targets.size());
    for (const std::string& path : targets) {
        if (fs_.removeFile(path) == tfm::file::FileError::Ok) {
            removed.push_back(path);
        }
    }
    if (!removed.empty()) {
        duplicateModel_.removePaths(removed);
        const int groups { static_cast<int>(duplicateModel_.groupCount()) };
        const qint64 reclaim { static_cast<qint64>(duplicateModel_.totalReclaimableBytes()) };
        emit duplicatesUpdated(groups, reclaim);
        emit statusChanged(QStringLiteral("Deleted %1 duplicate file(s)").arg(static_cast<int>(removed.size())));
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
    ytOpts.binaryPath = moduleConfigs_.app.ytDlpPath;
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

} // namespace tfm::qt
