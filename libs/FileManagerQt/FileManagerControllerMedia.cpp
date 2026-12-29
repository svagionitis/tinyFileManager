/// @file FileManagerControllerMedia.cpp
/// @brief Reprobe, aspect, still, dup scans, usage zoom, subs, trailers.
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
    if (tfm::scraper::SubtitleDownloader::saveSidecar(fs_, pathStd, *sub, bodyStd, collision, hiPolicy,
            tfm::scraper::EncodingPolicy::NormalizeToUtf8, tfm::scraper::SubtitleEncoding::Auto, savedPath)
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
                tfm::scraper::SubtitleCollisionPolicy::Overwrite, tfm::scraper::HiSuffixPolicy::OmitHi,
                tfm::scraper::EncodingPolicy::NormalizeToUtf8, tfm::scraper::SubtitleEncoding::Auto, savedPath);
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


} // namespace tfm::qt
