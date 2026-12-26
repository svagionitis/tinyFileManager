/// @file FileManagerControllerBatch.cpp
/// @brief Bulk edit, batch NFO/rename, export, rename, and NFO tools.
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


} // namespace tfm::qt
